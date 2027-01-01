/* MENU > TOOLS > TUNER: see tuner_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "lang.h"
#include "menu_ui.h"
#include "meters.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "theme.h"
#include "tuner.h"
#include "tuner_run.h"
#include "tuner_ui.h"
#include "tx_guard.h"

#define KEY_W    UI_POPUP_RETURN_W
#define KEY_H    UI_POPUP_RETURN_H
#define COL_X    (LV_HOR_RES - 10 - KEY_W)      /* TUNE and the return key, the figures over them */
#define L_X      10
#define R_X      (COL_X + KEY_W)
#define BAR_X    52                             /* both bars, after their tags */
#define BAR_W    (COL_X - 6 - BAR_X)
#define SWR_H    16
#define PO_H     10
#define CELL_N   4
#define CELL_GAP 4
#define CELL_W   ((COL_X - 6 - L_X - (CELL_N - 1) * CELL_GAP) / CELL_N)
#define CELL_H   KEY_H
#define SET_W    ((COL_X - 8 - L_X) / 2)        /* a setup key */
/* the rows, from the page's top (under its title) */
#define HEAD_Y   0                              /* TEST, the frequency, the state */
#define WHAT_Y   22                             /* what goes on, two lines */
#define SCALE_Y  59
#define SWR_Y    75
#define PO_Y     99
#define CELL_Y   117                            /* the results, and TUNE */
#define RULE_Y   154
#define SET_Y    155                            /* SETUP and how this tuner starts, two lines; its keys on the last row */

enum { TUNE_FREE, TUNE_LOCKED, TUNE_STOP };     /* the TUNE key's looks */

static struct {
    lv_obj_t *root, *head, *state, *what, *num, *over, *watts, *val[CELL_N], *hint;
    lv_obj_t *zone[3], *best, *po;      /* the SWR bar's lit part in its colours, the best's mark; the power's */
    lv_obj_t *tune, *tune_l, *lock_l, *type_l, *pow_l;
    int zone_w[3], best_x, po_w, look, is_over;         /* as shown */
    void (*exit)(void);
    uint32_t last;                      /* the poll before, ticks */
} d;

static struct tuner tu;                 /* kept while the radio is on: the last result */
static struct tuner_seen seen;          /* ... and what the last key-down read, whoever keyed */
static int held;                        /* the simulator's: not polled */

static const uint16_t state_words[TUNER_STATES] = {
    [TUNER_IDLE] = STR_TUNER_IDLE, [TUNER_ASKED] = STR_TUNER_ASKED, [TUNER_CARRIER] = STR_TUNER_CARRIER,
    [TUNER_SETTLED] = STR_TUNER_SETTLED, [TUNER_DONE] = STR_TUNER_DONE, [TUNER_NO_POWER] = STR_TUNER_NO_POWER,
    [TUNER_TIMEOUT] = STR_TUNER_TIMEOUT, [TUNER_STOPPED] = STR_TUNER_STOPPED, [TUNER_CUT] = STR_TUNER_CUT,
    [TUNER_REFUSED] = STR_TUNER_REFUSED,
};
static const uint16_t why_words[TUNER_WHYS] = {
    [TUNER_W_NONE] = STR_TUNER_W_READY, [TUNER_W_OFF] = STR_TUNER_W_OFF, [TUNER_W_LOCKED] = STR_TUNER_W_LOCKED,
    [TUNER_W_TX_OFF] = STR_TUNER_W_TX_OFF, [TUNER_W_HAND] = STR_TUNER_W_HAND, [TUNER_W_BAND] = STR_TUNER_W_BAND,
    [TUNER_W_WEAK] = STR_TUNER_W_WEAK, [TUNER_W_BUSY] = STR_TUNER_W_BUSY,
    [TUNER_W_NO_CARRIER] = STR_TUNER_W_NO_CARRIER, [TUNER_W_TUNED] = STR_TUNER_W_TUNED,
    [TUNER_W_GOOD] = STR_TUNER_W_GOOD, [TUNER_W_POOR] = STR_TUNER_W_POOR, [TUNER_W_LOW] = STR_TUNER_W_LOW,
    [TUNER_W_NO_READING] = STR_TUNER_W_NO_READING, [TUNER_W_NO_START] = STR_TUNER_W_NO_START,
    [TUNER_W_LONG] = STR_TUNER_W_LONG, [TUNER_W_TOUCH] = STR_TUNER_W_TOUCH, [TUNER_W_PTT] = STR_TUNER_W_PTT,
    [TUNER_W_PAGE] = STR_TUNER_W_PAGE, [TUNER_W_MOVED] = STR_TUNER_W_MOVED,
    [TUNER_W_PROTECT] = STR_TUNER_W_PROTECT, [TUNER_W_STUCK] = STR_TUNER_W_STUCK,
};

