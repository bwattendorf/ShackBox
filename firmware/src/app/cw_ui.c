/* The CW receive page: see cw_ui.h */
#include <string.h>
#include "cw_ui.h"
#include "cw_coach_ui.h"
#include "dig_cfg.h"
#include "dig_rx.h"
#include "dig_tune.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "theme.h"
#include "lang.h"
#include "stn_touch.h"

#define SPAN_HZ  1500                   /* across the waterfall */
#define STEP_HZ  10                     /* a MULTI step */
#define SNAP     4                      /* a touch: the signal this many bins either side */
#define SNAP_MIN10 60                   /* .. 6 dB over the floor */
#define BAR_X    300                    /* S/N: a bar beside the info line, 30 dB full */
#define BAR_W    100
#define BAR_DB10 300
#define COACH_TEXT_H 38                 /* COACH open: the text above its panel, two lines */

/* as last left, kept in the settings file (app/dig_cfg.h, bytes 646..648):
 * saved on each touch, dial and key, and when the page closes (not at
 * each of AUTO's moves, to spare the card). Until it has its own, the
 * radio's CW pitch (SET, MULTI), else 600 Hz, the IC-705's default */
static int pitch = 600, autop = 1;
static int loaded;                      /* pitch and autop read from the settings */

static void load(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    pitch = d.cw.pitch;
    autop = d.cw.autop;
    loaded = 1;
}

static void save(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.cw.pitch = pitch;
    d.cw.autop = autop;
    dig_cfg_store(&d);
}

static struct {
    struct dig_page p;
    lv_obj_t *line, *auto_val, *bar, *bar_fill;
    struct dig_auto au;
    int snr10, line_shown, auto_shown, fill_shown;
    int text_h;                         /* the text box's own height */
    lv_obj_t *coach_k;
} c;

static void set_pitch(int hz)
{
    pitch = dig_cw_pitch(hz);
    dig_rx_cw(pitch);
}

static void on_auto(lv_event_t *e)
{
    (void)e;
    autop = !autop;
    c.au.count = 0;
    save();
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    dig_rx_clear();
    cw_coach_ui_new();
}

/* COACH: its panel under the text, which gives it the room */
static void on_coach(lv_event_t *e)
{
    lv_obj_t *box = lv_obj_get_parent(c.p.text);

    (void)e;
    if (cw_coach_ui_is_open()) {
        cw_coach_ui_close();
        lv_obj_set_height(box, c.text_h);
    } else {
        lv_obj_update_layout(box);
        c.text_h = lv_obj_get_height(box);
        lv_obj_set_height(box, COACH_TEXT_H);
        cw_coach_ui_open(c.p.root, lv_obj_get_x(box), lv_obj_get_y(box) + COACH_TEXT_H + 2, lv_obj_get_width(box));
    }
    ui_tile_style(c.coach_k, cw_coach_ui_is_open() ? UI_TILE_CYAN : UI_TILE_NORMAL);
}

/* a touch on the waterfall: the pitch on the signal there, locked */
static void on_wf(lv_event_t *e)
{
    int bin = DIG_HZ_BIN(dig_page_touch_hz(&c.p));

    (void)e;
    bin = dig_snap(c.p.db, c.p.bins, bin, SNAP, c.p.floor10, SNAP_MIN10);
    autop = 0;
    set_pitch(DIG_BIN_HZ(bin));
    save();
}

void cw_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const char *const scale[4] = { "0", "500", "1000", "1500 Hz" };

    load();                             /* as last saved */
    memset(&c, 0, sizeof c);
    dig_page_build(&c.p, root, top, exit, SPAN_HZ, scale, DIG_CW_MIN);
    stn_touch_text(c.p.text);           /* a call in the text tapped: its station */
    lv_obj_add_event_cb(c.p.wf, on_wf, LV_EVENT_CLICKED, 0);
    c.line = dig_page_line(&c.p, UI_RED);
    c.bar = ui_box(root, BAR_X, top + 59, BAR_W, 9);
    lv_obj_set_style_bg_opa(c.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c.bar, ui_c(UI_EDGE_DIM), 0);
    lv_obj_set_style_radius(c.bar, 2, 0);
    c.bar_fill = ui_box(c.bar, 0, 0, 0, 9);
    lv_obj_set_style_bg_opa(c.bar_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c.bar_fill, ui_c(UI_GREEN), 0);
    lv_obj_set_style_radius(c.bar_fill, 2, 0);
    dig_page_key(&c.p, top + 2, 36, on_auto, tr(STR_CW_PITCH), &c.auto_val);
    dig_page_key(&c.p, top + 42, 36, on_clear, tr(STR_CW_CLEAR), 0);
    c.coach_k = dig_page_key(&c.p, top + 82, 36, on_coach, tr(STR_CCH_COACH), 0);
    dig_page_return(&c.p, top + 172);
    c.line_shown = c.auto_shown = c.fill_shown = -1;
    set_pitch(pitch);
}

