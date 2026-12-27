/* The APRS page: see aprs_ui.h */
#include <string.h>
#include "aprs_note.h"
#include "aprs_rx.h"
#include "aprs_tx.h"
#include "aprs_digi.h"
#include "aprs_timer.h"
#include "gen_tx_text.h"
#include "dig_cfg2.h"
#include "FreeRTOS.h"
#include "task.h"
#include "aprs_ui.h"
#include "aprs_map_card.h"
#include "gps.h"
#include "entry.h"
#include "lib.h"
#include "heap_room.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "stn_touch.h"
#include "theme.h"
#include "lang.h"

#define APRS_HZ 144390000u              /* the US APRS channel */
#define ROWS    6
#define ROW_H   34
#define KEYS_X  (LV_HOR_RES - 70)
#define KEY_H    25                    /* RADAR .. TX+ */
#define KEY_STEP 26                    /* seven keys plus return fit the column (#13 added TX+) */
#define LIST_W  (KEYS_X - 6)
#define RADAR_W LIST_W                  /* the radar's window */
#define RADAR_H (ROWS * ROW_H)
#define DOT     6
#define SEL_BG  UI_SELECT                /* the row picked, as MEMORY's */
#define SCALE0  500u                    /* m a pixel at the start: 50 km to the window's top */
#define OFFER_MS 120000                 /* a frequency heard is offered (QSY) this long */

static struct aprs_snap snap;           /* the receiver's copy, drawn */
static uint32_t scale = SCALE0;         /* kept from one opening to the next */
static int radar_on;                    /* the view: kept too */

static struct {
    lv_obj_t *root, *freq, *mode, *status, *view_key, *tune_key, *timer_key, *timer_l;
    int timer_shown;                    /* TIMER's look as drawn: running or not */
    char bcn_shown[64];                 /* the beacon's line as last drawn */
    lv_obj_t *list, *row[ROWS], *call[ROWS], *sym[ROWS], *dist[ROWS], *brg[ROWS], *age[ROWS];
    lv_obj_t *cmt[ROWS], *path[ROWS];
    lv_obj_t *radar, *none, *north, *ring[APRS_RINGS], *ring_l[APRS_RINGS];
    lv_obj_t *dot[APRS_DOTS], *dot_l[APRS_DOTS];
    lv_obj_t *map_canvas, *credit;      /* job 11: the street map behind the radar, and its ODbL credit */
    uint16_t *map_buf;                  /* the heap buffer the canvas shows (0 none) */
    int map_opened;                     /* the overlay was asked of the remote task */
    uint32_t map_gen_shown;             /* the last redraw drawn */
    void (*exit)(void);
    uint32_t seq_shown, hz_shown;
    int mode_shown, dirty;
    int no_mem;                         /* aprs_rx_no_mem(), as shown */
    int first;                          /* the list's row at the top */
    char sel[APRS_CALL];                /* the station picked ("" none) */
    uint32_t note_seq;                  /* the newest notice shown */
    struct aprs_notice offer;           /* a frequency offered: QSY (kind AN_NONE: none) */
    uint32_t offer_at;
} a;

static uint32_t tuned_hz(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;
}

static int same(const char *x, const char *y)
{
    return !strcmp(x, y);
}

/* the picked station's row in the copy, -1 none */
static int sel_row(void)
{
    if (!a.sel[0])
        return -1;
    for (int i = 0; i < snap.n_rows; i++)
        if (same(snap.row[i].call, a.sel))
            return i;
    return -1;
}

static void pick(int i)
{
    if (i < 0 || i >= snap.n_rows)
        return;
    memcpy(a.sel, snap.row[i].call, APRS_CALL);
    if (i < a.first)
        a.first = i;
    if (i >= a.first + ROWS)
        a.first = i - ROWS + 1;
    a.dirty = 1;
}

static void zoom(int steps)
{
    if (!radar_on) {                    /* the list has no scale: say so */
        menu_ui_note(tr(STR_APRS_IN_OUT_THE_RADAR));
        return;
    }
    scale = aprs_scale_step(scale, steps);
    aprs_rx_view(RADAR_W, RADAR_H, scale);
}