static int saved_type(void)
{
    uint8_t v;

    SETTINGS_FIELD(tuner_type, &v);
    return tuner_type_of(v);
}

static int saved_watts(void)
{
    uint8_t v;

    SETTINGS_FIELD(tuner_power, &v);
    return tuner_watts_of(v);
}

static int next_type(struct settings *s, void *arg)
{
    (void)arg;
    s->tuner_type = (uint8_t)tuner_type_saved((tuner_type_of(s->tuner_type) + 1) % TUNER_TYPES);
    return 1;
}

static int next_watts(struct settings *s, void *arg)
{
    (void)arg;
    s->tuner_power = (uint8_t)tuner_watts_saved(tuner_watts_of(s->tuner_power) % TUNER_W_MAX + 1);
    return 1;
}

static const char *type_text(int type)
{
    const char *n = tuner_name(type);

    return n ? n : tr_id(type == TUNER_OTHER ? STR_TUNER_TYPE_OTHER
                         : type == TUNER_BY_HAND ? STR_TUNER_TYPE_HAND : STR_MENU_OFF);
}

static void set(lv_obj_t *l, const char *text)
{
    if (strcmp(lv_label_get_text(l), text))
        lv_label_set_text(l, text);
}

static uint32_t state_colour(void)
{
    switch (tu.state) {
    case TUNER_ASKED: case TUNER_CARRIER: case TUNER_SETTLED: return UI_AMBER;
    case TUNER_DONE: return tu.why == TUNER_W_POOR ? UI_AMBER : UI_GREEN;
    case TUNER_IDLE: return UI_FG;
    default: return UI_RED;
    }
}

/* the colour of a reading, as its place on the bar */
static uint32_t swr_colour(int swr)
{
    switch (tuner_zone(swr)) {
    case TUNER_Z_GOOD: return UI_GREEN;
    case TUNER_Z_FAIR: return UI_AMBER;
    case TUNER_Z_POOR: return UI_RED;
    default: return UI_DIM;
    }
}

/* @swr's place along the SWR bar, in pixels */
static int bar_px(int swr)
{
    return tuner_bar_pos(swr) * BAR_W / TUNER_BAR_FULL;
}

/* where the bar's colour @z (0 green, 1 amber, 2 red) ends */
static int zone_end(int z)
{
    return z == 0 ? bar_px(TUNER_HAND_GOOD) : z == 1 ? bar_px(TUNER_POOR) : BAR_W;
}

/* the SWR bar lit up to @swr (0: dark), and the key-down's best marked */
static void show_bar(int swr, int best)
{
    int px = swr ? bar_px(swr) : 0, x = best ? bar_px(best) : -1;

    if (swr && px < 3)
        px = 3;                         /* 1.0 is a reading too */
    for (int z = 0, from = 0; z < 3; from = zone_end(z++)) {
        int w = px > zone_end(z) ? zone_end(z) - from : px > from ? px - from : 0;

        if (w != d.zone_w[z])
            lv_obj_set_width(d.zone[z], d.zone_w[z] = w);
    }
    if (x > BAR_W - 2)
        x = BAR_W - 2;
    if (x == d.best_x)
        return;
    d.best_x = x;
    if (x < 0)
        lv_obj_add_flag(d.best, LV_OBJ_FLAG_HIDDEN);
    else {
        lv_obj_set_x(d.best, x);
        lv_obj_remove_flag(d.best, LV_OBJ_FLAG_HIDDEN);
    }
}

