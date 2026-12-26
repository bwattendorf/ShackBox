/* The MEMORY page: see memory_ui.h */
#include <stdarg.h>
#include "FreeRTOS.h"
#include "task.h"
#include "chirp_file.h"
#include "duplex.h"
#include "memory.h"
#include "memory_ui.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "theme.h"
#include "lang.h"

#define ROWS      6
#define KEYS_X    (LV_HOR_RES - 70)
#define CLEAR_MS  3000                  /* CLEAR's second press, within this */
#define KEY_H     32                    /* the right column's keys */
#define BODY_N    640                   /* the CHIRP panel's text */

/* the CHIRP panel (over the page while it is open) */
enum { CP_SHUT, CP_MENU, CP_BUSY, CP_CONFIRM, CP_EXISTS, CP_DONE };

static struct {
    lv_obj_t *root;
    lv_obj_t *row[ROWS], *num[ROWS], *freq[ROWS], *mode[ROWS], *name[ROWS], *tag[ROWS];
    lv_obj_t *clear_key, *clear_text, *page_text;
    void (*exit)(void), (*done)(void);
    int top;                            /* the first channel shown */
    uint32_t seq_shown;                 /* memory_seq() when drawn; 0 draw again */
    int sel_shown;
    TickType_t clear_armed;             /* 0: CLEAR not pressed once */
    lv_obj_t *panel, *p_body, *p_key[3], *p_key_text[3];
    int p_mode;                         /* CP_* */
    char body[BODY_N];
    char ranges[120];                   /* the channels being imported, for the outcome */
} m;

static int sel;                         /* the channel picked, kept from one opening to the next */