/* a new row: AUTO's pitch, and the S/N at the pitch (held, falling 1 dB a row) */
static void row(void)
{
    int pb = DIG_HZ_BIN(pitch), best = -32768, to;

    if (autop && (to = dig_auto_row(&c.au, c.p.db, c.p.bins, c.p.floor10, pb)) >= 0) {
        set_pitch(DIG_BIN_HZ(to));
        pb = DIG_HZ_BIN(pitch);
    }
    for (int k = pb - 1; k <= pb + 1; k++)
        if (k >= 0 && k < c.p.bins && c.p.db[k] > best)
            best = c.p.db[k];
    best -= c.p.floor10;
    c.snr10 = best > c.snr10 - 10 ? best : c.snr10 - 10;
    if (c.snr10 < 0)
        c.snr10 = 0;
}

void cw_ui_update(void)
{
    struct dig_rx_status s;
    const char *problem;
    char t[96], wpm[12];
    int x;

    if (!c.p.root)
        return;
    if (dig_page_update(&c.p))
        row();
    dig_rx_status(&s);
    if (pitch != c.line_shown) {
        c.line_shown = pitch;
        dig_page_line_at(&c.p, c.line, pitch);
    }
    if (autop != c.auto_shown) {
        c.auto_shown = autop;
        lv_label_set_text(c.auto_val, autop ? tr(STR_CW_AUTO) : tr(STR_CW_LOCK));
        lv_obj_set_style_text_color(c.auto_val, ui_c(autop ? UI_CYAN : UI_AMBER), 0);
    }
    x = c.snr10 * BAR_W / BAR_DB10;
    x = x > BAR_W ? BAR_W : x;
    if (x != c.fill_shown) {
        c.fill_shown = x;
        lv_obj_set_width(c.bar_fill, x);
    }
    if (s.wpm > 0)
        lv_snprintf(wpm, sizeof wpm, "%d", s.wpm);
    else
        lv_snprintf(wpm, sizeof wpm, "--");
    lv_snprintf(t, sizeof t, tr(STR_CW_WPM_PITCH_HZ_S), wpm, pitch, c.snr10 / 10);
    dig_page_set(c.p.info, c.p.info_shown, t);
    cw_coach_ui_update(lv_label_get_text(c.p.text), c.p.text_seq, s.wpm, c.snr10 / 10);
    problem = dig_page_radio_problem(0);
    if (problem)
        lv_snprintf(t, sizeof t, "%s", problem);
    else if (s.no_mem)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (s.mode != DIG_CW)
        lv_snprintf(t, sizeof t, tr(STR_CW_STARTING_THE_DECODER));
    else if (cw_coach_ui_word()[0])     /* COACH: what the newest word means */
        lv_snprintf(t, sizeof t, "%s", cw_coach_ui_word());
    else if (autop)
        lv_snprintf(t, sizeof t, tr(STR_CW_AUTO_THE_PITCH_FOLLOWS));
    else
        lv_snprintf(t, sizeof t, tr(STR_CW_PITCH_LOCKED_TOUCH_A));
    dig_page_set(c.p.status, c.p.status_shown, t);
}

void cw_ui_dial(int steps)
{
    if (!c.p.root)
        return;
    autop = 0;
    set_pitch(pitch + steps * STEP_HZ);
    save();
}

void cw_ui_closed(void)
{
    if (c.p.root)
        save();                         /* where AUTO left the pitch */
    cw_coach_ui_gone();
    dig_page_closed(&c.p);       /* the waterfall's pixels given back */
    dig_rx_off();
}

void cw_ui_tune(int hz)
{
    pitch = dig_cw_pitch(hz);
    autop = 0;
    if (c.p.root)
        set_pitch(pitch);
    save();                             /* read again when the page opens */
}

int cw_ui_pitch(void)
{
    if (!loaded && !c.p.root)
        load();                         /* the page not opened since the start: as saved */
    return pitch;
}
