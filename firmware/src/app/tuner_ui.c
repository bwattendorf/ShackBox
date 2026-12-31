/* MENU > DIGITAL > TUNER: see tuner_ui.h */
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

#define KEY_W   UI_POPUP_RETURN_W
#define KEY_H   UI_POPUP_RETURN_H
#define COL_X   (LV_HOR_RES - 10 - KEY_W)
#define TEXT_W  (COL_X - 20)
#define BOX_W   88
#define BOX_H   56
#define BOX_N   4

static struct {
    lv_obj_t *root, *head, *state, *what, *val[BOX_N], *hint, *tune, *tune_l, *type_l, *pow_l;
    void (*exit)(void);
    uint32_t last;                      /* the poll before, ticks */
} d;

static struct tuner tu;                 /* kept while the radio is on: the last result */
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
                         : type == TUNER_BY_HAND ? STR_TUNER_TYPE_HAND : STR_TUNER_TYPE_OFF);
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

static void show(void)
{
    char t[320], v[24];
    int type = saved_type(), left = tuner_left_s(&tu);
    uint32_t hz = radio.hz;

    format(t, sizeof t, "%lu.%03lu.%02lu MHz", (unsigned long)(hz / 1000000), (unsigned long)(hz / 1000 % 1000),
           (unsigned long)(hz / 10 % 100));
    set(d.head, t);
    set(d.state, tr_id(state_words[tu.state]));
    lv_obj_set_style_text_color(d.state, ui_c(state_colour()), 0);
    if (tu.state == TUNER_IDLE && type == TUNER_OFF)
        format(t, sizeof t, "%s", tr(STR_TUNER_W_OFF));
    else if (tu.state == TUNER_IDLE && (type == TUNER_T1 || type == TUNER_BY_HAND))
        format(t, sizeof t, "%s", tr_id(type == TUNER_T1 ? STR_TUNER_READY_T1 : STR_TUNER_READY_HAND));
    else if (tuner_want(&tu) && tu.type == TUNER_BY_HAND)
        format(t, sizeof t, "%s", tr(STR_TUNER_TURN));
    else if (tuner_running(&tu))
        format(t, sizeof t, "%s", tr_id(tu.state == TUNER_SETTLED ? STR_TUNER_LETTING_GO
                                        : tu.moved ? STR_TUNER_WORKING : STR_TUNER_WAITING));
    else
        format(t, sizeof t, "%s%s%s", tr_id(why_words[tu.why]), tuner_half_done(&tu) ? "\n" : "",
               tuner_half_done(&tu) ? tr(STR_TUNER_AGAIN) : "");
    set(d.what, t);
    set(d.val[0], tu.before ? meters_swr_text(v, sizeof v, tu.before) : "--");
    set(d.val[1], tu.after ? meters_swr_text(v, sizeof v, tu.after) : "--");
    if (tu.on_ms && tu.mw >= 0)
        set(d.val[2], meters_milli_text(v, sizeof v, tu.mw, 1, "W"));
    else
        set(d.val[2], "--");
    format(v, sizeof v, tuner_want(&tu) ? "%d s" : "--", left);
    set(d.val[3], v);
    set(d.tune_l, tr_id(tuner_running(&tu) ? STR_TUNER_STOP : STR_TUNER_TUNE));
    format(t, sizeof t, "%s\n%s", tr(STR_TUNER_TYPE), type_text(type));
    set(d.type_l, t);
    set(d.hint, type == TUNER_BY_HAND || type == TUNER_T1 ? "" : tr(STR_TUNER_HINT));       /* not how these start */
    format(t, sizeof t, "%s\n%d W", tr(STR_TUNER_POWER), saved_watts());
    set(d.pow_l, t);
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
    if (tuner_ask(&tu, &a))
        tuner_run_start(a.pct);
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

static lv_obj_t *key(int y, lv_event_cb_t cb, int off, lv_obj_t **label)
{
    lv_obj_t *k = ui_box(d.root, COL_X, y, KEY_W, KEY_H);

    ui_tile_style(k, off ? UI_TILE_OFF : UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (label) {
        *label = ui_text(k, &ui_font_semi_12, UI_FG, "");
        lv_obj_set_style_text_align(*label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(*label);
    }
    return k;
}

void tuner_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[BOX_N] = { STR_TUNER_BEFORE, STR_TUNER_AFTER, STR_TUNER_POWER, STR_TUNER_LEFT };

    memset(&d, 0, sizeof d);
    d.root = root;
    d.exit = exit;
    d.last = xTaskGetTickCount();
    if (!tuner_running(&tu) && !held)
        tuner_init(&tu);
    d.head = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(d.head, 10, top + 6);
    d.state = ui_text(root, &ui_font_bold_18, UI_FG, "");
    lv_obj_set_pos(d.state, 10, top + 26);
    d.what = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(d.what, 10, top + 52);
    lv_obj_set_width(d.what, TEXT_W);
    lv_label_set_long_mode(d.what, LV_LABEL_LONG_WRAP);
    for (int i = 0; i < BOX_N; i++) {
        lv_obj_t *b = ui_box(root, 10 + i * (BOX_W + 4), top + 110, BOX_W, BOX_H), *l;

        ui_panel_style(b, 6, UI_PANEL, UI_PANEL_HI, UI_EDGE);
        l = ui_text(b, &ui_font_semi_12, UI_DIM, tr_id(names[i]));
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 5);
        d.val[i] = ui_text(b, &ui_font_bold_18, UI_FG, "--");
        lv_obj_align(d.val[i], LV_ALIGN_BOTTOM_MID, 0, -7);
    }
    d.hint = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_TUNER_HINT));
    lv_obj_set_pos(d.hint, 10, top + 174);
    lv_obj_set_width(d.hint, TEXT_W);
    lv_label_set_long_mode(d.hint, LV_LABEL_LONG_WRAP);
    d.tune = key(top + 6, on_tune, !TUNER_BENCH_OPEN, &d.tune_l);
    lv_obj_set_style_text_font(d.tune_l, &ui_font_bold_16, 0);
    if (!TUNER_BENCH_OPEN)
        lv_obj_set_style_text_color(d.tune_l, ui_c(UI_DIM), 0);
    key(top + 48, on_type, 0, &d.type_l);
    key(top + 90, on_power, 0, &d.pow_l);
    lv_obj_update_layout(root);
    ui_return_icon(key(lv_obj_get_height(root) - KEY_H - 4, on_return, 0, 0));
    show();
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
    tuner_poll(&tu, &in);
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
        tuner_poll(&tu, &in);
    if (state == TUNER_CARRIER && !why)
        return;
    if (why == TUNER_W_NO_START || why == TUNER_W_GOOD) {
        in.swr = why == TUNER_W_GOOD ? 11 : in.swr;
        if (why == TUNER_W_GOOD)
            tu.before = tu.ref = 11;
    } else
        for (int k = 0; k < 100; k++) {         /* the search */
            in.swr = 20 + k * 37 % 80;
            tuner_poll(&tu, &in);
        }
    if (state == TUNER_CARRIER)
        return;
    if (state == TUNER_STOPPED || state == TUNER_CUT) {
        tu.state = state;
        tu.why = why;
        return;
    }
    if (state == TUNER_NO_POWER)
        in.mw = 400;
    if (state == TUNER_SETTLED || state == TUNER_DONE)
        in.swr = why == TUNER_W_POOR ? 42 : why == TUNER_W_GOOD ? 11 : 13;
    for (int k = 0; k < 2000 && tu.state == TUNER_CARRIER; k++) {
        if (why == TUNER_W_LONG)
            in.swr = 20 + k * 37 % 80;
        tuner_poll(&tu, &in);
    }
    if (state == TUNER_DONE) {
        in.on = 0;
        tuner_poll(&tu, &in);
    }
}
#endif