/* a result's box: @swr (0: none yet) in its colour */
static void show_cell(int i, int swr)
{
    char v[16];

    set(d.val[i], swr ? meters_swr_text(v, sizeof v, swr) : "--");
    lv_obj_set_style_text_color(d.val[i], ui_c(swr_colour(swr)), 0);
}

/* the TUNE key: STOP while a tune runs; locked, and saying so, while TUNER_BENCH_OPEN is 0 */
static void show_tune(void)
{
    int look = tuner_running(&tu) ? TUNE_STOP : TUNER_BENCH_OPEN ? TUNE_FREE : TUNE_LOCKED;

    set(d.tune_l, tr_id(look == TUNE_STOP ? STR_SWR_STOP : STR_TUNER_TUNE));
    set(d.lock_l, look == TUNE_LOCKED ? tr(STR_TUNER_LOCKED) : "");
    if (look == d.look)
        return;
    d.look = look;
    ui_tile_style(d.tune, look == TUNE_LOCKED ? UI_TILE_OFF : look == TUNE_STOP ? UI_TILE_AMBER : UI_TILE_NORMAL);
    lv_obj_set_style_text_color(d.tune_l, ui_c(look == TUNE_LOCKED ? UI_DIM : UI_FG), 0);
    lv_obj_align(d.tune_l, look == TUNE_LOCKED ? LV_ALIGN_TOP_MID : LV_ALIGN_CENTER, 0, 0);
}

static void show(void)
{
    char t[320], v[24];
    int type = saved_type(), swr = seen.on ? seen.swr : 0;
    int own = tu.state == TUNER_IDLE && seen.on;        /* not TUNE's: the PTT, the key, another page */
    uint32_t hz = radio.hz;

    format(t, sizeof t, "%lu.%03lu.%02lu MHz", (unsigned long)(hz / 1000000), (unsigned long)(hz / 1000 % 1000),
           (unsigned long)(hz / 10 % 100));
    set(d.head, t);
    set(d.state, own ? tr(STR_METER_TX) : tr_id(state_words[tu.state]));
    lv_obj_set_style_text_color(d.state, ui_c(own ? UI_AMBER : state_colour()), 0);
    if (own)
        format(t, sizeof t, "%s", tr(STR_TUNER_OWN));
    else if (tuner_want(&tu) && tu.type == TUNER_BY_HAND)
        format(t, sizeof t, "%s", tr(STR_TUNER_TURN));
    else if (tuner_running(&tu))
        format(t, sizeof t, "%s", tr_id(tu.state == TUNER_SETTLED ? STR_TUNER_LETTING_GO
                                        : tu.moved ? STR_TUNER_WORKING : STR_TUNER_WAITING));
    else
        format(t, sizeof t, "%s%s%s", tr_id(why_words[tu.why]), tuner_half_done(&tu) ? "\n" : "",
               tuner_half_done(&tu) ? tr(STR_TUNER_AGAIN) : "");
    if (tu.why == TUNER_W_OFF && strchr(t, '\n'))
        *strchr(t, '\n') = 0;           /* its second line is in the setup's own words, below */
    set(d.what, t);
    lv_obj_set_style_text_color(d.what, ui_c(tu.state == TUNER_IDLE && !own ? UI_DIM : UI_FG), 0);

    /* the test: live while the transmitter is on, whoever keyed it */
    show_bar(swr, seen.best);
    format(v, sizeof v, swr ? "%d.%d" : "--", (swr > 99 ? 99 : swr) / 10, (swr > 99 ? 99 : swr) % 10);
    set(d.num, v);
    lv_obj_set_style_text_color(d.num, ui_c(swr ? swr_colour(swr) : UI_FAINT), 0);
    if ((swr > 99) != d.is_over) {      /* ">9.9": the figures' font has no > */
        d.is_over = swr > 99;
        if (d.is_over) {
            lv_obj_remove_flag(d.over, LV_OBJ_FLAG_HIDDEN);
            lv_obj_align_to(d.over, d.num, LV_ALIGN_OUT_LEFT_MID, -3, 0);
        } else
            lv_obj_add_flag(d.over, LV_OBJ_FLAG_HIDDEN);
    }
    {
        int w = seen.on && seen.mw >= 0 ? meters_po_pos(seen.mw) * BAR_W / METERS_FULL : 0;

        if (w != d.po_w)
            lv_obj_set_width(d.po, d.po_w = w);
        set(d.watts, seen.on ? meters_milli_text(v, sizeof v, seen.mw, 1, "W") : "--");
        lv_obj_set_style_text_color(d.watts, ui_c(seen.on && seen.mw >= 0 ? UI_FG : UI_FAINT), 0);
    }
    show_cell(0, seen.before);
    show_cell(1, seen.after);
    show_cell(2, seen.best);
    format(v, sizeof v, tuner_want(&tu) ? "%d s" : "--", tuner_left_s(&tu));
    set(d.val[3], v);
    lv_obj_set_style_text_color(d.val[3], ui_c(tuner_want(&tu) ? UI_FG : UI_DIM), 0);
    show_tune();

    /* the setup: the two settings, and how this tuner is started */
    set(d.type_l, type_text(type));
    format(v, sizeof v, "%d W", saved_watts());
    set(d.pow_l, v);
    set(d.hint, tr_id(type == TUNER_OFF ? STR_TUNER_W_OFF : type == TUNER_T1 ? STR_TUNER_READY_T1
                      : type == TUNER_BY_HAND ? STR_TUNER_READY_HAND : STR_TUNER_HINT));
}

