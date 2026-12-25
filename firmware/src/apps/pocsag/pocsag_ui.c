/* MENU > DIGITAL > POCSAG: see pocsag_ui.h. Receive only. */
#include <string.h>
#include "pocsag_msg.h"
#include "pocsag_rx.h"
#include "pocsag_ui.h"
#include "dig_cfg.h"
#include "dig_ui.h"
#include "entry.h"
#include "heap_room.h"
#include "lang.h"
#include "kit_page.h"
#include "popup.h"
#include "kit_radio.h"
#include "theme.h"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define ROW_H    18
#define ROWS     7
#define LIST_Y   40                     /* under the info line and the column heads */
#define READ_Y   22
#define READ_H   (LIST_Y + ROWS * ROW_H - READ_Y + 2)
#define BODY_Y   40                     /* in the reader */
#define SEL_BG   0x0E6A80               /* the row picked, as MEMORY's */
#define PATH     KIT_DISC_12K5            /* the digital modes' receive path: 12.5 kHz, the flat discriminator */
#define QUIET_MS 1500                   /* no samples this long: said */

/* kept while the radio is on (not saved), but baud_i, ric_want and SAVE:
 * those in the settings file (app/dig_cfg.h, bytes 673..679), read again
 * when the page opens */
static int baud_i;                      /* pocsag_bauds[]'s */
static uint32_t ric_want;               /* the filter, 0 every page */
static int on_dapnet;                   /* CHAN: DAPNET's channel, not the one found */

static struct {
    lv_obj_t *root, *info, *heads, *row[ROWS], *row_l[ROWS], *status, *note;
    lv_obj_t *chan_val, *baud_val, *ric_val, *save_val, *read_lbl;
    lv_obj_t *reader, *r_head, *r_sub, *r_body;
    void (*exit)(void);
    int built, reading, first, dirty;
    int listening;                      /* the decoder and its listener started: the page may tune */
    uint32_t picked_id;                 /* the page picked; 0 the newest */
    uint32_t seq_shown;
    int save_shown, baud_shown;
    uint32_t chan_shown, ric_shown;
    uint32_t status_colour;
    uint32_t samples_seen, samples_at; /* the last sample count that changed, and when (ms) */
    uint32_t found_hz;                  /* the frequency the page found (FM), 0 none */
    /* the radio as the page found it, put back when it closes */
    uint32_t was_hz;
    int was_mode, tuned;
} u;

static char body[POCSAG_TEXT + 1];      /* the page being read */

/* the main receiver as it is now */
static struct kit_rx rx_now(void)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    return r;
}

static uint32_t hz_now(void)
{
    return rx_now().hz;
}

/* the frequency CHAN has chosen */
static uint32_t chan_hz(void)
{
    return on_dapnet || !u.found_hz ? POCSAG_DAPNET_HZ : u.found_hz;
}

/* the radio to @hz on the digital modes' receive path (receive tuning
 * only); 0, or -1 if the radio cannot (said on the page) */
static int tune(uint32_t hz)
{
    if (!u.listening)
        return -1;
    if (!kit_rx_can(KIT_RX_MAIN, hz, PATH)) {
        kit_note(tr(STR_POCSAG_CANNOT_TUNE));
        return -1;
    }
    if (!u.tuned) {                     /* the first time: what to go back to */
        u.was_hz = hz_now();
        u.was_mode = rx_now().mode;
        u.tuned = 1;
    }
    kit_rx_tune(KIT_RX_MAIN, hz, PATH);
    return 0;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_chan(lv_event_t *e)
{
    (void)e;
    if (!u.found_hz)
        return;                         /* DAPNET's only */
    on_dapnet = !on_dapnet;
    if (tune(chan_hz()))
        on_dapnet = !on_dapnet;
}

/* BAUD, RIC and SAVE into the settings (saved a few seconds later) */
static void save_cfg(void)
{
    struct dig_cfg d;
    struct pocsag_rx_status s;

    dig_cfg_load(&d);
    pocsag_rx_status(&s);
    d.pocsag.baud_i = baud_i;
    d.pocsag.ric = ric_want;
    d.pocsag.save = !!s.save;
    dig_cfg_store(&d);
}

static void on_baud(lv_event_t *e)
{
    (void)e;
    baud_i = (baud_i + 1) % POCSAG_BAUDS;
    pocsag_rx_baud(pocsag_bauds[baud_i]);
    save_cfg();
}

static void ric_typed(const char *t)
{
    int32_t v = pocsag_ric_parse(t);

    if (v < 0) {
        kit_note(tr(STR_POCSAG_BAD_RIC));
        return;
    }
    ric_want = (uint32_t)v;
    pocsag_rx_filter(ric_want);
    save_cfg();
}

static void on_ric(lv_event_t *e)
{
    char t[12];

    (void)e;
    if (ric_want)
        lv_snprintf(t, sizeof t, "%lu", (unsigned long)ric_want);
    else
        t[0] = 0;
    ui_entry_open(tr(STR_POCSAG_RIC_TITLE), UI_ENTRY_DIGITS, t, 7, ric_typed);
    ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
}

static void on_save(lv_event_t *e)
{
    struct pocsag_rx_status s;

    (void)e;
    pocsag_rx_status(&s);
    pocsag_rx_save(!s.save);
    save_cfg();
}

static void set_reading(int on)
{
    u.reading = on;
    if (on)
        lv_obj_remove_flag(u.reader, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(u.reader, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(u.read_lbl, on ? tr(STR_POCSAG_LIST) : tr(STR_POCSAG_READ));
    u.dirty = 1;
}

static void on_read(lv_event_t *e)
{
    (void)e;
    set_reading(!u.reading);
}

static void on_row(lv_event_t *e)
{
    struct pocsag_entry m;
    int k = (int)(intptr_t)lv_event_get_user_data(e) + u.first;

    if (!pocsag_rx_get(k, &m, 0, 0)) {
        u.picked_id = m.id;
        set_reading(1);
    }
}

static void on_head(lv_event_t *e)
{
    (void)e;
    set_reading(0);
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, lv_obj_t **lbl, lv_obj_t **val)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, &ui_font_bold_16, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, val ? 0 : 7);
        if (lbl)
            *lbl = l;
    }
    if (val) {
        *val = ui_text(k, &ui_font_semi_12, UI_CYAN, "");
        lv_obj_align(*val, LV_ALIGN_BOTTOM_MID, 0, -1);
    }
    return k;
}