/* "146.520.00", as the main screen shows a frequency */
static void freq_text(char *t, int size, uint32_t hz)
{
    lv_snprintf(t, size, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
}

/* the channel's shift and tone go to FM; its shift to the digital voice
 * modes too (duplex.h); nothing to the others */
#define mem_mode_fm(m) ((m) == RADIO_FM)
#define mem_mode_dv(m) RADIO_MODE_DV(m)

/* the channel's repeater shift, tone/squelch and FM-N width to the radio,
 * the way the operator would set them by hand: the receive side and the
 * settings only, never the keying (tx_guard still decides at a key-up) */
static void apply_extras(const struct mem_ch *c)
{
    if (mem_mode_fm(c->mode) || mem_mode_dv(c->mode)) {
        duplex_set(c->dup);             /* MEM_DUP_* are DUP_* */
        if (c->dup != MEM_DUP_SIMPLEX && c->offset) {
            int band = duplex_band(c->hz);

            if (band >= 0)
                duplex_set_offset(band, c->offset);
        }
    }
    if (mem_mode_fm(c->mode)) {
        radio_tone.mode = c->tmode;
        radio_tone.ctcss = c->ctcss;
        radio_tone.dcs = c->dcs;
        radio_tone.dcs_inv = c->dcs_inv;
        if (radio_filter_count(RADIO_FM) >= 2)
            radio_want_filter = c->narrow ? 1 : 0;
    }
}

/* the radio's shift, tone/squelch and FM-N into @c, to store with a
 * channel: as apply_extras reads them back */
static void capture_extras(struct mem_ch *c)
{
    c->dup = MEM_DUP_SIMPLEX;
    c->offset = 0;
    c->tmode = TONE_OFF;
    c->ctcss = 0;
    c->dcs = 0;
    c->dcs_inv = 0;
    c->narrow = 0;
    c->ext_keep = 0;                    /* re-stored: a fresh MEMEXT line */
    if (mem_mode_fm(c->mode) || mem_mode_dv(c->mode)) {
        int dir = duplex_get(), band = duplex_band(c->hz);

        c->dup = dir == DUP_MINUS ? MEM_DUP_MINUS : dir == DUP_PLUS ? MEM_DUP_PLUS : MEM_DUP_SIMPLEX;
        if (c->dup != MEM_DUP_SIMPLEX && band >= 0)
            c->offset = duplex_offset(band);
    }
    if (mem_mode_fm(c->mode)) {
        c->tmode = (uint8_t)radio_tone.mode;
        c->ctcss = (uint8_t)radio_tone.ctcss;
        c->dcs = (uint16_t)radio_tone.dcs;
        c->dcs_inv = (uint8_t)radio_tone.dcs_inv;
        c->narrow = radio_filter_count(RADIO_FM) >= 2 && radio.filter >= 1;
    }
}

/* a short tag for the list: the shift, the tone/squelch and FM-N */
static void flags_text(const struct mem_ch *c, char *out, int size)
{
    int n = 0;

    out[0] = 0;
    if (c->dup == MEM_DUP_MINUS)
        n += lv_snprintf(out + n, size - n, "-");
    else if (c->dup == MEM_DUP_PLUS)
        n += lv_snprintf(out + n, size - n, "+");
    if (c->tmode == TONE_TONE)
        n += lv_snprintf(out + n, size - n, "%sT", n ? " " : "");
    else if (c->tmode == TONE_TSQL)
        n += lv_snprintf(out + n, size - n, "%sTSQL", n ? " " : "");
    else if (c->tmode == TONE_DTCS)
        n += lv_snprintf(out + n, size - n, "%sDCS", n ? " " : "");
    if (c->narrow)
        n += lv_snprintf(out + n, size - n, "%sN", n ? " " : "");
}

static void pick(int ch)
{
    if (ch < 0)
        ch = 0;
    if (ch > MEM_N - 1)
        ch = MEM_N - 1;
    sel = ch;
    m.top = sel / ROWS * ROWS;          /* a page of six at a time */
    m.clear_armed = 0;
}

static void tune_to(int ch)
{
    struct mem_ch c;
    char t[40];

    if (m.p_mode != CP_SHUT)
        return;                         /* the CHIRP panel first */

    if (!memory_get(ch, &c)) {
        lv_snprintf(t, sizeof t, tr(STR_MEM_MEMORY_EMPTY), ch + 1);
        menu_ui_note(t);
        return;
    }
    if (!radio_can_tune(c.hz) || !radio_mode_ok(c.mode, c.hz)) {
        lv_snprintf(t, sizeof t, tr(STR_MEM_MEMORY_CAN_T_TUNE), ch + 1);
        menu_ui_note(t);
        return;
    }
    radio_request(c.hz, c.mode);
    apply_extras(&c);                   /* its shift, tone and width */
    if (m.done)
        m.done();
}

static void on_row(lv_event_t *e)
{
    int ch = m.top + (int)(intptr_t)lv_event_get_user_data(e);

    if (ch == sel)
        tune_to(ch);                    /* a second touch */
    else
        pick(ch);
}

static void on_up(lv_event_t *e)
{
    (void)e;
    pick(sel - ROWS);
}

static void on_down(lv_event_t *e)
{
    (void)e;
    pick(sel + ROWS);
}

/* what the radio is on (or about to be), as radio_ui.c's tuned() */
static void on_write(lv_event_t *e)
{
    struct mem_ch c;
    uint32_t hz = radio_want_hz ? radio_want_hz : radio.hz;
    int mode = radio_want_mode >= 0 ? radio_want_mode : radio.mode;
    char t[40];

    (void)e;
    if (!hz) {
        menu_ui_note(tr(STR_MEM_WRITE_NO_FREQUENCY_YET));
        return;
    }
    if (!memory_get(sel, &c))
        c.name[0] = 0;                  /* a new channel: no name yet */
    c.hz = hz;
    c.mode = (int8_t)mode;
    capture_extras(&c);                 /* the radio's shift, tone and width now */
    memory_put(sel, &c);
    m.clear_armed = 0;
    lv_snprintf(t, sizeof t, tr(STR_MEM_MEMORY_WRITTEN), sel + 1);
    menu_ui_note(t);
}

static void on_clear(lv_event_t *e)
{
    struct mem_ch c;

    (void)e;
    if (!memory_get(sel, &c)) {
        menu_ui_note(tr(STR_MEM_CLEAR_THE_CHANNEL_IS));
        return;
    }
    if (!m.clear_armed) {
        m.clear_armed = xTaskGetTickCount() | 1;
        return;
    }
    memory_put(sel, 0);
    m.clear_armed = 0;
}

/* ------------------------------------------------------------ CHIRP.CSV */

/* the panel's text and keys (0: none) */
static void panel_show(int mode, const char *k0, const char *k1, const char *k2)
{
    const char *k[3] = { k0, k1, k2 };

    m.p_mode = mode;
    if (!m.panel)
        return;
    if (mode == CP_SHUT) {
        lv_obj_add_flag(m.panel, LV_OBJ_FLAG_HIDDEN);
        m.seq_shown = 0;
        return;
    }
    lv_obj_remove_flag(m.panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(m.panel);
    lv_label_set_text(m.p_body, m.body);
    for (int i = 0; i < 3; i++) {
        if (k[i]) {
            lv_label_set_text(m.p_key_text[i], k[i]);
            lv_obj_remove_flag(m.p_key[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(m.p_key[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static int body_add(int n, const char *fmt, ...)
{
    va_list ap;
    int k;

    if (n >= BODY_N - 1)
        return n;
    va_start(ap, fmt);
    k = lv_vsnprintf(m.body + n, BODY_N - n, fmt, ap);
    va_end(ap);
    return k < 0 ? n : n + k < BODY_N ? n + k : BODY_N - 1;
}

/* what the import refused (by the file's line), marked receive-only and
 * changed, after @n */
static int body_losses(int n, const struct chirp_import *imp)
{
    int any = 0;

    if (imp->skipped) {
        n = body_add(n, tr(STR_MEM_CHIRP_SKIPPED), imp->skipped, imp->skipped == 1 ? "" : "s");
        for (int i = 0; i < imp->n_refused; i++)
            n = body_add(n, tr(STR_MEM_CHIRP_SKIPPED_ROW), i ? ";" : "", imp->refused[i].line,
                         sbx_chirp_why_text(imp->refused[i].why));
        if (imp->skipped > imp->n_refused)
            n = body_add(n, "; ...");
    }
    if (imp->rx_only) {
        n = body_add(n, tr(STR_MEM_CHIRP_RXONLY), imp->rx_only);
        for (int i = 0; i < imp->n_rxo; i++)
            n = body_add(n, tr(STR_MEM_CHIRP_RXONLY_ROW), i ? ";" : "", imp->rxo[i].line, imp->rxo[i].ch,
                         sbx_chirp_why_text(imp->rxo[i].why));
        if (imp->rx_only > imp->n_rxo)
            n = body_add(n, "; ...");
    }
    for (int i = 0; i < CHIRP_DROPS_N; i++)
        if (imp->drops[i]) {
            n = body_add(n, "%s %s %d", any ? "," : tr(STR_MEM_CHIRP_NOT_KEPT),
                         chirp_file_drop_name(i), imp->drops[i]);
            any = 1;
        }
    return n;
}

static void show_confirm(const struct chirp_import *imp)
{
    char ranges[120];
    struct mem_ch c;
    int used = 0, n;

    for (int ch = 0; ch < MEM_N; ch++)
        used += imp->set[ch] && memory_get(ch, &c);
    chirp_file_ranges(ranges, sizeof ranges, imp);
    n = body_add(0, tr(STR_MEM_CHIRP_ROWS), chirp_file_path(), imp->rows, imp->rows == 1 ? "" : "s");
    if (!imp->taken) {
        n = body_add(n, tr(STR_MEM_CHIRP_NO_CHANNEL));
        body_losses(n, imp);
        panel_show(CP_DONE, 0, 0, tr(STR_MEM_CHIRP_OK));
        return;
    }
    n = body_add(n, tr(STR_MEM_CHIRP_INTO),
                 imp->taken, imp->taken == 1 ? "" : "s", ranges, used);
    n = body_losses(n, imp);
    body_add(n, tr(STR_MEM_CHIRP_BACKUP));
    panel_show(CP_CONFIRM, tr(STR_MEM_CHIRP_IMPORT), 0, tr(STR_MEM_CHIRP_CANCEL));
}

static void show_outcome(int s)
{
    const char *why = 0;

    switch (s) {
    case CHIRP_F_READ:
        if (chirp_file_import_list()) {
            show_confirm(chirp_file_import_list());
            return;
        }
        why = tr(STR_MEM_CHIRP_NOT_READ);
        break;
    case CHIRP_F_WROTE:
        body_add(0, tr(STR_MEM_CHIRP_WRITTEN), chirp_file_exported(),
                 chirp_file_exported() == 1 ? "" : "s", chirp_file_path());
        chirp_file_done();
        panel_show(CP_DONE, 0, 0, tr(STR_MEM_CHIRP_OK));
        return;
    case CHIRP_F_EXISTS:
        body_add(0, tr(STR_MEM_CHIRP_ALREADY), chirp_file_path());
        chirp_file_done();
        panel_show(CP_EXISTS, tr(STR_MEM_CHIRP_REPLACE), 0, tr(STR_MEM_CHIRP_CANCEL));
        return;
    case CHIRP_F_APPLIED: {
        int ext, n = chirp_file_applied(&ext);

        n = body_add(0, tr(STR_MEM_CHIRP_IMPORTED), n, n == 1 ? "" : "s", m.ranges);
        body_add(n, ext ? tr(STR_MEM_CHIRP_SAVED) : tr(STR_MEM_CHIRP_EXT_FAILED));
        chirp_file_done();
        panel_show(CP_DONE, 0, 0, tr(STR_MEM_CHIRP_OK));
        return;
    }
    case CHIRP_F_NOBACKUP: why = tr(STR_MEM_CHIRP_NO_BACKUP); break;
    case CHIRP_F_IDLE:                  /* let go (CANCEL, then asked again too soon) */
        panel_show(CP_SHUT, 0, 0, 0);
        return;
    case CHIRP_F_NOFILE:   why = tr(STR_MEM_CHIRP_NO_FILE); break;
    case CHIRP_F_NOCARD:   why = tr(STR_MEM_CHIRP_NO_CARD); break;
    case CHIRP_F_NOMEM:    why = tr(STR_MEM_CHIRP_NO_MEMORY); break;
    case CHIRP_F_NOTCHIRP: why = tr(STR_MEM_CHIRP_NOT_CHIRP); break;
    case CHIRP_F_EMPTY:    why = tr(STR_MEM_CHIRP_EMPTY); break;
    case CHIRP_F_BIG:      why = tr(STR_MEM_CHIRP_TOO_BIG); break;
    default:               why = tr(STR_MEM_CHIRP_CARD_ERROR); break;
    }
    body_add(0, tr(STR_MEM_CHIRP_FAILED), chirp_file_path(), why);
    chirp_file_done();
    panel_show(CP_DONE, 0, 0, tr(STR_MEM_CHIRP_OK));
}

static void on_csv(lv_event_t *e)
{
    (void)e;
    m.clear_armed = 0;
    body_add(0, tr(STR_MEM_CHIRP_MENU),
             chirp_file_path());
    panel_show(CP_MENU, tr(STR_MEM_CHIRP_IMPORT), tr(STR_MEM_CHIRP_EXPORT), tr(STR_MEM_CHIRP_BACK));
}

static void on_panel_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    switch (m.p_mode) {
    case CP_MENU:
        if (k == 0) {
            chirp_file_import();
            body_add(0, tr(STR_MEM_CHIRP_READING), chirp_file_path());
            panel_show(CP_BUSY, 0, 0, tr(STR_MEM_CHIRP_CANCEL));
        } else if (k == 1) {
            chirp_file_export(0);
            body_add(0, tr(STR_MEM_CHIRP_WRITING), chirp_file_path());
            panel_show(CP_BUSY, 0, 0, tr(STR_MEM_CHIRP_CANCEL));
        } else {
            panel_show(CP_SHUT, 0, 0, 0);
        }
        break;
    case CP_CONFIRM:
        if (k == 0 && chirp_file_import_list()) {
            /* a job on the card's task: the .OLD copies, then the channels,
             * MEMORY.CSV and MEMEXT.CSV; no CANCEL while it runs */
            chirp_file_ranges(m.ranges, sizeof m.ranges, chirp_file_import_list());
            if (chirp_file_apply()) {
                body_add(0, tr(STR_MEM_CHIRP_APPLYING));
                panel_show(CP_BUSY, 0, 0, 0);
            }
        } else {
            chirp_file_done();
            panel_show(CP_SHUT, 0, 0, 0);
        }
        break;
    case CP_EXISTS:
        if (k == 0) {
            chirp_file_export(1);
            body_add(0, tr(STR_MEM_CHIRP_WRITING), chirp_file_path());
            panel_show(CP_BUSY, 0, 0, tr(STR_MEM_CHIRP_CANCEL));
        } else {
            panel_show(CP_SHUT, 0, 0, 0);
        }
        break;
    default:                            /* CCP_BUSY's CANCEL (the job lets its outcome go), CCP_DONE's OK */
        chirp_file_done();
        panel_show(CP_SHUT, 0, 0, 0);
        break;
    }
}

static void panel_build(lv_obj_t *root, int top)
{
    int w = LV_HOR_RES, h = LV_VER_RES - 23 - top;

    m.panel = ui_box(root, 0, top, w, h);
    ui_panel_style(m.panel, 0, UI_PANEL, UI_PANEL, UI_EDGE);
    lv_obj_add_flag(m.panel, LV_OBJ_FLAG_CLICKABLE);    /* the rows under it take no touch */
    m.p_body = ui_text(m.panel, &ui_font_semi_14, UI_FG, "");
    lv_label_set_long_mode(m.p_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(m.p_body, w - 20);
    lv_obj_align(m.p_body, LV_ALIGN_TOP_LEFT, 10, 6);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *k = ui_box(m.panel, 10 + i * (w - 20) / 3, h - 44, (w - 20) / 3 - 8, 38);

        ui_tile_style(k, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, on_panel_key, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        m.p_key[i] = k;
        m.p_key_text[i] = ui_text(k, &ui_font_bold_16, UI_FG, "");
        lv_obj_center(m.p_key_text[i]);
    }
    lv_obj_add_flag(m.panel, LV_OBJ_FLAG_HIDDEN);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (m.exit)
        m.exit();
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(m.root, KEYS_X, y, 64, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    return k;
}

void memory_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*done)(void))
{
    int h = LV_VER_RES - 23 - top, rh = (h - 18) / ROWS, w = KEYS_X - 6;
    lv_obj_t *k;

    m.root = root;
    m.exit = exit;
    m.done = done;
    m.seq_shown = 0;
    m.clear_armed = 0;
    pick(sel);
    for (int r = 0; r < ROWS; r++) {
        lv_obj_t *b = ui_box(root, 0, top + r * rh, w, rh);

        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, ui_c(UI_EDGE), 0);
        lv_obj_set_style_bg_color(b, ui_c(UI_SELECT), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        m.row[r] = b;
        m.num[r] = ui_text(b, &ui_font_semi_14, UI_DIM, "");
        lv_obj_align(m.num[r], LV_ALIGN_LEFT_MID, 8, 0);
        m.freq[r] = ui_text(b, &ui_font_bold_18, UI_FG, "");
        lv_obj_align(m.freq[r], LV_ALIGN_LEFT_MID, 46, 0);
        m.mode[r] = ui_text(b, &ui_font_bold_16, UI_GREEN, "");
        lv_obj_align(m.mode[r], LV_ALIGN_LEFT_MID, 160, 0);
        m.name[r] = ui_text(b, &ui_font_bold_16, UI_CYAN, "");
        lv_obj_align(m.name[r], LV_ALIGN_LEFT_MID, 226, 0);
        m.tag[r] = ui_text(b, &ui_font_semi_12, UI_DIM, "");
        lv_obj_align(m.tag[r], LV_ALIGN_RIGHT_MID, -6, 0);
    }
    m.page_text = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(m.page_text, LV_ALIGN_TOP_LEFT, 8, top + ROWS * rh + 2);

    k = key(top + 2, KEY_H, on_up);
    lv_obj_center(ui_text(k, &ui_font_bold_18, UI_FG, "\xE2\x96\xB2"));
    k = key(top + 2 + (KEY_H + 2), KEY_H, on_down);
    lv_obj_center(ui_text(k, &ui_font_bold_18, UI_FG, "\xE2\x96\xBC"));
    k = key(top + 2 + 2 * (KEY_H + 2), KEY_H, on_write);
    lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_MEM_WRITE)));
    m.clear_key = key(top + 2 + 3 * (KEY_H + 2), KEY_H, on_clear);
    m.clear_text = ui_text(m.clear_key, &ui_font_bold_16, UI_FG, tr(STR_MEM_CLEAR));
    lv_obj_center(m.clear_text);
    k = key(top + 2 + 4 * (KEY_H + 2), KEY_H, on_csv);
    lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_MEM_CHIRP)));
    k = key(top + 172, UI_POPUP_RETURN_H, on_return);
    ui_return_icon(k);
    chirp_file_done();                  /* an outcome left from before: not shown */
    m.p_mode = CP_SHUT;
    panel_build(root, top);
}

void memory_ui_update(void)
{
    char t[24];
    int armed;

    if (!m.root)
        return;
    if (m.p_mode == CP_BUSY && chirp_file_state() != CHIRP_F_BUSY)
        show_outcome(chirp_file_state());
    if (m.clear_armed && xTaskGetTickCount() - m.clear_armed > pdMS_TO_TICKS(CLEAR_MS))
        m.clear_armed = 0;
    armed = m.clear_armed != 0;
    lv_label_set_text(m.clear_text, armed ? tr(STR_MEM_SURE) : tr(STR_MEM_CLEAR));
    lv_obj_set_style_text_color(m.clear_text, ui_c(armed ? UI_RED : UI_FG), 0);
    if (m.seq_shown == memory_seq() && m.sel_shown == sel)
        return;
    m.seq_shown = memory_seq();
    m.sel_shown = sel;
    for (int r = 0; r < ROWS; r++) {
        int ch = m.top + r;
        struct mem_ch c;
        int used = ch < MEM_N && memory_get(ch, &c);

        if (ch < MEM_N) {
            lv_snprintf(t, sizeof t, "%03d", ch + 1);
            lv_label_set_text(m.num[r], t);
        } else {
            lv_label_set_text(m.num[r], "");
        }
        if (used) {
            char flags[16];

            freq_text(t, sizeof t, c.hz);
            lv_label_set_text(m.freq[r], t);
            lv_label_set_text(m.mode[r], memory_mode_name(c.mode));
            lv_label_set_text(m.name[r], c.name);
            flags_text(&c, flags, sizeof flags);
            lv_label_set_text(m.tag[r], flags);
        } else {
            lv_label_set_text(m.freq[r], ch < MEM_N ? "-" : "");
            lv_label_set_text(m.mode[r], "");
            lv_label_set_text(m.name[r], "");
            lv_label_set_text(m.tag[r], "");
        }
        lv_obj_set_style_text_color(m.freq[r], ui_c(used ? UI_FG : UI_FAINT), 0);
        lv_obj_set_style_bg_opa(m.row[r], ch == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    lv_snprintf(t, sizeof t, tr(STR_MEM_OF), m.top + 1,
                m.top + ROWS < MEM_N ? m.top + ROWS : MEM_N, MEM_N);
    lv_label_set_text(m.page_text, t);
}

void memory_ui_closed(void)
{
    m.root = 0;
    m.panel = 0;
    m.p_mode = CP_SHUT;
    chirp_file_done();                  /* a staged import is let go: nothing changes */
}

void memory_ui_dial(int steps)
{
    pick(sel + steps);
}

void memory_ui_push(void)
{
    tune_to(sel);
}