static int sending(void)
{
    return radio_tx.on || tx_guard_keyed_src() >= 0 || radio_ptt_held();
}

/* TUNE, or STOP while it runs. While TUNER_BENCH_OPEN is 0 tuner_ask()
 * always refuses */
static void on_tune(lv_event_t *e)
{
    struct tuner_ask a;

    (void)e;
    if (tuner_running(&tu)) {
        tuner_stop(&tu);
        tuner_run_want(tuner_want(&tu));
        show();
        return;
    }
    held = 0;
    memset(&a, 0, sizeof a);
    a.type = saved_type();
    a.open = TUNER_BENCH_OPEN;
    a.tx_on = tx_guard_enabled();
    a.hand = tx_guard_touched_within(TUNER_HAND_MS);
    a.hz = radio.hz;
    a.mode = radio.mode;
    a.band_ok = tx_guard_freq(a.hz, RADIO_CW, 0) == TXG_OK;
    a.busy = sending() || tuner_run_busy();
    a.pct = tuner_pct(saved_watts(), radio_tx_power, tx_guard_ceiling());
    a.touches = tx_guard_touches();
    if (tuner_ask(&tu, &a)) {
        tuner_seen_init(&seen);         /* a new tune: the results are its own from here */
        tuner_run_start(a.pct);
    }
    d.last = xTaskGetTickCount();
    show();
}

/* the two settings; a touch on one while a tune runs only stops it */
static void on_type(lv_event_t *e)
{
    (void)e;
    if (tuner_running(&tu))
        tuner_stop(&tu);
    else {
        settings_update(next_type, 0);
        tuner_init(&tu);
    }
    show();
}