static lv_obj_t *clipped(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

static void build_reader(int top)
{
    lv_obj_t *b;

    u.reader = ui_box(u.root, LIST_X, top + READ_Y, LIST_W, READ_H);
    lv_obj_set_style_bg_color(u.reader, ui_c(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(u.reader, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(u.reader, ui_c(UI_EDGE), 0);
    lv_obj_set_style_border_width(u.reader, 1, 0);
    lv_obj_add_flag(u.reader, LV_OBJ_FLAG_HIDDEN);
    b = ui_box(u.reader, 2, 1, LIST_W - 6, 34);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_head, LV_EVENT_CLICKED, 0);
    u.r_head = clipped(b, 4, 0, LIST_W - 14, &ui_font_semi_14, UI_CYAN);
    u.r_sub = clipped(b, 4, 18, LIST_W - 14, &ui_font_semi_12, UI_DIM);
    u.r_body = ui_text(u.reader, &ui_font_semi_12, UI_FG, "");
    lv_label_set_long_mode(u.r_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.r_body, LIST_W - 14);
    lv_obj_set_pos(u.r_body, 6, BODY_Y);
}

void pocsag_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    uint32_t hz = hz_now();
    struct dig_cfg d;

    dig_cfg_load(&d);                   /* BAUD, RIC and SAVE as last saved */
    baud_i = d.pocsag.baud_i;
    ric_want = d.pocsag.ric;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    /* the channel the radio is on, if it listens to FM there (or a digital mode) */
    if (kit_mode_channel(rx_now().mode) && kit_rx_can(KIT_RX_MAIN, hz, PATH))
        u.found_hz = hz;
    u.info = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    u.heads = clipped(root, LIST_X + 6, top + 22, LIST_W - 10, &ui_font_semi_12, UI_DIM);
    lv_label_set_text(u.heads, tr(STR_POCSAG_HEADS));
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *b = ui_box(root, LIST_X, top + LIST_Y + i * ROW_H, LIST_W, ROW_H);

        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row[i] = b;
        u.row_l[i] = clipped(b, 4, 2, LIST_W - 8, &ui_font_semi_12, UI_FG);
    }
    u.status = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 4, LIST_W - 8, &ui_font_semi_12, UI_FG);
    u.note = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_POCSAG_LEGAL));
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.note, LIST_W - 8);
    lv_obj_set_pos(u.note, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 20);
    /* 34 high, so that READ ends above the return key */
    key(top + 4, 34, on_chan, tr(STR_POCSAG_CHAN), 0, &u.chan_val);
    key(top + 40, 34, on_baud, tr(STR_POCSAG_BAUD), 0, &u.baud_val);
    key(top + 76, 34, on_ric, tr(STR_POCSAG_RIC), 0, &u.ric_val);
    key(top + 112, 34, on_save, tr(STR_POCSAG_SAVE), 0, &u.save_val);
    key(top + 148, 30, on_read, tr(STR_POCSAG_READ), &u.read_lbl, 0);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0, 0));
    build_reader(top);
    u.save_shown = u.baud_shown = -2;
    u.chan_shown = u.ric_shown = 0xFFFFFFFFu;
    u.seq_shown = 0xFFFFFFFFu;
    u.samples_at = lv_tick_get();
    u.dirty = 1;
    u.built = 1;
    if (baud_i < 0 || baud_i >= POCSAG_BAUDS)
        baud_i = 0;
    pocsag_rx_baud(pocsag_bauds[baud_i]);
    pocsag_rx_filter(ric_want);
    /* the listener first: keying refused before the radio is tuned; with
       no room for it the radio is left as it is */
    u.listening = !pocsag_rx_want(1);
    if (u.listening)
        tune(chan_hz());
    if (d.pocsag.save >= 0)
        pocsag_rx_save(d.pocsag.save);  /* else as the receiver has it */
    pocsag_ui_update();
}

