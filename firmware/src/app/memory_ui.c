/* The MEMORY page: see memory_ui.h */
#include <stdarg.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "chirp_file.h"
#include "cp_tune.h"
#include "entry.h"
#include "gps.h"
#include "heap_room.h"
#include "mem_extra.h"
#include "memory.h"
#include "memory_ui.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "rptlist.h"
#include "sd_paths.h"
#include "theme.h"
#include "lang.h"

#define ROWS      6
#define KEYS_X    (LV_HOR_RES - 70)
#define CLEAR_MS  3000                  /* CLEAR's second press, within this */
#define OFFER_MS  10000                 /* SAVE TO REPEATERS is there this long after WRITE */
#define KEY_H     32                    /* the right column's keys */
#define BODY_N    640                   /* the CHIRP panel's text */

/* the CHIRP panel (over the page while it is open); CP_R_*: SAVE TO
 * REPEATERS looks, asks about one that is there, asks for the place, writes */
enum { CP_SHUT, CP_MENU, CP_BUSY, CP_CONFIRM, CP_EXISTS, CP_DONE, CP_R_LOOK, CP_R_THERE, CP_R_PLACE, CP_R_WRITE };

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
    lv_obj_t *offer;                    /* the SAVE TO REPEATERS key */
    TickType_t offered;                 /* since when; 0 not shown */
    struct rpt_save rpt;                /* what it saves: the radio at the WRITE */
    uint32_t rpt_line;                  /* over this line of the list; 0 a new one */
} m;

static int sel;                         /* the channel picked, kept from one opening to the next */

/* "146.520.00", as the main screen shows a frequency */
static void freq_text(char *t, int size, uint32_t hz)
{
    lv_snprintf(t, size, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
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
    else if (c->dup == MEM_DUP_SPLIT)
        n += lv_snprintf(out + n, size - n, "SPL");
    if (c->mode == RADIO_DV && c->r1[0])
        n += lv_snprintf(out + n, size - n, "%sRPT", n ? " " : "");
    if (c->tmode == TONE_TONE)
        n += lv_snprintf(out + n, size - n, "%sT", n ? " " : "");
    else if (c->tmode == TONE_TSQL)
        n += lv_snprintf(out + n, size - n, "%sTSQL", n ? " " : "");
    else if (c->tmode == TONE_DTCS)
        n += lv_snprintf(out + n, size - n, "%sDCS", n ? " " : "");
    if (c->narrow)
        n += lv_snprintf(out + n, size - n, "%sN", n ? " " : "");
}

static void offer(const struct mem_ch *c);

static void pick(int ch)
{
    if (ch < 0)
        ch = 0;
    if (ch > MEM_N - 1)
        ch = MEM_N - 1;
    sel = ch;
    m.top = sel / ROWS * ROWS;          /* a page of six at a time */
    m.clear_armed = 0;
    offer(0);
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
    if (radio_tx.on) {                  /* its split or shift is not for a transmission under way */
        menu_ui_note(tr(STR_CP_TRANSMITTING));
        return;
    }
    if (cp_tune_leave(c.hz, c.mode)) {  /* off a code plug channel first: the memory's settings win */
        lv_snprintf(t, sizeof t, tr(STR_MEM_MEMORY_CAN_T_TUNE), ch + 1);
        menu_ui_note(t);
        return;
    }
    radio_request(c.hz, c.mode);
    radio_cp_hand = 1;                  /* on a code plug channel's own frequency: its own until the next pick */
    if (mem_extra_apply(&c))            /* its shift or split, tone, width and D-STAR route */
        menu_ui_note(tr(STR_MEM_SHIFT_NOT_SET));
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
    mem_extra_capture(&c);              /* the radio's shift, tone and width now */
    memory_put(sel, &c);
    m.clear_armed = 0;
    lv_snprintf(t, sizeof t, tr(STR_MEM_MEMORY_WRITTEN), sel + 1);
    menu_ui_note(t);
    offer(&c);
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

static void rpt_ask_name(uint32_t line);
static void rpt_write(void);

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
    case CP_R_THERE:
        if (k < 2)
            rpt_ask_name(k ? 0 : rptlist_found()->line);
        else
            panel_show(CP_SHUT, 0, 0, 0);
        break;
    case CP_R_PLACE:
        m.rpt.pos = k == 0;
        if (k < 2)
            rpt_write();
        else
            panel_show(CP_SHUT, 0, 0, 0);
        break;
    default:                            /* CCP_BUSY's CANCEL (the job lets its outcome go), CCP_DONE's OK */
        chirp_file_done();
        panel_show(CP_SHUT, 0, 0, 0);
        break;
    }
}

/* ------------------------------------------------ SAVE TO REPEATERS (#263) */

/* the key shown over the list, away from the row just written, for @c;
 * 0, or a mode the repeater list has no name for: hidden */