static void on_power(lv_event_t *e)
{
    (void)e;
    if (tuner_running(&tu))
        tuner_stop(&tu);
    else
        settings_update(next_watts, 0);
    show();
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(d.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    return k;
}

/* a setting's key: its name at the left, what is chosen (*@value) at the right */
static void setup_key(int x, int y, lv_event_cb_t cb, const char *name, lv_obj_t **value)
{
    lv_obj_t *k = key(x, y, SET_W, KEY_H, cb);

    lv_obj_align(ui_text(k, &ui_font_semi_12, UI_FG, name), LV_ALIGN_LEFT_MID, 10, 0);
    *value = ui_text(k, &ui_font_bold_16, UI_CYAN, "");
    lv_obj_align(*value, LV_ALIGN_RIGHT_MID, -10, 0);
}

/* a bar's dark ground at @y, @h high, with @tag before it */
static lv_obj_t *bar_ground(int y, int h, const char *tag)
{
    lv_obj_t *b;

    lv_obj_set_pos(ui_text(d.root, &ui_font_bold_16, UI_AMBER, tag), L_X, y + h / 2 - 10);
    b = ui_box(d.root, BAR_X, y, BAR_W, h);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, ui_c(UI_METER_DARK), 0);
    return b;
}

static lv_obj_t *fill(lv_obj_t *parent, int x, int y, int w, int h, uint32_t colour)
{
    lv_obj_t *o = ui_box(parent, x, y, w, h);

    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, ui_c(colour), 0);
    return o;
}

