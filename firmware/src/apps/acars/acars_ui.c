/* MENU > DIGITAL > ACARS: see acars_ui.h. Receive only. */
#include <string.h>
#include "acars_msg.h"
#include "acars_rx.h"
#include "acars_ui.h"
#include "dig_cfg.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "kit_scan.h"
#include "kit_time.h"
#include "lang.h"
#include "popup.h"
#include "theme.h"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define ROW_H    18
#define ROWS     7
#define LIST_Y   40                     /* under the info line and the column heads */
#define READ_Y   22
#define READ_H   (LIST_Y + ROWS * ROW_H - READ_Y + 2)
#define BODY_Y   54                     /* in the reader */
#define BODY_LINES 6                    /* semi_12 lines in the reader at once */
#define SEL_BG   UI_SELECT               /* the row picked, as MEMORY's */

/* kept in the settings file (app/dig_cfg.h, bytes 669..670) with SAVE,
 * and read again when the page opens */
static int chan;                        /* acars_chan_hz[]'s: the one CHAN chose */

/* CHAN and SAVE into the settings (saved a few seconds later) */
static void save_cfg(void)
{
    struct dig_cfg d;
    struct acars_rx_status s;

    dig_cfg_load(&d);
    acars_rx_status(&s);
    d.acars.chan = chan;
    d.acars.save = !!s.save;
    dig_cfg_store(&d);
}

/* SCAN: aircraft and ground stations talk in short bursts, often in twos
 * and threes on one channel */
static struct kit_scan scan = { .dwell_ms = 8000, .hold_ms = 12000 };

static struct {
    lv_obj_t *root, *info, *heads, *row[ROWS], *row_l[ROWS], *status, *note;
    lv_obj_t *chan_val, *save_val, *read_lbl, *scan_val;
    lv_obj_t *reader, *r_head, *r_sub, *r_pos, *r_body;
    void (*exit)(void);
    int built, reading, first, scroll, dirty;
    uint32_t picked_id;                 /* the message picked; 0 the newest */
    uint32_t seq_shown, picked_shown;
    int save_shown, chan_shown, scan_shown;
    uint32_t heard;                     /* blocks heard, good and not */
    uint32_t status_colour;
    /* the radio as the page found it, put back when it closes */
    uint32_t was_hz;
    int was_mode, tuned;
} u;

static char body[ACARS_TEXT + 1];       /* the message being read */

static uint32_t hz_now(void)
{
    struct kit_rx rx;

    kit_rx_get(KIT_RX_MAIN, &rx);
    return rx.hz;
}

/* the channel the radio is on (within 5 kHz), -1 none */
static int chan_now(void)
{
    uint32_t hz = hz_now();

    for (int i = 0; i < ACARS_CHANS; i++)
        if (hz + 5000 > acars_chan_hz[i] && hz < acars_chan_hz[i] + 5000)
            return i;
    return -1;
}

/* the radio to channel @c in AM (receive tuning only); 0, or -1 if the
 * radio cannot receive there (said on the page) */
static int tune(int c)
{
    uint32_t hz = acars_chan_hz[c];
    struct kit_rx rx;

    if (!kit_rx_can(KIT_RX_MAIN, hz, KIT_AM)) {
        kit_note(tr(STR_ACARS_CANNOT_TUNE));
        return -1;
    }
    if (!u.tuned) {                     /* the first time: what to go back to */
        kit_rx_get(KIT_RX_MAIN, &rx);
        u.was_hz = rx.hz;
        u.was_mode = rx.mode;
        u.tuned = 1;
    }
    kit_rx_tune(KIT_RX_MAIN, hz, KIT_AM);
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
    int c = chan_now();

    (void)e;
    kit_scan_stop(&scan);
    c = c < 0 ? chan : (c + 1) % ACARS_CHANS;
    if (!tune(c)) {
        chan = c;
        save_cfg();
    }
}

static void on_scan(lv_event_t *e)
{
    int c = chan_now();

    (void)e;
    if (scan.on) {
        kit_scan_stop(&scan);
        return;
    }
    c = c < 0 ? chan : c;
    if (!tune(c))
        kit_scan_start(&scan, c, ticks() / TICKS_PER_MS);
}