/* the list's rows */
static void draw_list(int n)
{
    struct pocsag_entry m;
    char t[120];
    int at = 0;

    for (int k = 0; k < n; k++)
        if (!pocsag_rx_get(k, &m, 0, 0) && m.id == u.picked_id)
            at = k;
    if (at < u.first)
        u.first = at;
    if (at >= u.first + ROWS)
        u.first = at - ROWS + 1;
    if (u.first > (n > ROWS ? n - ROWS : 0))
        u.first = n > ROWS ? n - ROWS : 0;
    for (int i = 0; i < ROWS; i++) {
        int k = u.first + i;

        if (pocsag_rx_get(k, &m, body, sizeof body)) {
            lv_label_set_text(u.row_l[i], i == 0 && !n ? tr(STR_POCSAG_NONE_YET) : "");
            lv_obj_set_style_text_color(u.row_l[i], ui_c(UI_DIM), 0);
            lv_obj_set_style_bg_opa(u.row[i], LV_OPA_TRANSP, 0);
            continue;
        }
        pocsag_row(t, sizeof t, &m, body);
        lv_label_set_text(u.row_l[i], t);
        lv_obj_set_style_text_color(u.row_l[i], ui_c(m.bad ? UI_AMBER : m.kind == POCSAG_TONE ? UI_DIM : UI_FG), 0);
        lv_obj_set_style_bg_opa(u.row[i], u.picked_id && k == at ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

/* the reader: the page picked (or the newest) */
static void draw_reader(void)
{
    struct pocsag_entry m;
    char t[120], p[16], q[64];
    int k;

    for (k = 0; !pocsag_rx_get(k, &m, 0, 0); k++)
        if (!u.picked_id || m.id == u.picked_id)
            break;
    if (pocsag_rx_get(k, &m, 0, 0)) {   /* dropped from the list meanwhile: the newest */
        u.picked_id = 0;
        k = 0;
    }
    if (pocsag_rx_get(k, &m, body, sizeof body)) {
        lv_label_set_text(u.r_head, tr(STR_POCSAG_NONE_YET));
        lv_label_set_text(u.r_sub, "");
        lv_label_set_text(u.r_body, "");
        return;
    }
    lv_snprintf(t, sizeof t, tr(STR_POCSAG_READ_HEAD), (unsigned long)m.ric, m.function, pocsag_kind_name(m.kind),
                (unsigned)m.baud);
    lv_label_set_text(u.r_head, t);
    if (m.date)
        lv_snprintf(p, sizeof p, "%02d:%02d:%02d", m.hh, m.mm, m.ss);
    else
        lv_snprintf(p, sizeof p, "--:--:--");
    if (m.bad)
        lv_snprintf(q, sizeof q, tr(STR_POCSAG_NOT_FIXED), (unsigned)m.bad);
    else if (m.fixed)
        lv_snprintf(q, sizeof q, tr(STR_POCSAG_FIXED), (unsigned)m.fixed);
    else
        lv_snprintf(q, sizeof q, "%s", tr(STR_POCSAG_CLEAN));
    lv_snprintf(t, sizeof t, tr(STR_POCSAG_READ_SUB), p, (unsigned long)(m.hz / 1000000),
                (unsigned long)(m.hz % 1000000 / 100), q);
    lv_label_set_text(u.r_sub, t);
    lv_obj_set_style_text_color(u.r_sub, ui_c(m.bad ? UI_AMBER : UI_DIM), 0);
    if (m.kind == POCSAG_TONE) {
        lv_label_set_text(u.r_body, tr(STR_POCSAG_TONE_ONLY));
        return;
    }
    pocsag_reader_text(body);
    lv_label_set_text(u.r_body, body);
}

/* @l's text set only when it changes (each pass would redraw it) */
static void set_text(lv_obj_t *l, const char *t)
{
    const char *o = lv_label_get_text(l);
    int i = 0;

    while (o[i] && o[i] == t[i])
        i++;
    if (o[i] != t[i])
        lv_label_set_text(l, t);
}

static void draw_status(const struct pocsag_rx_status *s)
{
    uint32_t colour, now = lv_tick_get();
    char t[120];
    int cpu10 = (int)(s->us_per_s / 100);      /* tenths of a percent of the CPU */
    int quiet;

    if (s->samples != u.samples_seen) {
        u.samples_seen = s->samples;
        u.samples_at = now;
    }
    quiet = now - u.samples_at > QUIET_MS;
    if (s->no_mem)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (rx_now().mode != PATH)
        lv_snprintf(t, sizeof t, "%s", tr(STR_POCSAG_NOT_PATH));
    else if (!s->run)
        lv_snprintf(t, sizeof t, "%s", tr(STR_POCSAG_STARTING));
    else if (s->bad)
        lv_snprintf(t, sizeof t, "%s", tr(STR_POCSAG_REFUSED));
    else if (quiet)
        lv_snprintf(t, sizeof t, "%s", tr(STR_POCSAG_NO_SAMPLES));
    else
        lv_snprintf(t, sizeof t, tr(STR_POCSAG_COUNTS), (unsigned long)s->counts.batches,
                    (unsigned long)s->counts.messages, (unsigned long)s->counts.bad_codewords, cpu10 / 10, cpu10 % 10);
    set_text(u.status, t);
    colour = s->run && !s->bad && !s->no_mem && !quiet && rx_now().mode == PATH ? UI_FG : UI_AMBER;
    if (colour != u.status_colour) {
        u.status_colour = colour;
        lv_obj_set_style_text_color(u.status, ui_c(colour), 0);
    }
}

void pocsag_ui_update(void)
{
    struct pocsag_rx_status s;
    char t[96];
    uint32_t c;

    if (!u.built)
        return;
    pocsag_rx_status(&s);
    c = chan_hz();
    if (c != u.chan_shown) {
        u.chan_shown = c;
        lv_snprintf(t, sizeof t, "%lu.%04lu", (unsigned long)(c / 1000000), (unsigned long)(c % 1000000 / 100));
        lv_label_set_text(u.chan_val, t);
    }
    if (s.baud != u.baud_shown) {
        u.baud_shown = s.baud;
        if (s.baud)
            lv_snprintf(t, sizeof t, "%d", s.baud);
        else
            lv_snprintf(t, sizeof t, "%s", tr(STR_POCSAG_ALL));
        lv_label_set_text(u.baud_val, t);
    }
    if (s.ric != u.ric_shown) {
        u.ric_shown = s.ric;
        if (s.ric)
            lv_snprintf(t, sizeof t, "%lu", (unsigned long)s.ric);
        else
            lv_snprintf(t, sizeof t, "%s", tr(STR_POCSAG_ALL));
        lv_label_set_text(u.ric_val, t);
        lv_obj_set_style_text_color(u.ric_val, ui_c(s.ric ? UI_AMBER : UI_CYAN), 0);
    }
    if (s.save != u.save_shown) {
        u.save_shown = s.save;
        lv_label_set_text(u.save_val, s.save ? tr(STR_POCSAG_ON) : tr(STR_POCSAG_OFF));
        lv_obj_set_style_text_color(u.save_val, ui_c(s.save ? UI_CYAN : UI_DIM), 0);
    }
    {
        uint32_t hz = hz_now();
        const char *card = s.error ? tr(STR_POCSAG_CARD_ERROR) : "";

        lv_snprintf(t, sizeof t, tr(STR_POCSAG_INFO), (unsigned long)(hz / 1000000),
                    (unsigned long)(hz % 1000000 / 100), s.n, (unsigned long)s.filtered, (unsigned)s.written, card);
        set_text(u.info, t);
    }
    draw_status(&s);
    if (u.dirty || s.seq != u.seq_shown) {
        u.dirty = 0;
        u.seq_shown = s.seq;
        draw_list(s.n);
        if (u.reading)
            draw_reader();
    }
}

void pocsag_ui_dial(int steps)
{
    struct pocsag_entry m;
    int at = 0, n = 0;

    if (!u.built || !steps)
        return;
    for (; !pocsag_rx_get(n, &m, 0, 0); n++)
        if (m.id == u.picked_id)
            at = n;
    if (!n)
        return;
    at = u.picked_id ? at + steps : steps > 0 ? steps - 1 : 0;  /* clockwise: down, to older ones */
    at = at < 0 ? 0 : at >= n ? n - 1 : at;
    if (!pocsag_rx_get(at, &m, 0, 0))
        u.picked_id = m.id;
    u.dirty = 1;
}

int pocsag_ui_back(void)
{
    if (!u.built || !u.reading)
        return 0;
    set_reading(0);
    return 1;
}

void pocsag_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    if (u.tuned)
        kit_rx_tune(KIT_RX_MAIN, u.was_hz, u.was_mode);    /* the radio as the page found it */
    pocsag_rx_want(0);                  /* the listener let go (keying allowed again), the task ends */
}