void tuner_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[CELL_N] = { STR_TUNER_BEFORE, STR_TUNER_AFTER, STR_TUNER_BEST, STR_TUNER_LEFT };
    static const uint8_t marks[] = { 10, 15, 20, 30, 50, 100 };        /* the SWR scale's figures, x 10 */
    const uint32_t zones[3] = { UI_GREEN, UI_AMBER, UI_RED };
    lv_obj_t *bar, *l;
    int keys_y;

    memset(&d, 0, sizeof d);
    d.root = root;
    d.exit = exit;
    d.last = xTaskGetTickCount();
    d.best_x = -1;
    d.look = -1;
    if (!tuner_running(&tu) && !held) {
        tuner_init(&tu);
        tuner_seen_init(&seen);
    }

    /* TEST: where, and what goes on */
    l = ui_text(root, &ui_font_semi_12, UI_CYAN, tr(STR_HOME_TEST));
    lv_obj_set_pos(l, L_X, top + HEAD_Y + 6);
    d.head = ui_text(root, &ui_font_semi_14, UI_DIM, "0");
    lv_obj_align_to(d.head, l, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
    d.state = ui_text(root, &ui_font_bold_18, UI_FG, "");
    lv_obj_align(d.state, LV_ALIGN_TOP_RIGHT, R_X - LV_HOR_RES, top + HEAD_Y);
    d.what = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(d.what, L_X, top + WHAT_Y);
    lv_obj_set_width(d.what, R_X - L_X);
    lv_label_set_long_mode(d.what, LV_LABEL_LONG_WRAP);

    /* the SWR: its scale, the bar in its three colours, the figures */
    for (unsigned i = 0; i < sizeof marks; i++) {
        char v[8];

        format(v, sizeof v, marks[i] % 10 ? "%d.%d" : "%d", marks[i] / 10, marks[i] % 10);
        l = ui_text(root, &ui_font_semi_12, UI_DIM, v);
        lv_obj_set_width(l, 28);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(l, BAR_X + bar_px(marks[i]) - 14, top + SCALE_Y);
    }
    bar = bar_ground(top + SWR_Y, SWR_H, "SWR");
    for (int z = 0, from = 0; z < 3; from = zone_end(z++)) {    /* unlit: a quarter of its colour */
        lv_obj_set_style_bg_color(fill(bar, from, 0, zone_end(z) - from, SWR_H, zones[z]),
                                  lv_color_mix(ui_c(zones[z]), ui_c(UI_METER_DARK), LV_OPA_30), 0);
        d.zone[z] = fill(bar, from, 0, 0, SWR_H, zones[z]);
    }
    for (unsigned i = 1; i + 1 < sizeof marks; i++)
        fill(bar, bar_px(marks[i]), 0, 1, SWR_H, UI_BG0);
    d.best = fill(bar, 0, 0, 2, SWR_H, UI_FG);
    lv_obj_add_flag(d.best, LV_OBJ_FLAG_HIDDEN);
    d.num = ui_text(root, &ui_font_freq_36, UI_FAINT, "--");
    lv_obj_align(d.num, LV_ALIGN_TOP_RIGHT, R_X - LV_HOR_RES, top + SWR_Y + SWR_H - ui_font_freq_36.line_height);
    d.over = ui_text(root, &ui_font_bold_18, UI_RED, ">");
    lv_obj_add_flag(d.over, LV_OBJ_FLAG_HIDDEN);

    /* the power, 0 to 10 W */
    bar = bar_ground(top + PO_Y, PO_H, "Po");
    d.po = fill(bar, 0, 0, 0, PO_H, UI_METER);
    for (int mw = 2500; mw < 10000; mw += 2500)
        fill(bar, meters_po_pos(mw) * BAR_W / METERS_FULL, 0, 1, PO_H, UI_BG0);
    d.watts = ui_text(root, &ui_font_bold_16, UI_FAINT, "--");
    lv_obj_align(d.watts, LV_ALIGN_TOP_RIGHT, R_X - LV_HOR_RES, top + PO_Y + PO_H / 2 - 10);

    /* what the key-down read, and TUNE */
    for (int i = 0; i < CELL_N; i++) {
        lv_obj_t *b = ui_box(root, L_X + i * (CELL_W + CELL_GAP), top + CELL_Y, CELL_W, CELL_H);

        ui_panel_style(b, 6, UI_PANEL, UI_PANEL_HI, UI_EDGE);
        lv_obj_align(ui_text(b, &ui_font_semi_12, UI_DIM, tr_id(names[i])), LV_ALIGN_TOP_MID, 0, 0);
        d.val[i] = ui_text(b, &ui_font_bold_16, UI_DIM, "--");
        lv_obj_align(d.val[i], LV_ALIGN_BOTTOM_MID, 0, 0);
    }
    d.tune = key(COL_X, top + CELL_Y, KEY_W, CELL_H, on_tune);
    d.tune_l = ui_text(d.tune, &ui_font_bold_16, UI_FG, "");
    d.lock_l = ui_text(d.tune, &ui_font_semi_12, UI_AMBER, "");
    lv_obj_align(d.lock_l, LV_ALIGN_BOTTOM_MID, 0, 0);

    /* SETUP: how this tuner is started, and the two settings */
    fill(root, L_X, top + RULE_Y, R_X - L_X, 1, UI_EDGE);
    l = ui_text(root, &ui_font_semi_12, UI_CYAN, tr(STR_HOTSPOT_SETUP));
    lv_obj_set_pos(l, L_X, top + SET_Y);
    lv_obj_update_layout(root);
    d.hint = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(d.hint, L_X + lv_obj_get_width(l) + 8, top + SET_Y);
    lv_obj_set_width(d.hint, R_X - L_X - lv_obj_get_width(l) - 8);
    lv_label_set_long_mode(d.hint, LV_LABEL_LONG_WRAP);
    keys_y = lv_obj_get_height(root) - KEY_H - 4;
    setup_key(L_X, keys_y, on_type, tr(STR_NAV_DIGI_TUNER), &d.type_l);
    setup_key(L_X + SET_W + 4, keys_y, on_power, tr(STR_TUNER_POWER), &d.pow_l);
    ui_return_icon(key(COL_X, keys_y, KEY_W, KEY_H, on_return));
    show();
}

/* a poll of the sequence and of the test's readings. @ours: TUNE's carrier
 * may still be about (tuner_run_busy()) */
static void feed(const struct tuner_in *in, int ours)
{
    tuner_poll(&tu, in);
    if (tuner_seen_poll(&seen, &tu, in, ours))
        tuner_init(&tu);                /* a key-down that is not TUNE's: the last tune's words are old */
}