static void on_save(lv_event_t *e)
{
    struct acars_rx_status s;

    (void)e;
    acars_rx_status(&s);
    acars_rx_save(!s.save);
    save_cfg();
}

static void set_reading(int on)
{
    u.reading = on;
    if (on)
        lv_obj_remove_flag(u.reader, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(u.reader, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(u.read_lbl, on ? tr(STR_ACARS_LIST) : tr(STR_ACARS_READ));
    u.scroll = 0;
    u.dirty = 1;
}

static void on_read(lv_event_t *e)
{
    (void)e;
    set_reading(!u.reading);
}

static void on_row(lv_event_t *e)
{
    struct acars_entry m;
    int k = (int)(intptr_t)lv_event_get_user_data(e) + u.first;

    if (!acars_rx_get(k, &m, 0, 0)) {
        u.picked_id = m.id;
        set_reading(1);
    }
}

static void on_body(lv_event_t *e)
{
    (void)e;
    u.scroll += BODY_LINES - 1;         /* a page down; past the end: back to the top */
    u.dirty = 1;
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
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, &ui_font_bold_16, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, val ? 1 : 7);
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
    u.r_pos = clipped(u.reader, 6, 36, LIST_W - 14, &ui_font_semi_12, UI_AMBER);
    b = ui_box(u.reader, 2, BODY_Y, LIST_W - 6, READ_H - BODY_Y - 3);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_body, LV_EVENT_CLICKED, 0);
    u.r_body = ui_text(b, &ui_font_semi_12, UI_FG, "");
    lv_label_set_long_mode(u.r_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.r_body, LIST_W - 14);
    lv_obj_set_pos(u.r_body, 4, 0);
}

void acars_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    struct dig_cfg d;

    dig_cfg_load(&d);                   /* CHAN and SAVE as last saved */
    chan = d.acars.chan;
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.info = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    u.heads = clipped(root, LIST_X + 6, top + 22, LIST_W - 10, &ui_font_semi_12, UI_DIM);
    lv_label_set_text(u.heads, tr(STR_ACARS_HEADS));
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *b = ui_box(root, LIST_X, top + LIST_Y + i * ROW_H, LIST_W, ROW_H);

        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row[i] = b;
        u.row_l[i] = clipped(b, 4, 2, LIST_W - 8, &ui_font_semi_12, UI_FG);
    }
    u.status = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 4, LIST_W - 8, &ui_font_semi_12, UI_FG);
    u.note = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_ACARS_LEGAL));
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.note, LIST_W - 8);
    lv_obj_set_pos(u.note, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 20);
    key(top + 4, 40, on_chan, tr(STR_ACARS_CHAN), 0, &u.chan_val);
    key(top + 48, 40, on_save, tr(STR_ACARS_SAVE), 0, &u.save_val);
    key(top + 92, 34, on_read, tr(STR_ACARS_READ), &u.read_lbl, 0);
    key(top + 130, 40, on_scan, tr(STR_ACARS_SCAN), 0, &u.scan_val);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0, 0));
    build_reader(top);
    u.save_shown = u.chan_shown = u.scan_shown = -2;
    kit_scan_stop(&scan);
    u.seq_shown = 0xFFFFFFFFu;
    u.dirty = 1;
    u.built = 1;
    if (chan < 0 || chan >= ACARS_CHANS)
        chan = 0;
    tune(chan);
    acars_rx_want(1);
    if (d.acars.save >= 0)
        acars_rx_save(d.acars.save);    /* else as the receiver has it */
    acars_ui_update();
}