static void offer(const struct mem_ch *c)
{
    m.offered = 0;
    if (!m.offer)
        return;
    if (!c || !rpt_mode_ok(c->mode)) {
        lv_obj_add_flag(m.offer, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    memset(&m.rpt, 0, sizeof m.rpt);
    m.rpt.c = *c;
    m.offered = xTaskGetTickCount() | 1;
    lv_obj_align_to(m.offer, m.row[sel % ROWS < ROWS / 2 ? ROWS - 2 : 1], LV_ALIGN_CENTER, 0, 0);
    lv_obj_remove_flag(m.offer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(m.offer);
}

static void on_offer(lv_event_t *e)
{
    (void)e;
    offer(0);
    if (m.p_mode != CP_SHUT || rptlist_look(&m.rpt))
        return;
    body_add(0, tr(STR_MEM_CHIRP_READING), REPEATER_FILE);
    panel_show(CP_R_LOOK, 0, 0, 0);
}

static void rpt_write(void)
{
    if (rptlist_write(&m.rpt, m.rpt_line))
        return;
    body_add(0, tr(STR_MEM_CHIRP_WRITING), REPEATER_FILE);
    panel_show(CP_R_WRITE, 0, 0, 0);
}

static void deg_text(char *t, int size, int32_t e6)
{
    uint32_t u = (uint32_t)(e6 < 0 ? -e6 : e6);

    lv_snprintf(t, size, "%s%u.%04u", e6 < 0 ? "-" : "", (unsigned)(u / 1000000u), (unsigned)(u % 1000000u / 100u));
}

/* the name typed: then the place, when the GPS has one, by the operator's
 * own choice; without one it is left out */
static void rpt_named(const char *t)
{
    char la[16], lo[16];

    if (!m.root)
        return;                         /* the page closed under it */
    lv_snprintf(m.rpt.name, sizeof m.rpt.name, "%s", t);
    if (!gps.on || !gps.fix) {
        rpt_write();
        return;
    }
    m.rpt.lat_e7 = gps.lat_e6 * 10;
    m.rpt.lon_e7 = gps.lon_e6 * 10;
    deg_text(la, sizeof la, gps.lat_e6);
    deg_text(lo, sizeof lo, gps.lon_e6);
    body_add(0, tr(STR_MEM_RPT_PLACE), la, lo);
    panel_show(CP_R_PLACE, tr(STR_BT_YES), tr(STR_BT_NO), tr(STR_MEM_CHIRP_CANCEL));
}

static void rpt_ask_name(uint32_t line)
{
    m.rpt_line = line;
    panel_show(CP_SHUT, 0, 0, 0);
    ui_entry_open(tr(STR_PRESET_F_NAME), UI_ENTRY_LINE, line && rptlist_found()->name[0] ? rptlist_found()->name
                                                                                       : m.rpt.c.name, RPTL_NAME, rpt_named);
    ui_entry_web_enter_ok();            /* a name in a list */
}

/* the look's or the writing's outcome */
static void rpt_outcome(int st)
{
    const struct rpt_found *f = rptlist_found();
    char t[80], why[40];

    rptlist_done();
    if (st == RPTL_LOOKED && !f->line) {
        rpt_ask_name(0);
        return;
    }
    if (st == RPTL_LOOKED) {
        /* one that differs may be another repeater on the same channel: ADD too */
        lv_snprintf(t, sizeof t, "%s %s %s", f->text, f->call, f->name);
        body_add(0, tr(STR_SCANNER_IN_LIST), t);
        panel_show(CP_R_THERE, tr(STR_MEM_CHIRP_REPLACE), f->same ? 0 : tr(STR_WLAN_ADD), tr(STR_MEM_CHIRP_CANCEL));
        return;
    }
    panel_show(CP_SHUT, 0, 0, 0);
    switch (st) {
    case RPTL_SAVED:  lv_snprintf(t, sizeof t, tr(STR_THEME_SAVED), REPEATER_FILE); break;
    case RPTL_BIG:    lv_snprintf(t, sizeof t, tr(STR_RPTDIR_TOO_BIG), REPEATER_FILE); break;
    case RPTL_NOCARD: lv_snprintf(t, sizeof t, "%s", tr(STR_RPTDIR_NO_CARD)); break;
    case RPTL_NOMEM:  lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM); break;
    case RPTL_COLUMN:                   /* the list's header has no such column */
        lv_snprintf(why, sizeof why, "%s: %s", REPEATER_FILE, rptlist_column());
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_CARD_ERROR), why);
        break;
    default:          lv_snprintf(t, sizeof t, "%s", tr(STR_HSP_NOT_SAVED)); break;
    }
    menu_ui_note(t);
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
    m.offer = ui_box(root, 0, 0, 230, 38);
    ui_tile_style(m.offer, UI_TILE_CYAN);
    lv_obj_add_flag(m.offer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(m.offer, on_offer, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(m.offer, &ui_font_bold_16, UI_FG, tr(STR_MEM_TO_REPEATERS)));
    offer(0);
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
    if ((m.p_mode == CP_R_LOOK || m.p_mode == CP_R_WRITE) && rptlist_state() != RPTL_BUSY)
        rpt_outcome(rptlist_state());
    if (m.offered && xTaskGetTickCount() - m.offered > pdMS_TO_TICKS(OFFER_MS))
        offer(0);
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
    m.offer = 0;
    m.offered = 0;
    m.p_mode = CP_SHUT;
    rptlist_done();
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