/* what the radio reads now, into the sequence */
static void poll(int closed)
{
    uint32_t now = xTaskGetTickCount();
    int band = radio_tx.band, forl = radio_tx.now[0];
    struct tuner_in in;

    memset(&in, 0, sizeof in);
    in.dt_ms = (int)((now - d.last) * portTICK_PERIOD_MS);
    d.last = now;
    in.on = radio_tx.on;
    in.mw = in.on ? radio_tx_po_mw(band, forl) : -1;
    in.swr = in.on && forl >= TX_GUARD_FORL_MIN
             ? radio_tx_swr_x10(radio_tx_gamma(band, forl, radio_tx.now[1])) : -1;
    in.tx_on = tx_guard_enabled();
    in.ptt = radio_ptt_held();
    in.closed = closed;
    in.hz = radio.hz;
    in.mode = tuner_run_mode(radio.mode);
    in.touches = tx_guard_touches();
    feed(&in, tuner_run_busy());
    tuner_run_want(tuner_want(&tu));
}

void tuner_ui_update(void)
{
    if (!d.root)
        return;
    if (!held)
        poll(0);
    show();
}

void tuner_ui_closed(void)
{
    d.root = 0;
    held = 0;
    poll(1);
}

#ifdef SIM
void tuner_ui_sim(int state, int why)
{
    struct tuner_ask a = { .type = TUNER_ATU10, .open = 1, .tx_on = 1, .hand = 1, .band_ok = 1, .pct = 20,
                           .hz = 1, .mode = RADIO_CW };
    struct tuner_in in = { .dt_ms = 20, .on = 1, .mw = 2000, .swr = 45, .tx_on = 1, .hz = 1, .mode = RADIO_CW };

    held = 1;
    tuner_init(&tu);
    tuner_seen_init(&seen);
    if (state == TUNER_IDLE)
        return;
    if (state == TUNER_REFUSED) {
        tu.state = state;
        tu.why = why;
        return;
    }
    tuner_ask(&tu, &a);
    if (state == TUNER_ASKED)
        return;
    for (int k = 0; k < 100; k++)
        feed(&in, 0);
    if (state == TUNER_CARRIER && !why)
        return;
    if (why == TUNER_W_NO_START || why == TUNER_W_GOOD) {
        in.swr = why == TUNER_W_GOOD ? 11 : in.swr;
        if (why == TUNER_W_GOOD)
            tu.before = tu.ref = 11;
    } else
        for (int k = 0; k < 100; k++) {         /* the search */
            in.swr = 20 + k * 37 % 80;
            feed(&in, 0);
        }
    if (state == TUNER_CARRIER)
        return;
    if (state == TUNER_STOPPED || state == TUNER_CUT) {
        tu.state = state;
        tu.why = why;
    }
    if (state == TUNER_NO_POWER)
        in.mw = 400;
    if (state == TUNER_SETTLED || state == TUNER_DONE)
        in.swr = why == TUNER_W_POOR ? 42 : why == TUNER_W_GOOD ? 11 : 13;
    for (int k = 0; k < 2000 && tu.state == TUNER_CARRIER; k++) {
        if (why == TUNER_W_LONG)
            in.swr = 20 + k * 37 % 80;
        feed(&in, 0);
    }
    if (state == TUNER_DONE || (!tuner_running(&tu) && why != TUNER_W_STUCK)) {    /* off, but for the one that stuck */
        in.on = 0;
        feed(&in, 0);
    }
}

void tuner_ui_sim_key(int swr, int mw)
{
    struct tuner_in in = { .dt_ms = 100, .on = mw >= 0, .mw = mw, .swr = swr, .tx_on = 1, .hz = 1, .mode = RADIO_CW };

    if (!held || tu.state != TUNER_IDLE) {
        tuner_init(&tu);
        tuner_seen_init(&seen);
    }
    held = 1;
    feed(&in, 0);
    feed(&in, 0);                       /* twice: a reading that is held */
}
#endif