/* the list's rows */
static void draw_list(int n)
{
    struct acars_entry m;
    char t[120];
    int at = 0;

    for (int k = 0; k < n; k++)
        if (!acars_rx_get(k, &m, 0, 0) && m.id == u.picked_id)
            at = k;
    if (at < u.first)
        u.first = at;
    if (at >= u.first + ROWS)
        u.first = at - ROWS + 1;
    if (u.first > (n > ROWS ? n - ROWS : 0))
        u.first = n > ROWS ? n - ROWS : 0;
    for (int i = 0; i < ROWS; i++) {
        int k = u.first + i;

        if (acars_rx_get(k, &m, body, sizeof body)) {
            lv_label_set_text(u.row_l[i], i == 0 && !n ? tr(STR_ACARS_NONE_YET) : "");
            lv_obj_set_style_text_color(u.row_l[i], ui_c(UI_DIM), 0);
            lv_obj_set_style_bg_opa(u.row[i], LV_OPA_TRANSP, 0);
            continue;
        }
        acars_row(t, sizeof t, &m, body);
        lv_label_set_text(u.row_l[i], t);
        lv_obj_set_style_text_color(u.row_l[i], ui_c(!m.bcs_ok ? UI_AMBER : m.has_pos ? UI_CYAN : UI_FG), 0);
        lv_obj_set_style_bg_opa(u.row[i], u.picked_id && k == at ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

/* the reader: the message picked (or the newest) */
static void draw_reader(void)
{
    struct acars_entry m;
    char t[120], p[32];
    const char *b;
    int k;

    for (k = 0; !acars_rx_get(k, &m, 0, 0); k++)
        if (!u.picked_id || m.id == u.picked_id)
            break;
    if (acars_rx_get(k, &m, 0, 0)) {    /* dropped from the list meanwhile: the newest */
        u.picked_id = 0;
        k = 0;
    }
    if (acars_rx_get(k, &m, body, sizeof body)) {
        u.picked_shown = 0;
        lv_label_set_text(u.r_head, tr(STR_ACARS_NONE_YET));
        lv_label_set_text(u.r_sub, "");
        lv_label_set_text(u.r_pos, "");
        lv_label_set_text(u.r_body, "");
        return;
    }
    u.picked_shown = m.id;
    lv_snprintf(t, sizeof t, tr(STR_ACARS_READ_HEAD), m.reg[0] ? m.reg : "-", m.flight[0] ? m.flight : "-",
                m.label, m.block_id ? m.block_id : '-');
    lv_label_set_text(u.r_head, t);
    if (m.date)
        lv_snprintf(p, sizeof p, "%02d:%02d", m.time >> 11, m.time >> 5 & 63);
    else
        lv_snprintf(p, sizeof p, "--:--");
    lv_snprintf(t, sizeof t, tr(STR_ACARS_READ_SUB), p, (unsigned long)(m.hz / 1000000),
                (unsigned long)(m.hz % 1000000 / 1000),
                m.bcs_ok ? tr(STR_ACARS_BCS_OK) : tr(STR_ACARS_BCS_FAILED), m.complete ? "" : tr(STR_ACARS_INCOMPLETE));
    lv_label_set_text(u.r_sub, t);
    lv_obj_set_style_text_color(u.r_sub, ui_c(m.bcs_ok ? UI_DIM : UI_AMBER), 0);
    if (m.has_pos) {
        acars_pos_text(p, sizeof p, &m);
        lv_snprintf(t, sizeof t, tr(STR_ACARS_POS_UNCONFIRMED), p);
    } else {
        t[0] = 0;
    }
    lv_label_set_text(u.r_pos, t);
    acars_reader_text(body);
    b = acars_reader_row(body, u.scroll);
    if (!b) {                           /* past the end: back to the top */
        u.scroll = 0;
        b = body;
    }
    lv_label_set_text(u.r_body, b);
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

static void draw_status(const struct acars_rx_status *s)
{
    uint32_t colour;
    char t[120];
    int cpu10 = (int)(s->us_per_s / 100);      /* tenths of a percent of the CPU */
    struct kit_rx rx;

    kit_rx_get(KIT_RX_MAIN, &rx);
    if (s->no_mem)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (rx.mode != KIT_AM)
        lv_snprintf(t, sizeof t, "%s", tr(STR_ACARS_NOT_AM));
    else if (!rx.open)
        lv_snprintf(t, sizeof t, "%s", tr(STR_ACARS_SQUELCH));
    else if (!s->run)
        lv_snprintf(t, sizeof t, "%s", tr(STR_ACARS_STARTING));
    else if (s->bad)
        lv_snprintf(t, sizeof t, "%s", tr(STR_ACARS_REFUSED));
    else
        lv_snprintf(t, sizeof t, tr(STR_ACARS_COUNTS), (unsigned)s->counts.good, (unsigned)s->counts.failed,
                    cpu10 / 10, cpu10 % 10, s->state & SBX_ACARS_IN_BLOCK ? tr(STR_ACARS_RECEIVING) : "");
    set_text(u.status, t);
    colour = s->run && !s->bad && !s->no_mem && rx.mode == KIT_AM
             ? (s->state & SBX_ACARS_IN_BLOCK ? UI_GREEN : UI_FG) : UI_AMBER;
    if (colour != u.status_colour) {
        u.status_colour = colour;
        lv_obj_set_style_text_color(u.status, ui_c(colour), 0);
    }
}

void acars_ui_update(void)
{
    struct acars_rx_status s;
    char t[96];
    int c;

    if (!u.built)
        return;
    acars_rx_status(&s);
    c = chan_now();
    {
        uint32_t heard = s.counts.good + s.counts.failed;
        int to = kit_scan_turn(&scan, ACARS_CHANS, c, s.state & SBX_ACARS_IN_BLOCK || heard != u.heard,
                               ticks() / TICKS_PER_MS);

        u.heard = heard;
        if (to >= 0)
            tune(to);
    }
    if (scan.on != u.scan_shown) {
        u.scan_shown = scan.on;
        lv_label_set_text(u.scan_val, scan.on ? tr(STR_ACARS_ON) : tr(STR_ACARS_OFF));
        lv_obj_set_style_text_color(u.scan_val, ui_c(scan.on ? UI_CYAN : UI_DIM), 0);
    }
    if (c != u.chan_shown) {
        u.chan_shown = c;
        if (c < 0) {
            lv_label_set_text(u.chan_val, "-");
        } else {
            lv_snprintf(t, sizeof t, "%lu.%03lu", (unsigned long)(acars_chan_hz[c] / 1000000),
                        (unsigned long)(acars_chan_hz[c] % 1000000 / 1000));
            lv_label_set_text(u.chan_val, t);
        }
    }
    if (s.save != u.save_shown) {
        u.save_shown = s.save;
        lv_label_set_text(u.save_val, s.save ? tr(STR_ACARS_ON) : tr(STR_ACARS_OFF));
        lv_obj_set_style_text_color(u.save_val, ui_c(s.save ? UI_CYAN : UI_DIM), 0);
    }
    {
        uint32_t hz = hz_now();
        const char *card = s.error ? tr(STR_ACARS_CARD_ERROR) : "";

        lv_snprintf(t, sizeof t, tr(STR_ACARS_INFO), (unsigned long)(hz / 1000000),
                    (unsigned long)(hz % 1000000 / 1000), s.n, (unsigned)s.written, card);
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

void acars_ui_dial(int steps)
{
    struct acars_entry m;
    int at = 0, n = 0;

    if (!u.built || !steps)
        return;
    for (; !acars_rx_get(n, &m, 0, 0); n++)
        if (m.id == u.picked_id)
            at = n;
    if (!n)
        return;
    at = u.picked_id ? at + steps : steps > 0 ? steps - 1 : 0;  /* clockwise: down, to older ones */
    at = at < 0 ? 0 : at >= n ? n - 1 : at;
    if (!acars_rx_get(at, &m, 0, 0))
        u.picked_id = m.id;
    u.scroll = 0;
    u.dirty = 1;
}

int acars_ui_back(void)
{
    if (!u.built || !u.reading)
        return 0;
    set_reading(0);
    return 1;
}

void acars_ui_closed(void)
{
    if (!u.built)
        return;
    kit_scan_stop(&scan);
    u.built = 0;
    u.root = 0;
    acars_rx_want(0);                   /* the task ends, its block back to the heap */
    if (u.tuned)
        kit_rx_tune(KIT_RX_MAIN, u.was_hz, u.was_mode);    /* the radio as the page found it */
}
