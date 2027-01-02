/* The NAVTEX receive page: see navtex_ui.h */
#include <string.h>
#include "dig_cfg.h"
#include "dig_cfg2.h"
#include "dig_rx.h"
#include "dig_tune.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "kit_radio.h"
#include "kit_scan.h"
#include "kit_time.h"
#include "navtex_msg.h"
#include "navtex_rx.h"
#include "navtex_ui.h"
#include "theme.h"
#include "lang.h"

#define SPAN_HZ  1500                   /* across the waterfall */
#define CENTER   1000                   /* TUNE: the tones' centre, audio Hz */
#define SHIFT    170                    /* M.476-5: 170 Hz, B (mark) the higher */
#define STEP_HZ  10                     /* a MULTI step */
#define C_LO     (300 + SHIFT / 2)      /* the centre's range */
#define C_HI     (SPAN_HZ - SHIFT / 2)
#define SNAP     4
#define SNAP_MIN10 60
#define KEY_H    34
#define KEY_DY   37
#define VIEW_Y   52                     /* the views: over the info line and the text */
#define VIEW_H   157
#define VIEW_W   (DIG_UI_KEYS_X - 4)
#define LIST_W   112
#define ROW_H    17
#define ROWS     9
#define READ_X   (LIST_W + 6)
#define READ_W   (VIEW_W - READ_X - 4)
#define BODY_Y   32
#define BODY_LINES 7                    /* semi_12 lines in the reader at once */
#define CELL_W   26
#define CELL_H   17
#define GRID_X   64
#define SCAN_W   56                     /* FILTER: a channel's cell */
#define SEL_BG   UI_SELECT               /* the row picked, as MEMORY's */

enum { V_LIVE, V_MSGS, V_FILTER };
enum { K_ALL = 100, K_SCAN = 200 };     /* FILTER's cells past the 52 letters */

/* TUNE's channels: ITU-R M.540-2 (518 kHz), and 490 and 4209.5 kHz,
 * the IMO NAVTEX Manual's national and HF NAVTEX frequencies */
static const uint32_t chan_hz[] = { 518000, 490000, 4209500 };
static const char *const chan_name[] = { "518", "490", "4209.5" };
#define CHANS ((int)(sizeof chan_hz / sizeof chan_hz[0]))

/* TUNE's last step, SCAN. A message begins with at least 10 s of phasing
 * (ITU-R M.540-2), and the pause between two with 5 s of it */
static struct kit_scan scan = { .dwell_ms = 15000, .hold_ms = 20000 };

/* the tones' centre: saved in the settings (dig_cfg2.h) and read when the
 * page opens; the view kept while the radio is on (not saved) */
static int center = CENTER, view;

_Static_assert(CHANS == 3, "dig_cfg.h: scan_off has a bit for each");
_Static_assert(DIG_CFG2_NAVTEX_DEF == CENTER && DIG_CFG2_NAVTEX_LO == C_LO && DIG_CFG2_NAVTEX_HI == C_HI,
               "dig_cfg2 keeps NAVTEX's centre in the page's range");
/* the filter: kept in the settings file (app/dig_cfg.h, bytes 660..667),
 * with AUTO SAVE (byte 659), and read again when the page opens */
static uint32_t stations = NAVTEX_ALL, subjects = NAVTEX_ALL;
static uint8_t scan_off;                /* SCAN leaves these channels out (chan_hz's bits) */
static uint32_t picked_id;              /* MSGS: the message picked; 0 the newest */