static uint32_t ms_now(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void set_offer(int on)
{
    if (!on)
        a.offer.kind = AN_NONE;
    lv_label_set_text(lv_obj_get_child(a.tune_key, 0), on ? tr(STR_APRS_QSY) : tr(STR_APRS_TUNE));
    lv_obj_set_style_text_color(lv_obj_get_child(a.tune_key, 0), ui_c(on ? UI_AMBER : UI_FG), 0);
}

/* QSY: the frequency offered, listened to (receive tuning only), when the
 * operator touches it; never by itself */
static void qsy(void)
{
    uint32_t hz = a.offer.khz * 1000u;
    char f[40], t[96];

    aprs_note_freq_text(f, sizeof f, &a.offer);
    if (a.offer.khz > UINT32_MAX / 1000 || !radio_can_tune(hz) || !radio_mode_ok(a.offer.mode, hz)) {
        lv_snprintf(t, sizeof t, tr(STR_APRS_QSY_CANNOT), f);
        menu_ui_note(t);
        set_offer(0);
        return;
    }
    radio_request(hz, a.offer.mode);
    lv_snprintf(t, sizeof t, tr(STR_APRS_QSY_DONE), f);
    menu_ui_note(t);
    set_offer(0);
}

static void on_tune(lv_event_t *e)
{
    (void)e;
    if (a.offer.kind == AN_FREQ) {
        qsy();
        return;
    }
    if (!radio_can_tune(APRS_HZ) || !radio_mode_ok(RADIO_FM, APRS_HZ)) {
        menu_ui_note(tr(STR_APRS_APRS_144_390_MHZ));
        return;
    }
    radio_request(APRS_HZ, RADIO_FM);   /* receive tuning only */
    menu_ui_note(tr(STR_APRS_APRS_144_390_MHZ_2));
}

static void show_view(void)
{
    if (radar_on) {
        lv_obj_add_flag(a.list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(a.radar, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(a.radar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(a.list, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(lv_obj_get_child(a.view_key, 0), !radar_on ? tr(STR_APRS_RADAR) :
                      aprs_map_overlay_on() ? tr(STR_APRS_LIST) : tr(STR_APRS_MAP));
    a.dirty = 1;
}

static void on_view(lv_event_t *e)
{
    /* the key names the next view: the list, the radar, the radar with the
     * street map behind it */
    (void)e;
    if (!radar_on) {
        aprs_map_overlay_set(0);
        radar_on = 1;
    } else if (!aprs_map_overlay_on()) {
        aprs_map_overlay_set(1);
    } else {
        radar_on = 0;
    }
    show_view();
}

static void on_in(lv_event_t *e)
{
    (void)e;
    zoom(-1);
}

static void on_out(lv_event_t *e)
{
    (void)e;
    zoom(1);
}

/* BEACON: one position beacon now (aprs_tx.h: locked until its bench
 * check; Transmit OFF and the rest refuse, the status line says why).
 * Never again by itself */
static void on_beacon(lv_event_t *e)
{
    (void)e;
    aprs_tx_beacon();
    a.dirty = 1;
}

_Static_assert(DIG_CFG2_APRS_LO == APRS_TIMER_MIN_MIN && DIG_CFG2_APRS_HI == APRS_TIMER_MAX_MIN,
               "dig_cfg2 keeps TIMER's minutes in the timer's range");

/* TIMER: the minutes typed (5..60) start the timed beacon (aprs_tx.h:
 * locked until its bench check; the ENT key is the touch that arms it);
 * TIMER again (STOP) stops it */
static void minutes_typed(const char *text)
{
    int min = 0;

    if (!text || !text[0])
        return;
    for (int i = 0; text[i] >= '0' && text[i] <= '9' && i < 3; i++)
        min = min * 10 + (text[i] - '0');
    if (min >= APRS_TIMER_MIN_MIN && min <= APRS_TIMER_MAX_MIN) {
        struct dig_cfg2 c;              /* the number offered next time, after a restart too */

        dig_cfg2_load(&c);
        c.aprs.minutes = min;
        dig_cfg2_store(&c);
    }
    aprs_tx_timer_start(min);
    a.dirty = 1;
}

static void on_timer(lv_event_t *e)
{
    char t[8];

    (void)e;
    if (aprs_tx_timer_on()) {
        aprs_tx_timer_stop();
    } else {
        struct dig_cfg2 c;

        dig_cfg2_load(&c);              /* only the number offered: ENT is still the operator's start */
        format(t, sizeof t, "%d", c.aprs.minutes);
        ui_entry_open(tr(STR_APRS_TIMER_MINUTES), UI_ENTRY_DIGITS, t, 2, minutes_typed);
    }
    a.dirty = 1;
}

/* The TX+ popup: SmartBeaconing on/off and the digipeater off/fill-in/wide
 * (aprs_tx.h, aprs_digi.h). Both go through the guarded transmit path and
 * are bench-locked; a refusal (Transmit OFF, the bench lock, no call, no
 * touch, not FM) is shown as a note. Every change is a touch here, so the
 * operator arms it; nothing turns on by itself. */
static struct {
    lv_obj_t *smart, *digi;             /* the two toggle keys, 0 when the popup is closed */
} bpop;

static void bpop_refresh(void)
{
    if (bpop.smart) {
        int on = aprs_tx_smart_on();

        lv_label_set_text(lv_obj_get_child(bpop.smart, 0), on ? tr(STR_APRS_ON) : tr(STR_APRS_OFF));
        ui_tile_style(bpop.smart, on ? UI_TILE_AMBER : UI_TILE_NORMAL);
    }
    if (bpop.digi) {
        int m = aprs_digi_mode();

        lv_label_set_text(lv_obj_get_child(bpop.digi, 0),
                          m == APRS_DIGI_WIDE ? tr(STR_APRS_WIDE)
                          : m == APRS_DIGI_FILLIN ? tr(STR_APRS_FILLIN) : tr(STR_APRS_OFF));
        ui_tile_style(bpop.digi, m != APRS_DIGI_OFF ? UI_TILE_AMBER : UI_TILE_NORMAL);
    }
}

static void on_smart(lv_event_t *e)
{
    (void)e;
    if (aprs_tx_smart_on()) {
        aprs_tx_smart_stop();
    } else {
        int why = aprs_tx_smart_start();

        if (why)                        /* TXG_OK is 0; else say why (Transmit OFF, lock, no call ...) */
            menu_ui_note(gen_tx_why_tr(why));
    }
    bpop_refresh();
    a.dirty = 1;
}

static void on_digi(lv_event_t *e)
{
    int m = aprs_digi_mode();
    int next = m == APRS_DIGI_OFF ? APRS_DIGI_FILLIN : m == APRS_DIGI_FILLIN ? APRS_DIGI_WIDE : APRS_DIGI_OFF;
    int why;

    (void)e;
    why = aprs_digi_set(next);          /* Off always succeeds; on may be refused */
    if (why && next != APRS_DIGI_OFF)
        menu_ui_note(gen_tx_why_tr(why));
    bpop_refresh();
    a.dirty = 1;
}

static void bpop_closed(void)
{
    bpop.smart = bpop.digi = 0;
}

static lv_obj_t *bpop_toggle(lv_obj_t *card, int y, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(card, 150, y, 150, 30);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, ""));
    return k;
}

static void on_bpop(lv_event_t *e)
{
    lv_obj_t *card = ui_popup_open(60, 46, 360, 180, tr(STR_APRS_TX_SETUP), bpop_closed);
    lv_obj_t *l;

    (void)e;
    l = ui_text(card, &ui_font_bold_16, UI_FG, tr(STR_APRS_SMART_BEACON));
    lv_obj_set_pos(l, 14, 44);
    bpop.smart = bpop_toggle(card, 40, on_smart);
    l = ui_text(card, &ui_font_semi_12, UI_DIM, tr(STR_APRS_SMART_HELP));
    lv_obj_set_pos(l, 14, 70);
    l = ui_text(card, &ui_font_bold_16, UI_FG, tr(STR_APRS_DIGIPEATER));
    lv_obj_set_pos(l, 14, 102);
    bpop.digi = bpop_toggle(card, 98, on_digi);
    l = ui_text(card, &ui_font_semi_12, UI_DIM, tr(STR_APRS_DIGI_HELP));
    lv_obj_set_pos(l, 14, 128);
    bpop_refresh();
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (a.exit)
        a.exit();
}

/* a row held (a touch picks it), or a dot of the radar touched: its station;
 * the place it sent is the world map's (stn_heard.c) */
static int pick_call(const char *call, struct stn_open *o)
{
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", call);
    lv_snprintf(o->h.mode, sizeof o->h.mode, "APRS");
    o->h.have = 1;
    for (int i = 0; i < snap.n_rows; i++)
        if (same(snap.row[i].call, call)) {
            o->h.ago_s = snap.row[i].age_s;
            lv_snprintf(o->h.text, sizeof o->h.text, "%s", snap.row[i].comment);
        }
    return 1;
}

static int pick_row(intptr_t r, struct stn_open *o)
{
    int i = a.first + (int)r;

    return i >= 0 && i < snap.n_rows ? pick_call(snap.row[i].call, o) : 0;
}

static int pick_dot(intptr_t user, struct stn_open *o)
{
    struct stn_near n;
    int at = -1;

    (void)user;
    stn_near_begin(&n, a.radar);
    for (int i = 0; i < snap.n_dots; i++)
        if (stn_near(&n, snap.dot[i].x, snap.dot[i].y))
            at = i;
    return at >= 0 ? pick_call(snap.dot[at].call, o) : 0;
}

static void on_row(lv_event_t *e)
{
    pick(a.first + (int)(intptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name)
{
    lv_obj_t *k = ui_box(a.root, KEYS_X, y, 64, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, name));
    return k;
}

/* a label cut at @w pixels */
static lv_obj_t *clipped(lv_obj_t *parent, const lv_font_t *font, uint32_t colour, int w)
{
    lv_obj_t *l = ui_text(parent, font, colour, "");

    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(l, w);
    return l;
}

static void build_list(int top)
{
    a.list = ui_box(a.root, 0, top + 2, LIST_W, RADAR_H);
    for (int r = 0; r < ROWS; r++) {
        lv_obj_t *b = ui_box(a.list, 0, r * ROW_H, LIST_W, ROW_H);
        lv_obj_t *l;

        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, ui_c(UI_EDGE), 0);
        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        stn_touch(b, STN_HOLD, pick_row, r);
        a.row[r] = b;
        a.call[r] = l = clipped(b, &ui_font_bold_16, UI_CYAN, 98);
        lv_obj_set_pos(l, 6, 1);
        a.sym[r] = l = ui_text(b, &ui_font_semi_14, UI_DIM, "");
        lv_obj_set_pos(l, 106, 2);
        a.dist[r] = l = clipped(b, &ui_font_semi_14, UI_FG, 68);
        lv_obj_set_pos(l, 134, 2);
        a.brg[r] = l = ui_text(b, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(l, 208, 2);
        a.age[r] = l = ui_text(b, &ui_font_semi_14, UI_AMBER, "");
        lv_obj_align(l, LV_ALIGN_TOP_RIGHT, -6, 2);
        a.cmt[r] = l = clipped(b, &ui_font_semi_12, UI_FG, 236);
        lv_obj_set_pos(l, 6, 19);
        a.path[r] = l = clipped(b, &ui_font_semi_12, UI_DIM, 150);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(l, LV_ALIGN_TOP_RIGHT, -6, 19);
    }
}

static void build_radar(int top)
{
    lv_obj_t *c;

    a.radar = ui_box(a.root, 0, top + 2, RADAR_W, RADAR_H);
    stn_touch(a.radar, STN_TAP, pick_dot, 0);
    lv_obj_set_style_bg_opa(a.radar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(a.radar, ui_c(0x05080C), 0);
    lv_obj_set_style_border_width(a.radar, 1, 0);
    lv_obj_set_style_border_color(a.radar, ui_c(UI_EDGE_DIM), 0);
    /* job 11: the street-map canvas FIRST, so the rings and dots sit over
     * it. Its buffer comes from the remote task (aprs_map_card); hidden and
     * empty until then, and whenever the overlay is off or there is no map. */
    a.map_canvas = lv_canvas_create(a.radar);
    lv_obj_remove_style_all(a.map_canvas);
    lv_obj_set_pos(a.map_canvas, 0, 0);
    lv_obj_add_flag(a.map_canvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(a.map_canvas, LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < APRS_RINGS; i++) {
        a.ring[i] = c = ui_box(a.radar, 0, 0, 2, 2);
        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_border_color(c, ui_c(UI_EDGE), 0);
        a.ring_l[i] = ui_text(a.radar, &ui_font_semi_12, UI_DIM, "");
    }
    c = ui_box(a.radar, RADAR_W / 2 - 5, RADAR_H / 2, 11, 1);     /* us: a cross */
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, ui_c(UI_GREEN), 0);
    c = ui_box(a.radar, RADAR_W / 2, RADAR_H / 2 - 5, 1, 11);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, ui_c(UI_GREEN), 0);
    a.north = ui_text(a.radar, &ui_font_semi_12, UI_DIM, "N");
    lv_obj_align(a.north, LV_ALIGN_TOP_MID, 0, 1);
    for (int i = 0; i < APRS_DOTS; i++) {
        a.dot[i] = c = ui_box(a.radar, 0, 0, DOT, DOT);
        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        a.dot_l[i] = ui_text(a.radar, &ui_font_semi_12, UI_FG, "");
    }
    a.none = ui_text(a.radar, &ui_font_semi_14, UI_DIM, tr(STR_APRS_NO_GPS_POSITION_NO));
    lv_obj_center(a.none);
    /* job 11: the OpenStreetMap credit (ODbL), shown only with the overlay */
    a.credit = ui_text(a.radar, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(a.credit, LV_ALIGN_BOTTOM_LEFT, 3, -2);
    lv_obj_add_flag(a.credit, LV_OBJ_FLAG_HIDDEN);
}

void aprs_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&a, 0, sizeof a);
    a.root = root;
    a.exit = exit;
    a.mode_shown = -1;
    a.seq_shown = aprs_rx_seq() + 1;    /* draw at once */
    /* the frequency on the title's line, left of the title */
    a.freq = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(a.freq, 8, 2);
    a.mode = ui_text(root, &ui_font_bold_16, UI_GREEN, "");
    lv_obj_set_pos(a.mode, 92, 2);
    build_list(top);
    build_radar(top);
    a.status = clipped(root, &ui_font_semi_12, UI_DIM, LIST_W - 8);
    lv_obj_set_pos(a.status, 8, top + 2 + RADAR_H + 3);
    /* seven keys of KEY_H every KEY_STEP, then the return key, all on the
     * screen (2026-12-19: it was 8 pixels off the bottom, at top + 200,
     * and a touch where the other pages have it hit TIMER) */
    a.view_key = key(top + 2, KEY_H, on_view, tr(STR_APRS_RADAR));
    key(top + 2 + KEY_STEP, KEY_H, on_in, tr(STR_APRS_IN));
    key(top + 2 + 2 * KEY_STEP, KEY_H, on_out, tr(STR_APRS_OUT));
    a.tune_key = key(top + 2 + 3 * KEY_STEP, KEY_H, on_tune, tr(STR_APRS_TUNE));
    key(top + 2 + 4 * KEY_STEP, KEY_H, on_beacon, tr(STR_APRS_BEACON));
    a.timer_key = key(top + 2 + 5 * KEY_STEP, KEY_H, on_timer, 0);
    a.timer_l = ui_text(a.timer_key, &ui_font_bold_16, UI_FG, tr(STR_APRS_TIMER));
    lv_obj_center(a.timer_l);
    a.timer_shown = -1;
    key(top + 2 + 6 * KEY_STEP, KEY_H, on_bpop, tr(STR_APRS_TXPLUS));   /* SMART and DIGI */
    {
        struct aprs_notice n;

        a.note_seq = aprs_note_latest(&n);    /* the notices from now on */
    }
    ui_return_icon(key(top + 2 + 7 * KEY_STEP + 2, UI_POPUP_RETURN_H, on_return, 0));
    show_view();
    aprs_rx_view(RADAR_W, RADAR_H, scale);
    aprs_rx_on(1);
}

static void draw_list(void)
{
    int sel = sel_row();
    char t[24];

    if (a.first > snap.n_rows - ROWS)
        a.first = snap.n_rows - ROWS;
    if (a.first < 0)
        a.first = 0;
    for (int r = 0; r < ROWS; r++) {
        int i = a.first + r;
        const struct aprs_row *w = &snap.row[i];

        lv_obj_set_style_bg_opa(a.row[r], i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        if (i >= snap.n_rows) {
            lv_label_set_text(a.call[r], "");
            lv_label_set_text(a.sym[r], "");
            lv_label_set_text(a.dist[r], "");
            lv_label_set_text(a.brg[r], "");
            lv_label_set_text(a.age[r], "");
            lv_label_set_text(a.cmt[r], "");
            lv_label_set_text(a.path[r], "");
            continue;
        }
        lv_label_set_text(a.call[r], w->call);
        lv_label_set_text(a.sym[r], w->sym);
        lv_label_set_text(a.dist[r], w->dist);
        if (w->brg >= 0)
            lv_snprintf(t, sizeof t, "%d %s", w->brg, aprs_compass(w->brg));
        else
            t[0] = 0;
        lv_label_set_text(a.brg[r], t);
        aprs_age_text(w->age_s, t, sizeof t);
        lv_label_set_text(a.age[r], t);
        lv_label_set_text(a.cmt[r], w->comment);
        lv_label_set_text(a.path[r], w->path[0] ? w->path : tr(STR_APRS_DIRECT));
    }
}

static void draw_radar(void)
{
    int cx = RADAR_W / 2, cy = RADAR_H / 2, sel = sel_row();
    const char *sel_call = sel >= 0 ? snap.row[sel].call : "";

    if (snap.fix)
        lv_obj_add_flag(a.none, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_clear_flag(a.none, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < APRS_RINGS; i++) {
        if (i >= snap.n_rings) {
            lv_obj_add_flag(a.ring[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(a.ring_l[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        int r = snap.ring[i].r;

        lv_obj_set_pos(a.ring[i], cx - r, cy - r);
        lv_obj_set_size(a.ring[i], 2 * r + 1, 2 * r + 1);
        lv_obj_clear_flag(a.ring[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(a.ring_l[i], snap.ring[i].label);
        lv_obj_set_pos(a.ring_l[i], cx + 3, cy - r + 1);   /* inside the ring, right of north */
        lv_obj_clear_flag(a.ring_l[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < APRS_DOTS; i++) {
        const struct aprs_dot *d = &snap.dot[i];
        int picked;

        if (i >= snap.n_dots) {
            lv_obj_add_flag(a.dot[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(a.dot_l[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        picked = sel_call[0] && same(d->call, sel_call);
        lv_obj_set_pos(a.dot[i], d->x - DOT / 2, d->y - DOT / 2);
        lv_obj_set_style_bg_color(a.dot[i], ui_c(picked ? UI_AMBER : UI_CYAN), 0);
        lv_obj_set_style_opa(a.dot[i], d->fade, 0);
        lv_obj_clear_flag(a.dot[i], LV_OBJ_FLAG_HIDDEN);
        if (d->draw || picked) {        /* the call, unless a nearer one is in its way */
            lv_label_set_text(a.dot_l[i], d->call);
            lv_obj_set_style_text_color(a.dot_l[i], ui_c(picked ? UI_AMBER : UI_FG), 0);
            lv_obj_set_style_opa(a.dot_l[i], d->fade, 0);
            lv_obj_set_pos(a.dot_l[i], d->x + DOT, d->y - 8);
            lv_obj_clear_flag(a.dot_l[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(a.dot_l[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void draw_status(void)
{
    char t[96], lost[24] = "";

    if (aprs_tx_status(t, sizeof t)) {  /* the beacon: sending, or what became of it */
        lv_label_set_text(a.status, t);
        return;
    }
    if (aprs_digi_status(t, sizeof t)) {    /* the digipeater, while it is on */
        lv_label_set_text(a.status, t);
        return;
    }

    if (snap.lost)
        lv_snprintf(lost, sizeof lost, tr(STR_APRS_AUDIO_LOST), (unsigned long)snap.lost);
    if (a.no_mem)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (radio.mode != RADIO_FM)
        lv_snprintf(t, sizeof t, tr(STR_APRS_APRS_IS_FM_ON));
    else if (!snap.fix)
        lv_snprintf(t, sizeof t, tr(STR_APRS_STATIONS_FRAMES_NO_GPS), snap.stations,
                    (unsigned long)snap.frames, lost);
    else
        lv_snprintf(t, sizeof t, tr(STR_APRS_STATIONS_FRAMES), snap.stations, (unsigned long)snap.frames, lost);
    lv_label_set_text(a.status, t);
}

/* a new notice: said on the screen; a frequency offered on the QSY key */
static void notices(void)
{
    struct aprs_notice n;
    char t[128], f[40];

    if (a.offer.kind == AN_FREQ && ms_now() - a.offer_at >= OFFER_MS)
        set_offer(0);
    if (aprs_note_latest(&n) == a.note_seq)
        return;
    a.note_seq = n.seq;
    if (n.kind == AN_MSG) {
        lv_snprintf(t, sizeof t, tr(STR_APRS_NOTE_MSG), n.call, n.text);
    } else if (n.kind == AN_NEAR) {
        lv_snprintf(t, sizeof t, tr(STR_APRS_NOTE_NEAR), n.call, (unsigned)(n.dist_m / 1000),
                    (unsigned)(n.dist_m % 1000 / 100));
    } else if (n.kind == AN_FREQ) {
        aprs_note_freq_text(f, sizeof f, &n);
        if (n.qsy)                      /* tr() takes a name, not a value */
            lv_snprintf(t, sizeof t, tr(STR_APRS_NOTE_QSY), n.call, f);
        else
            lv_snprintf(t, sizeof t, tr(STR_APRS_NOTE_FREQ), n.call, f);
        a.offer = n;
        a.offer_at = ms_now();
        set_offer(1);
    } else {
        return;
    }
    menu_ui_note(t);
}

/* job 11: a 1x1 dummy so the canvas never points at the heap buffer after
 * the remote task has (or is about to have) freed it */
static uint16_t map_dummy[1];

static void map_detach(void)
{
    if (a.map_canvas) {
        lv_canvas_set_buffer(a.map_canvas, map_dummy, 1, 1, LV_COLOR_FORMAT_RGB565);
        lv_obj_add_flag(a.map_canvas, LV_OBJ_FLAG_HIDDEN);
    }
    if (a.credit)
        lv_obj_add_flag(a.credit, LV_OBJ_FLAG_HIDDEN);
    a.map_buf = 0;
    if (a.map_opened) {                 /* the remote task frees the block on its next pass */
        aprs_map_card_close();
        a.map_opened = 0;
    }
}

/* job 11: the street map behind the radar. Feeds the remote task the
 * radar's own view (our place, the scale), points the canvas at the buffer
 * it lends, and redraws when the map changes. Receive only. */
static void map_tick(void)
{
    uint16_t bw = 0, bh = 0, *buf;
    uint32_t g;

    if (!radar_on || !aprs_map_overlay_on()) {   /* off, or the list view: nothing, give it back */
        if (a.map_opened || a.map_buf)
            map_detach();
        return;
    }
    if (!a.map_opened) {
        aprs_map_card_open(RADAR_W, RADAR_H);
        a.map_opened = 1;
    }
    aprs_map_card_view(gps.on && gps.fix, gps.lat_e6, gps.lon_e6, scale);
    buf = aprs_map_card_buffer(&bw, &bh);
    if (!a.map_canvas)
        return;
    if (!buf) {                         /* the remote task has not taken the buffer yet */
        if (a.map_buf) {                /* or gave the last one back: not that one any more */
            lv_canvas_set_buffer(a.map_canvas, map_dummy, 1, 1, LV_COLOR_FORMAT_RGB565);
            lv_obj_add_flag(a.map_canvas, LV_OBJ_FLAG_HIDDEN);
            a.map_buf = 0;
        }
        return;
    }
    if (a.map_buf != buf) {
        lv_canvas_set_buffer(a.map_canvas, (void *)buf, bw, bh, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_size(a.map_canvas, bw, bh);
        a.map_buf = buf;
        a.map_gen_shown = aprs_map_card_gen() - 1;    /* show the first draw */
    }
    lv_obj_clear_flag(a.map_canvas, LV_OBJ_FLAG_HIDDEN);
    g = aprs_map_card_gen();
    if (g != a.map_gen_shown) {
        struct aprs_map_result r;

        a.map_gen_shown = g;
        lv_obj_invalidate(a.map_canvas);
        aprs_map_card_status(&r);
        if (r.has_map && r.credit_len) {
            lv_label_set_text(a.credit, (const char *)r.credit);
            lv_obj_clear_flag(a.credit, LV_OBJ_FLAG_HIDDEN);
        } else if (gps.on && gps.fix) {
            lv_label_set_text(a.credit, tr(STR_APRS_NO_MAP_HERE));
            lv_obj_clear_flag(a.credit, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(a.credit, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void aprs_ui_update(void)
{
    char t[24];
    uint32_t seq;

    aprs_tx_poll();                     /* what became of a beacon; the timer */
    if (!a.root)
        return;
    map_tick();                         /* job 11: the street map behind the radar */
    if (aprs_tx_timer_on() != a.timer_shown) {  /* TIMER: STOP (amber) while it runs */
        a.timer_shown = aprs_tx_timer_on();
        lv_label_set_text(a.timer_l, a.timer_shown ? tr(STR_APRS_TIMER_STOP) : tr(STR_APRS_TIMER));
        ui_tile_style(a.timer_key, a.timer_shown ? UI_TILE_AMBER : UI_TILE_NORMAL);
    }
    notices();
    {
        char bcn[64] = "";

        aprs_tx_status(bcn, sizeof bcn);
        if (strcmp(bcn, a.bcn_shown)) {  /* the beacon's line changed (or its note ran out) */
            memcpy(a.bcn_shown, bcn, sizeof bcn);
            a.dirty = 1;
        }
    }
    if (tuned_hz() != a.hz_shown) {
        uint32_t hz = a.hz_shown = tuned_hz();

        lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                    (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
        lv_label_set_text(a.freq, t);
        a.dirty = 1;
    }
    if (radio.mode != a.mode_shown) {
        a.mode_shown = radio.mode;
        lv_label_set_text(a.mode, radio.mode == RADIO_FM ? "FM" : "");
        a.dirty = 1;
    }
    if (aprs_rx_no_mem() != a.no_mem) {
        a.no_mem = aprs_rx_no_mem();
        a.dirty = 1;
    }
    seq = aprs_rx_seq();
    if (seq == a.seq_shown && !a.dirty)
        return;
    if (seq != a.seq_shown)
        aprs_rx_snap(&snap);
    a.seq_shown = seq;
    a.dirty = 0;
    draw_status();
    if (radar_on)
        draw_radar();
    else
        draw_list();
}

void aprs_ui_dial(int steps)
{
    int r;

    if (!a.root || !steps)
        return;
    if (radar_on) {
        zoom(-steps);                   /* clockwise: in */
        return;
    }
    r = sel_row();
    r = r < 0 ? (steps > 0 ? a.first : a.first + ROWS - 1) : r + steps;  /* clockwise: down the list */
    if (r > snap.n_rows - 1)
        r = snap.n_rows - 1;
    if (r < 0)
        r = 0;
    pick(r);
}

void aprs_ui_closed(void)
{
    map_detach();                       /* job 11: drop the canvas's buffer, the remote task frees it */
    aprs_tx_stop();                     /* nobody left to see it: the beacon stopped */
    aprs_digi_off();                    /* the digipeater too */
    a.root = 0;
    aprs_rx_on(0);
}