static struct {
    struct dig_page p;
    lv_obj_t *mark_line, *space_line, *tune_val, *msgs_val, *filter_val, *auto_val, *key5;
    lv_obj_t *msgs, *row[ROWS], *row_l[ROWS], *r_head, *r_sub, *r_body;
    lv_obj_t *filter, *kind_cell[26], *stn_cell[26], *scan_cell[3], *f_note;
    int center_shown, chan_shown, scan_shown, n_shown, hidden_shown, auto_shown, view_shown, sig_shown, off_shown;
    int scroll, first;                  /* MSGS: the body's first line; the list's first row */
    int dirty;                          /* MSGS: to be drawn again */
    uint32_t seq_shown;                 /* MSGS: navtex_rx's seq drawn */
    uint32_t picked_shown;              /* MSGS: the message drawn (picked_id, or the newest) */
    uint32_t filt_shown_st, filt_shown_su;
} r;

static char body[NAVTEX_TEXT + 1];      /* the message being read */

/* the filter and AUTO SAVE as last saved; AUTO SAVE left as the receiver
 * has it until it was changed once */
static void load(void)
{
    struct dig_cfg d;
    struct navtex_rx_status s;

    dig_cfg_load(&d);
    stations = d.navtex.stations;
    subjects = d.navtex.subjects;
    scan_off = d.navtex.scan_off;
    navtex_rx_status(&s);
    if (d.navtex.autosave >= 0 && d.navtex.autosave != !!s.autosave)
        navtex_rx_autosave(d.navtex.autosave);
}

/* the page's choices into the settings (saved a few seconds later) */
static void save(void)
{
    struct dig_cfg d;
    struct navtex_rx_status s;

    dig_cfg_load(&d);
    navtex_rx_status(&s);
    d.navtex.stations = stations;
    d.navtex.subjects = subjects;
    d.navtex.scan_off = scan_off;
    d.navtex.autosave = !!s.autosave;
    dig_cfg_store(&d);
}

/* the channel the radio is on (its station frequency within 2 kHz), -1 none */
static int chan_now(void)
{
    struct kit_rx rx;
    uint32_t st;

    kit_rx_get(KIT_RX_MAIN, &rx);
    st = rx.mode == KIT_LSB ? rx.hz - (uint32_t)center : rx.hz + (uint32_t)center;

    for (int i = 0; i < CHANS; i++)
        if (st + 2000 > chan_hz[i] && st < chan_hz[i] + 2000)
            return i;
    return -1;
}

static void start(void)
{
    center = center < C_LO ? C_LO : center > C_HI ? C_HI : center;
    dig_rx_navtex(center);
    {
        struct dig_cfg2 c;              /* settings.c writes the card 5 s after the last step */

        dig_cfg2_load(&c);
        c.navtex.center = center;
        dig_cfg2_store(&c);
    }
}

static void on_tune(lv_event_t *e)
{
    int c = chan_now() + 1;

    (void)e;
    center = CENTER;
    start();
    if (scan.on || c < CHANS) {         /* the next channel; out of SCAN, the first */
        c = scan.on ? 0 : c;
        kit_scan_stop(&scan);
    } else {
        c = kit_scan_next(CHANS, CHANS - 1, scan_off);      /* the first not left out */
        kit_scan_start(&scan, c, ticks() / TICKS_PER_MS);
    }
    kit_rx_tune(KIT_RX_MAIN, chan_hz[c] - CENTER, KIT_USB);   /* receive tuning only */
}

static void set_view(int v)
{
    view = v;
    if (v == V_MSGS)
        lv_obj_remove_flag(r.msgs, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(r.msgs, LV_OBJ_FLAG_HIDDEN);
    if (v == V_FILTER)
        lv_obj_remove_flag(r.filter, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(r.filter, LV_OBJ_FLAG_HIDDEN);
    r.dirty = 1;
}

static void on_msgs(lv_event_t *e)
{
    (void)e;
    set_view(view == V_MSGS ? V_LIVE : V_MSGS);
}

static void on_filter(lv_event_t *e)
{
    (void)e;
    set_view(view == V_FILTER ? V_LIVE : V_FILTER);
}

static void on_auto(lv_event_t *e)
{
    struct navtex_rx_status s;

    (void)e;
    navtex_rx_status(&s);
    navtex_rx_autosave(!s.autosave);
    save();
}

static void on_key5(lv_event_t *e)
{
    (void)e;
    if (view == V_MSGS && r.picked_shown)
        navtex_rx_save(r.picked_shown);
    else if (view != V_MSGS)
        dig_rx_clear();
}

static void on_wf(lv_event_t *e)
{
    int bin = DIG_HZ_BIN(dig_page_touch_hz(&r.p));

    (void)e;
    bin = dig_snap(r.p.db, r.p.bins, bin, SNAP, r.p.floor10, SNAP_MIN10);
    /* the touch is on one tone or between them: the centre there, or
     * half the shift from the tone towards the touch's side is not
     * knowable; the centre goes where touched, AFC does the rest (60 Hz) */
    center = DIG_BIN_HZ(bin);
    start();
}

static void on_row(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e) + r.first;
    int idx[NAVTEX_LIST], n = navtex_rx_shown(stations, subjects, idx);
    struct navtex_entry m;

    if (k < n && !navtex_rx_get(idx[k], &m, 0, 0)) {
        picked_id = m.id;
        r.scroll = 0;
        r.dirty = 1;
    }
}

static void on_body(lv_event_t *e)
{
    (void)e;
    r.scroll += BODY_LINES - 1;         /* a page down; past the end: back to the top */
    r.dirty = 1;
}

static void on_cell(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (k >= K_SCAN) {                  /* a channel in SCAN or not; one at least stays */
        uint8_t off = scan_off ^ (uint8_t)(1u << (k - K_SCAN));

        if (off != (1u << CHANS) - 1)
            scan_off = off;
    } else if (k >= K_ALL) {
        stations = subjects = NAVTEX_ALL;
    } else if (k >= 26) {
        stations ^= 1u << (k - 26);
    } else if (!navtex_mandatory((char)('A' + k))) {
        subjects ^= 1u << k;
    }
    r.dirty = 1;
    save();
}

static lv_obj_t *clipped(lv_obj_t *parent, const lv_font_t *font, uint32_t colour, int w)
{
    lv_obj_t *l = ui_text(parent, font, colour, "");

    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(l, w);
    return l;
}

static lv_obj_t *panel(lv_obj_t *root, int top)
{
    lv_obj_t *b = ui_box(root, 2, top + VIEW_Y, VIEW_W, VIEW_H);

    lv_obj_set_style_bg_color(b, ui_c(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(b, ui_c(UI_EDGE), 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    return b;
}

static void build_msgs(lv_obj_t *root, int top)
{
    lv_obj_t *b;

    r.msgs = panel(root, top);
    for (int i = 0; i < ROWS; i++) {
        b = ui_box(r.msgs, 1, 2 + i * ROW_H, LIST_W, ROW_H);
        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        r.row[i] = b;
        r.row_l[i] = clipped(b, &ui_font_semi_12, UI_FG, LIST_W - 8);
        lv_obj_set_pos(r.row_l[i], 5, 1);
    }
    b = ui_box(r.msgs, LIST_W + 2, 2, 1, VIEW_H - 6);
    lv_obj_set_style_bg_color(b, ui_c(UI_EDGE), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    r.r_head = clipped(r.msgs, &ui_font_semi_14, UI_CYAN, READ_W);
    lv_obj_set_pos(r.r_head, READ_X, 1);
    r.r_sub = clipped(r.msgs, &ui_font_semi_12, UI_DIM, READ_W);
    lv_obj_set_pos(r.r_sub, READ_X, 17);
    b = ui_box(r.msgs, READ_X, BODY_Y, READ_W, VIEW_H - BODY_Y - 3);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_body, LV_EVENT_CLICKED, 0);
    r.r_body = ui_text(b, &ui_font_semi_12, UI_FG, "");
    lv_label_set_long_mode(r.r_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(r.r_body, READ_W);
}

static lv_obj_t *cell(lv_obj_t *parent, int x, int y, int w, int k, const char *t)
{
    lv_obj_t *c = ui_box(parent, x, y, w, CELL_H - 2), *l;

    ui_tile_style(c, UI_TILE_NORMAL);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(c, on_cell, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    l = ui_text(c, &ui_font_semi_12, UI_FG, t);
    lv_obj_center(l);
    return c;
}

static void build_filter(lv_obj_t *root, int top)
{
    lv_obj_t *l;
    char t[2] = { 0, 0 };

    r.filter = panel(root, top);
    l = ui_text(r.filter, &ui_font_semi_12, UI_DIM, tr(STR_NAVTEX_KINDS));
    lv_obj_set_pos(l, 6, 4);
    l = ui_text(r.filter, &ui_font_semi_12, UI_DIM, tr(STR_NAVTEX_STATIONS));
    lv_obj_set_pos(l, 6, 4 + 2 * CELL_H + 8);
    for (int k = 0; k < 26; k++) {
        int x = GRID_X + (k % 13) * CELL_W, y = 2 + (k / 13) * CELL_H;

        t[0] = (char)('A' + k);
        r.kind_cell[k] = cell(r.filter, x, y, CELL_W - 2, k, t);
        r.stn_cell[k] = cell(r.filter, x, y + 2 * CELL_H + 8, CELL_W - 2, 26 + k, t);
    }
    cell(r.filter, 6, 4 * CELL_H + 18, 46, K_ALL, tr(STR_NAVTEX_ALL));
    r.f_note = ui_text(r.filter, &ui_font_semi_12, UI_FG, "");
    lv_label_set_long_mode(r.f_note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(r.f_note, VIEW_W - GRID_X - 6);
    lv_obj_set_pos(r.f_note, GRID_X, 4 * CELL_H + 18);
    l = ui_text(r.filter, &ui_font_semi_12, UI_DIM, tr(STR_NAVTEX_SCAN));
    lv_obj_set_pos(l, 6, VIEW_H - CELL_H - 2);
    for (int i = 0; i < CHANS; i++)
        r.scan_cell[i] = cell(r.filter, GRID_X + i * (SCAN_W + 2), VIEW_H - CELL_H - 2, SCAN_W, K_SCAN + i, chan_name[i]);
}

void navtex_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const char *const scale[4] = { "0", "500", "1 kHz", "1.5 kHz" };

    load();                             /* the filter and AUTO SAVE as last saved */
    {
        struct dig_cfg2 c;

        dig_cfg2_load(&c);
        center = c.navtex.center;
    }
    memset(&r, 0, sizeof r);
    kit_scan_stop(&scan);
    dig_page_build(&r.p, root, top, exit, SPAN_HZ, scale, 300);
    lv_obj_add_event_cb(r.p.wf, on_wf, LV_EVENT_CLICKED, 0);
    r.space_line = dig_page_line(&r.p, UI_CYAN);
    r.mark_line = dig_page_line(&r.p, UI_AMBER);
    dig_page_key(&r.p, top + 2, KEY_H, on_tune, tr(STR_NAVTEX_TUNE), &r.tune_val);
    dig_page_key(&r.p, top + 2 + KEY_DY, KEY_H, on_msgs, tr(STR_NAVTEX_MSGS), &r.msgs_val);
    dig_page_key(&r.p, top + 2 + 2 * KEY_DY, KEY_H, on_filter, tr(STR_NAVTEX_FILTER), &r.filter_val);
    dig_page_key(&r.p, top + 2 + 3 * KEY_DY, KEY_H, on_auto, tr(STR_NAVTEX_AUTO_SAVE), &r.auto_val);
    r.key5 = dig_page_key(&r.p, top + 2 + 4 * KEY_DY, KEY_H, on_key5, tr(STR_NAVTEX_CLEAR), 0);
    dig_page_return(&r.p, top + 190);
    build_msgs(root, top);
    build_filter(root, top);
    r.center_shown = r.chan_shown = r.n_shown = r.hidden_shown = r.auto_shown = r.view_shown = -1;
    r.sig_shown = -1;
    r.chan_shown = -2;                  /* never a channel: drawn at once, "-" included */
    set_view(view == V_FILTER ? V_LIVE : view);
    start();
}

/* the list's rows and the reader */
static void draw_msgs(const struct navtex_rx_status *s)
{
    int idx[NAVTEX_LIST], n = navtex_rx_shown(stations, subjects, idx), at = 0, lines = 0;
    struct navtex_entry m;
    char t[96];
    const char *b;

    for (int k = 0, found = 0; k <= n; k++) {   /* the one picked, or the newest */
        if (k == n) {
            if (!found)
                picked_id = 0;          /* dropped, or hidden: the newest, followed */
        } else if (!navtex_rx_get(idx[k], &m, 0, 0) && m.id == picked_id) {
            at = k;
            found = 1;
        }
    }
    if (at < r.first)
        r.first = at;
    if (at >= r.first + ROWS)
        r.first = at - ROWS + 1;
    if (r.first > (n > ROWS ? n - ROWS : 0))
        r.first = n > ROWS ? n - ROWS : 0;
    for (int i = 0; i < ROWS; i++) {
        int k = r.first + i;

        if (k >= n || navtex_rx_get(idx[k], &m, 0, 0)) {
            lv_label_set_text(r.row_l[i], "");
            lv_obj_set_style_bg_opa(r.row[i], LV_OPA_TRANSP, 0);
            continue;
        }
        lv_snprintf(t, sizeof t, "%c%c%02d %s%s", m.station, m.subject, m.serial,
                    m.errors ? "*" : " ", m.saved & 1 ? tr(STR_NAVTEX_SD) : "");
        lv_label_set_text(r.row_l[i], t);
        lv_obj_set_style_text_color(r.row_l[i], ui_c(m.complete ? UI_FG : UI_AMBER), 0);
        lv_obj_set_style_bg_opa(r.row[i], k == at ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    if (!n || navtex_rx_get(idx[at], &m, body, sizeof body)) {
        r.picked_shown = 0;
        lv_label_set_text(r.r_head, s->n ? tr(STR_NAVTEX_ALL_HIDDEN_BY_FILTER) : tr(STR_NAVTEX_NO_MESSAGES_YET));
        lv_label_set_text(r.r_sub, "");
        lv_label_set_text(r.r_body, s->n ? "" : tr(STR_NAVTEX_A_MESSAGE_SHOWS_HERE));
        return;
    }
    r.picked_shown = m.id;
    lv_snprintf(t, sizeof t, "%c%c%02d  %s", m.station, m.subject, m.serial, navtex_kind_name(m.subject));
    lv_label_set_text(r.r_head, t);
    lv_snprintf(t, sizeof t, tr(STR_NAVTEX_KHZ_LOST), m.date ? m.time >> 11 : 0,
                m.date ? m.time >> 5 & 63 : 0, (unsigned long)(m.hz / 1000),
                (unsigned long)(m.hz % 1000 / 100), m.errors, m.complete ? "" : tr(STR_NAVTEX_CUT_SHORT),
                m.saved & 1 ? "  " : "", m.saved & 1 ? m.name : "");
    if (!m.date)
        memcpy(t, "--:--", 5);
    lv_label_set_text(r.r_sub, t);
    /* the body from line r.scroll; past the end: back to the top */
    b = body;
    for (const char *c = body; *c && lines < r.scroll; c++)
        if (*c == '\n') {
            lines++;
            b = c + 1;
        }
    if (lines < r.scroll) {
        r.scroll = 0;
        b = body;
    }
    lv_label_set_text(r.r_body, b);
}

static void draw_filter(void)
{
    char t[128];
    int hk = navtex_hidden_kinds(subjects), hs = navtex_hidden_stations(stations);

    for (int k = 0; k < 26; k++) {
        int must = navtex_mandatory((char)('A' + k));
        int kon = must || (subjects >> k & 1), son = stations >> k & 1;

        lv_obj_set_style_text_color(lv_obj_get_child(r.kind_cell[k], 0),
                                    ui_c(must ? UI_GREEN : kon ? UI_CYAN : UI_FAINT), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(r.stn_cell[k], 0), ui_c(son ? UI_CYAN : UI_FAINT), 0);
    }
    for (int i = 0; i < CHANS; i++)
        lv_obj_set_style_text_color(lv_obj_get_child(r.scan_cell[i], 0), ui_c(scan_off >> i & 1 ? UI_DIM : UI_CYAN), 0);
    if (hk || hs)
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_HIDING_KIND_AND_STATION), hk, hk == 1 ? "" : "s", hs, hs == 1 ? "" : "s");
    else
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_NOTHING_HIDDEN_A_B));
    lv_label_set_text(r.f_note, t);
}

void navtex_ui_update(void)
{
    struct dig_rx_status s;
    struct navtex_rx_status ns;
    char t[96];
    int c, hidden, on, idx[NAVTEX_LIST], shown;
    struct kit_rx rx;

    if (!r.p.root)
        return;
    kit_rx_get(KIT_RX_MAIN, &rx);
    dig_page_update(&r.p);
    dig_rx_status(&s);
    navtex_rx_status(&ns);
    if (center != r.center_shown) {
        r.center_shown = center;
        dig_page_line_at(&r.p, r.space_line, center - SHIFT / 2);
        dig_page_line_at(&r.p, r.mark_line, center + SHIFT / 2);
    }
    c = chan_now();
    {
        int from = scan.at, to = kit_scan_turn(&scan, CHANS, c, s.mode == DIG_NAVTEX && (s.signal || s.navtex & SBX_NAVTEX_IN_MSG),
                               ticks() / TICKS_PER_MS);

        if (to >= 0)
            to = scan.at = kit_scan_next(CHANS, from, scan_off);
        if (to >= 0 && to != from) {    /* the only one: it stays, its decoder undisturbed */
            dig_rx_navtex(center);      /* nothing of the last channel's */
            kit_rx_tune(KIT_RX_MAIN, chan_hz[to] - (uint32_t)center, KIT_USB);
        }
    }
    if (c != r.chan_shown || scan.on != r.scan_shown) {
        r.chan_shown = c;
        r.scan_shown = scan.on;
        lv_label_set_text(r.tune_val, scan.on ? tr(STR_NAVTEX_SCAN) : c < 0 ? "-" : chan_name[c]);
        lv_obj_set_style_text_color(r.tune_val, ui_c(scan.on ? UI_CYAN : UI_FG), 0);
    }
    hidden = navtex_hidden_kinds(subjects) + navtex_hidden_stations(stations);
    if (subjects != r.filt_shown_su || stations != r.filt_shown_st || scan_off != r.off_shown || hidden != r.hidden_shown) {
        r.hidden_shown = hidden;
        r.filt_shown_su = subjects;
        r.filt_shown_st = stations;
        r.off_shown = scan_off;
        if (hidden)
            lv_label_set_text_fmt(r.filter_val, "-%d", hidden);
        else
            lv_label_set_text(r.filter_val, tr(STR_NAVTEX_ALL));
        lv_obj_set_style_text_color(r.filter_val, ui_c(hidden ? UI_AMBER : UI_FG), 0);
        draw_filter();
    }
    if (ns.autosave != r.auto_shown) {
        r.auto_shown = ns.autosave;
        lv_label_set_text(r.auto_val, ns.autosave ? tr(STR_NAVTEX_ON) : tr(STR_NAVTEX_OFF));
        lv_obj_set_style_text_color(r.auto_val, ui_c(ns.autosave ? UI_CYAN : UI_DIM), 0);
    }
    if (view != r.view_shown) {
        r.view_shown = view;
        lv_label_set_text(lv_obj_get_child(r.key5, 0), view == V_MSGS ? tr(STR_NAVTEX_SAVE) : tr(STR_NAVTEX_CLEAR));
    }
    shown = navtex_rx_shown(stations, subjects, idx);
    if (ns.n != r.n_shown) {
        r.n_shown = ns.n;
        lv_label_set_text_fmt(r.msgs_val, "%d", ns.n);
    }
    if (view == V_MSGS && (r.dirty || ns.seq != r.seq_shown || (picked_id && picked_id != r.picked_shown))) {
        r.dirty = 0;
        r.seq_shown = ns.seq;
        draw_msgs(&ns);                 /* no pick yet: the newest, followed */
    }
    on = s.mode == DIG_NAVTEX && s.signal;
    lv_snprintf(t, sizeof t, tr(STR_NAVTEX_NAVTEX_CENTRE_HZ_AFC), center,
                on ? tr(STR_NAVTEX_PHASED) : tr(STR_NAVTEX_HUNTING), s.navtex & SBX_NAVTEX_REVERSED ? tr(STR_NAVTEX_REV) : "", s.afc);
    dig_page_set(r.p.info, r.p.info_shown, t);
    if (on != r.sig_shown) {
        r.sig_shown = on;
        lv_obj_set_style_text_color(r.p.info, ui_c(on ? UI_GREEN : UI_FG), 0);
    }
    if (rx.mode != KIT_USB && rx.mode != KIT_LSB)
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_NAVTEX_THE_RADIO_IN));
    else if (!rx.open)
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_THE_SQUELCH_IS_CLOSED));
    else if (s.no_mem)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (s.mode != DIG_NAVTEX)
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_STARTING_THE_DECODER));
    else if (s.bad)
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_THE_DECODER_REFUSED_THIS));
    else if (ns.note[0] && (ns.busy || ns.error))
        lv_snprintf(t, sizeof t, "%s", ns.note);
    else if (view == V_MSGS && shown < ns.n)
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_OF_MESSAGES_SHOWN_HIDDEN), shown, ns.n, ns.n - shown);
    else if (s.navtex & SBX_NAVTEX_IN_MSG)
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_RECEIVING_A_MESSAGE));
    else if (on)
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_IN_STEP_WAITING_FOR));
    else
        lv_snprintf(t, sizeof t, tr(STR_NAVTEX_HUNTING_FOR_PHASING_STATIO));
    dig_page_set(r.p.status, r.p.status_shown, t);
}

void navtex_ui_dial(int steps)
{
    int idx[NAVTEX_LIST], n, at = 0;
    struct navtex_entry m;

    if (!r.p.root)
        return;
    if (view != V_MSGS) {
        center += steps * STEP_HZ;
        start();
        return;
    }
    n = navtex_rx_shown(stations, subjects, idx);
    if (!n)
        return;
    for (int k = 0; k < n; k++) {
        navtex_rx_get(idx[k], &m, 0, 0);
        if (m.id == r.picked_shown)
            at = k;
    }
    at += steps;                        /* clockwise: down the list, to older ones */
    at = at < 0 ? 0 : at >= n ? n - 1 : at;
    if (!navtex_rx_get(idx[at], &m, 0, 0))
        picked_id = m.id;
    r.scroll = 0;
    r.dirty = 1;
}

int navtex_ui_back(void)
{
    if (!r.p.root || view == V_LIVE)
        return 0;
    set_view(V_LIVE);
    return 1;
}

void navtex_ui_closed(void)
{
    kit_scan_stop(&scan);
    dig_page_closed(&r.p);       /* the waterfall's pixels given back */
    dig_rx_off();
}
