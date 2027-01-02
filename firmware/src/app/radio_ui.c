/* The radio's main screen and what the controls do.
 *
 * The radio receives 30 kHz .. 30 MHz, 74.8 .. 200 and 400 .. 470 MHz in
 * LSB, USB, CW, RTTY, AM, FM and WFM (drivers/radio.c). The other VFO and
 * RIT are not there yet: those parts show "-". What works:
 *
 *   MAIN dial      a step a detent (4 counts): with TS on the mode's TS
 *                  (SSB, CW, RTTY, AM 1 kHz, FM 20 kHz, WFM 100 kHz at
 *                  first), with TS off 10 Hz (100 Hz turned fast, SET >
 *                  Function > MAIN Dial Auto TS). Past the
 *                  end of what the radio covers it goes on at the next part
 *                  it covers (30 MHz -> 74.8 MHz), and the front end follows.
 *   kHz digits     a touch: TS on/off; held: the TS popup, the mode's step
 *   RIT key        RIT on/off; while on, the MULTI knob moves it 10 Hz a
 *                  click (+-9.99 kHz) and holding MULTI 1 s clears it
 *   AF dial        AF gain, 4 a step; the AF GAIN box beside the knob
 *   AF push        RF GAIN / SQL on the knob, SQL first (a tap picks the other)
 *   MULTI          push: the MULTI column, as stock, the mode's settings;
 *                  touch one, turn to adjust; push again to close
 *   EXIT           closes a popup; with none open, takes the scope away
 *   M.SCOPE        the scope on / off (stock: its mini scope)
 *   MENU, QUICK    the MENU and QUICK MENU pages (menu_ui.h)
 *   mic UP / DN    a step, as a detent of the MAIN dial
 *   the others     a note that they are not there yet
 *   MHz digits     the band popup, as the stock band stacking register: each
 *                  key goes back to where that band was left
 *   MODE soft key, the band/mode chip: the mode popup
 *   FILTER soft key, the filter chip: the filter popup, the filters of the
 *                  mode (each mode keeps its filter); none in WFM. Both
 *                  stay open to try another, until return/EXIT
 *   AGC soft key   FAST -> MID -> SLOW (each mode keeps its own; FM: FAST)
 *   FUNCTION key   the FUNC popup (again: closes it): P.AMP1 -> P.AMP2 -> OFF -> ATT (per
 *                  band, HF only), NB, NR, NOTCH OFF/AUTO; in the digital
 *                  voice modes P.AMP, CALL OFF/LINE/CARD (who is calling,
 *                  call_ui.h) and the RX HISTORY
 *   SPAN soft key  the scope's next span; held: the SPAN popup (any width,
 *                  MULTI turns it; FIX edges by keypad), the key again closes it
 *   CENT/FIX soft key, the scope header's CENTER chip: the window on
 *                  the station, or fixed and moved a span at a time
 *   EXPD/SET soft key: the scope enlarged or not; held, the next view
 *   the scope header's view chip (SP+WF, SPEC, WF, 3D): the view popup,
 *                  the four views to pick from; kept as EXPD/SET's
 *
 * The scope shows the SHARC's sweeps (drivers/scope_rx.c) around the
 * station, a waterfall line per sweep; "ui demo" on the console draws
 * made-up lines instead, to check the drawing. Tuned in USB to one of the
 * FT8 page's TUNE frequencies, it shows the calls of the FT8/FT4 decodes
 * made on that dial in the last slots, each at its RF (ft8_spots).
 *
 * Where things are on the screen is the layout file's (src/ui/layout):
 * this file gives it the values it may show, by name ("bind": "freq"),
 * and the things a tap may do ("tap": "mode"). */
#define LOG_TAG "ui"
#include "batt_low.h"
#include "dr_ui.h"
#include "FreeRTOS.h"
#include "band_popup.h"
#include "call_log.h"
#include "call_alert_ui.h"
#include "pic_alert_ui.h"
#include "pic_ui.h"
#include "tx_box_ui.h"
#include "call_ui.h"
#include "task.h"
#include "dials.h"
#include "dsp.h"
#include "errors.h"
#include "freq.h"
#include "ft8_rx.h"
#include "ft8_view.h"
#include "autoid.h"
#include "autoid_rx.h"
#include "cw_ui.h"
#include "dig_cfg.h"
#include "dig_tune.h"
#include "hell_strip.h"
#include "shackbox_rxmode.h"
#include "wspr_rx.h"
#include "func_popup.h"
#include "gps.h"
#include "ts_popup.h"
#include "view_popup.h"
#include "keys.h"
#include "lib.h"
#include "log.h"
#include "layout.h"
#include "level_box.h"
#include "meter.h"
#include "multi_place.h"
#include "emg_ui.h"
#include "menu_ui.h"
#include "qso_entry.h"
#include "mode_popup.h"
#include "span_popup.h"
#include "multi_popup.h"
#include "filpreset.h"
#include "passband.h"
#include "popup.h"
#include "radio.h"
#include "cw_key.h"
#include "radio_ui.h"
#include "cp_tune.h"
#include "mem_extra.h"
#include "memory.h"
#include "vm_core.h"
#include "vfo_ab.h"
#include "xvert_run.h"
#include "duplex.h"
#include "ssb_rx.h"
#include "remote.h"
#include "settings.h"
#include "txfreq.h"
#include "tz_clock.h"
#include "utc_clock.h"
#include "scope.h"
#include "scope_scale.h"
#include "scope_view.h"
#include "scope_look.h"
#include "scope_panel.h"
#include "scan_ui.h"
#include "scan_look.h"
#include "scan.h"
#include "scope_rx.h"
#include "smeter.h"
#include "status_bar.h"
#include "theme.h"
#include "tx_guard.h"
#include "voice_set.h"
#include "vox.h"
#include "web_ptt.h"
#include "bt.h"
#include "charger.h"
#include "usb.h"
#include "warn.h"
#include "wifi.h"
#include "replay.h"
#include "../modes/rds.h"     /* (no -Imodes here: not the VFP's) */
#include "sd_paths.h"
#include "lang.h"

#define FM_LO   76000000
#define FM_HI   108000000
/* The scope's spans, kHz across, as the stock SPAN key steps through them
 * (+-2.5k .. +-500k, then round again) [VM, WFM]; with our FPGA on (it
 * sees the whole 0 .. 32.256 MHz, drivers/radio.c) on to +-1M .. +-10M and
 * FULL, the whole of it */
#define SPAN_FULL 32256
static const int spans[] = { 5, 10, 20, 50, 100, 200, 500, 1000,
                             2000, 5000, 10000, 20000, SPAN_FULL };
#define N_SPANS ((int)(sizeof spans / sizeof spans[0]))

static lv_obj_t *screen, *scope;       /* the layout's screen; its scope, or 0 */
/* the one-line frequency (EXPD) and its dim leading zeros, a label of their
 * own just left of it, as the large digits' (freq.c) */
static lv_obj_t *freq_line, *freq_zeros, *freq_mark;   /* ... and its step mark */
static bool freq_line_red;              /* transmitting: it shows the transmit frequency */
static int demo;
static int span_shown = -1;             /* the span the scope shows, kHz across */
static void aid_spot_tapped(int tap);   /* a mode label touched (scope_spots) */
static int ft8_spots_n = -1;            /* labels given to the scope (FT8's, the modes'); -1 none yet, or the demo's */
static int ready_shown = -1;            /* what the scope's note last said: */
static uint32_t dsp_seq_shown;          /* the receiver ready, the DSP start-up's step */

/* ------------------------------------------------------------ the bands */

/* The band keys, in the stock screen's order (ui/band_popup.h). Each
 * remembers where it was left, as the stock band stacking register: the
 * last frequency and mode inside its range (GENE: anything outside the
 * others). The defaults are where a first press goes. */
static const struct band_key {
    const char *key, *name;             /* on the key; on the band/mode chip */
    uint32_t lo, hi;                    /* its range */
    uint32_t hz;                        /* the default */
    uint8_t mode;
} keys[UI_BAND_KEYS] = {
    { "1.8",      "160M",  1800000,   2000000,   1840000, RADIO_LSB },
    { "3.5",      "80M",   3500000,   4000000,   3700000, RADIO_LSB },
    { "7",        "40M",   7000000,   7300000,   7100000, RADIO_LSB },
    { "FM RADIO", "BC",    FM_LO,     FM_HI,   RADIO_UI_START_HZ, RADIO_WFM },
    { "10",       "30M",  10100000,  10150000,  10120000, RADIO_CW },
    { "14",       "20M",  14000000,  14350000,  14200000, RADIO_USB },
    { "18",       "17M",  18068000,  18168000,  18130000, RADIO_USB },
    { "AIR BAND", "AIR", 108000000, 137000000, 118100000, RADIO_AM },
    { "21",       "15M",  21000000,  21450000,  21250000, RADIO_USB },
    { "24",       "12M",  24890000,  24990000,  24950000, RADIO_USB },
    { "28",       "10M",  28000000,  29700000,  28500000, RADIO_USB },
    { "GENE",     "GENE",        0,         0,   9500000, RADIO_AM },
    { "50",       "6M",   50000000,  54000000,  50100000, RADIO_USB },
    { "144",      "2M",  144000000, 148000000, 145000000, RADIO_FM },
    { "430",      "70CM", 430000000, 450000000, 433000000, RADIO_FM },
};
#define KEY_GENE 11

static const char *const mode_names[RADIO_MODES] = {
    "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM",
    "DV", "DMR", "YSF", "P25", "M17", "NXDN-N", "NXDN", "RTTY-R", "FreeDV",
};

int radio_ui_band_key(uint32_t hz)
{
    for (int i = 0; i < UI_BAND_KEYS; i++)
        if (i != KEY_GENE && hz >= keys[i].lo && hz <= keys[i].hi)
            return i;
    return KEY_GENE;
}

const char *radio_ui_band_label(uint32_t hz)
{
    return hz >= RADIO_UI_630M_LO && hz <= RADIO_UI_630M_HI ? "630M"
           : hz >= RADIO_UI_60M_LO && hz <= RADIO_UI_60M_HI ? "60M" : keys[radio_ui_band_key(hz)].name;
}

/* the stock firmware's mode for a frequency the user did not choose one
 * for: WFM in the FM broadcast band, AM in the air band, FM on V/UHF, else
 * LSB below 10 MHz and USB above. 60 m in USB (ours): the convention there */
static int default_mode(uint32_t hz)
{
    if (hz >= FM_LO && hz <= FM_HI)
        return RADIO_WFM;
    if (hz >= 108000000 && hz < 137000000)
        return RADIO_AM;
    if (hz >= 30000000)
        return RADIO_FM;
    return hz < 10000000 && !(hz >= RADIO_UI_60M_LO && hz <= RADIO_UI_60M_HI) ? RADIO_LSB : RADIO_USB;
}

/* ------------------------------------------------------------ the radio */

static uint32_t tuned(void)             /* what the radio is (about to be) on */
{
    return radio_want_hz ? radio_want_hz : radio.hz ? radio.hz : radio_ui_start_hz();
}

/* the frequency the main screen shows: while transmitting the one it sends
 * on (duplex, SPLIT, dTX), as stock; in red (#262) */
static uint32_t shown_hz(void)
{
    return radio_tx.on && radio_tx.hz ? radio_tx.hz : tuned();
}

static int tuned_mode(void)
{
    return radio_want_mode >= 0 ? radio_want_mode : radio.rx ? radio.mode : radio_ui_start_mode();
}

/* the two read as fields: no struct settings (876 bytes) on the caller's
 * stack, twice over in radio_ui_start_mode (the dsp task's deepest path) */
uint32_t radio_ui_start_hz(void)
{
    uint32_t hz;

    SETTINGS_FIELD(hz, &hz);
    return hz && radio_can_tune(hz) ? hz : RADIO_UI_START_HZ;
}

int radio_ui_start_mode(void)
{
    uint8_t mode;
    uint32_t hz = radio_ui_start_hz();

    SETTINGS_FIELD(mode, &mode);
    return mode && radio_mode_ok(mode - 1, hz) ? mode - 1 : default_mode(hz);
}

void radio_ui_remember(struct settings *s)
{
    int k = radio_ui_band_key(radio.hz);

    s->hz = radio.hz;
    s->mode = (uint8_t)(radio.mode + 1);
    s->band_hz[k] = radio.hz;
    s->band_mode[k] = (uint8_t)(radio.mode + 1);
}

/* The AF gain the AF knob turns: the headset's own while the headset
 * alone has the audio, as stock's (radio_af_is_bt) */
static int volume(void)
{
    if (radio_af_is_bt())
        return radio_want_bt_volume >= 0 ? radio_want_bt_volume : radio.bt_volume;
    return radio_want_volume >= 0 ? radio_want_volume : radio.volume;
}

/* ------------------------------------------------------------ TS */

/* The stock TS steps (its TS screen) [VM]; 8.33 kHz is 25/3 kHz, the air
 * band's channels. Each mode keeps its own, in SETTINGS.BIN; at first 1 kHz,
 * but FM 20 kHz and WFM 100 kHz as stock's, and the digital voice modes
 * 12.5 kHz, their channels (kept only for the 8 stock modes). TS off: 10 Hz. */
static const struct { const char *name; uint32_t num, den; } ts_steps[] = {
    { "0.1k", 100, 1 },     { "0.5k", 500, 1 },     { "1k", 1000, 1 },      { "5k", 5000, 1 },
    { "6.25k", 6250, 1 },   { "8.33k", 25000, 3 },  { "9k", 9000, 1 },      { "10k", 10000, 1 },
    { "12.5k", 12500, 1 },  { "20k", 20000, 1 },    { "25k", 25000, 1 },    { "50k", 50000, 1 },
    { "100k", 100000, 1 },
};
#define N_TS ((int)(sizeof ts_steps / sizeof ts_steps[0]))
#define TS_1K   2
#define TS_12K5 8
#define TS_20K  9
#define TS_100K 12

static int ts_index(int mode)           /* the mode's TS */
{
    struct settings s;

    settings_get(&s);
    if (mode >= 0 && mode < 8 && s.ts[mode] && s.ts[mode] <= N_TS)
        return s.ts[mode] - 1;
    if (RADIO_MODE_DV(mode))
        return TS_12K5;
    return mode == RADIO_FM ? TS_20K : mode == RADIO_WFM ? TS_100K : TS_1K;
}

void radio_ui_ts(int mode, uint32_t *num, uint32_t *den)
{
    *num = ts_steps[ts_index(mode)].num;
    *den = ts_steps[ts_index(mode)].den;
}

int radio_ui_band_edges(uint32_t hz, uint32_t *lo, uint32_t *hi)
{
    int k = radio_ui_band_key(hz);

    if (k == KEY_GENE)
        return 0;
    *lo = keys[k].lo;
    *hi = keys[k].hi;
    return 1;
}

static int ts_on(void)
{
    struct settings s;

    settings_get(&s);
    return !s.ts_off;
}

/* the MAIN dial's step in @mode, Hz (8.33 kHz: 8333) */
static uint32_t step_of(int mode)
{
    int i = ts_index(mode);

    return ts_on() ? ts_steps[i].num / ts_steps[i].den : 10;
}

/* @hz moved @cycles steps of @mode's: onto the step's grid first, so 8.33
 * kHz lands on the air band's channels (118.008.33) */
static int64_t step_from(uint32_t hz, int cycles, int mode, int fast)
{
    uint32_t num = 10, den = 1;
    int64_t k;

    if (ts_on()) {
        num = ts_steps[ts_index(mode)].num;
        den = ts_steps[ts_index(mode)].den;
    } else if (fast) {
        num = 100;
    }
    k = ((int64_t)hz * den + num / 2) / num + cycles;   /* the nearest, then on */
    return (k * num + den / 2) / den;
}

static void ts_toggle(void)
{
    struct settings s;

    settings_get(&s);
    s.ts_off = !s.ts_off;
    settings_set(&s);
}

static void ts_chosen(int i)
{
    struct settings s;
    int mode = tuned_mode();

    settings_get(&s);
    if (mode >= 0 && mode < 8)
        s.ts[mode] = (uint8_t)(i + 1);
    s.ts_off = 0;                       /* choosing a step means using it */
    settings_set(&s);
}

static const char *where_text(void);

static void open_ts_popup(void)
{
    static const char *names[N_TS];
    static char title[16];
    int mode = tuned_mode();

    for (int i = 0; i < N_TS; i++)
        names[i] = ts_steps[i].name;
    format(title, sizeof title, tr(STR_RADIO_TS), mode_names[mode]);
    ui_ts_popup_open(title, names, N_TS, ts_index(mode), where_text(), ts_chosen);
}

/* ------------------------------------------------------------ RIT */

static int rit_on_now(void)
{
    return radio_want_rit_on >= 0 ? radio_want_rit_on : radio.rit_on;
}

static int rit_now(void)
{
    return radio_want_rit != RADIO_RIT_NONE ? radio_want_rit : radio.rit;
}

/* the shared RIT/dTX offset is the knob's: RIT or dTX on (as stock) */
static int offset_on(void)
{
    return rit_on_now() || txfreq_dtx();
}

/* dTX and SPLIT into the settings (bytes 940..947, txfreq.h) */
static void txfreq_keep(void)
{
    struct settings s;

    settings_get(&s);
    txfreq_store(&s);
    settings_set(&s);
}

/* RIT/dTX pressed: let go within 1 s, RIT on/off; held 1 s, dTX (stock's) */
static TickType_t rit_down;
static int rit_held;
/* MULTI pressed on the main screen: when, and whether it is still to act on */
static TickType_t multi_down;
static int multi_held;
/* SPEECH: instant replay (replay.h). Let go: play, or stop; held 1 s: save */
static TickType_t speech_down;
static int speech_held;
static unsigned replay_seq;             /* the replay's note last shown */

/* where the receiver is: the station plus RIT */
static uint32_t rx_hz(void)
{
    return rit_on_now() ? (uint32_t)((int32_t)tuned() + rit_now()) : tuned();
}

static void rit_by(int clicks)
{
    int v = rit_now() + clicks * 10;

    radio_want_rit = v > RADIO_RIT_MAX ? RADIO_RIT_MAX : v < -RADIO_RIT_MAX ? -RADIO_RIT_MAX : v;
}

/* The next frequency the receiver covers from @hz going up (@up) or down;
 * 0 at the ends. 30 .. 74.8 MHz (4 m included) is covered now
 * (drivers/radio.c radio_can_tune), so @hz itself there; the gap below
 * is jumped only if radio_can_tune ever refuses it again. */
static uint32_t covered(uint32_t hz, int up)
{
    static const uint32_t gap[][2] = { { 30000000, 74800000 } };

    if (radio_can_tune(hz))
        return hz;
    for (unsigned i = 0; i < sizeof gap / sizeof gap[0]; i++)
        if (hz >= gap[i][0] && hz < gap[i][1])
            return up ? gap[i][1] : gap[i][0] - 1;
    return 0;                           /* below 30 kHz, above 470 MHz */
}

/* SET > Function > MAIN Dial Auto TS: 1 ON (as at first) */
static int dial_auto_ts(void)
{
    struct settings s;

    settings_get(&s);
    return !s.dial_fast_off;
}

/* @cycles detents of the MAIN dial. With TS off and MAIN Dial Auto TS on,
 * it goes ten times faster when the detents come less than 40 ms apart. The
 * frequency stays on the step's grid, the mode the same (drivers/radio.c
 * radio_mode_ok: every mode anywhere; the band keys are what change it);
 * should radio_mode_ok refuse it there, the band's own mode takes over. */
static void tune_by(int cycles)
{
    static TickType_t last;
    TickType_t now = xTaskGetTickCount();
    int mode = tuned_mode();
    uint32_t step = step_of(mode), hz = tuned();
    int64_t to;

    if (!cycles || !radio.rx)
        return;
    to = step_from(hz, cycles, mode, step == 10 && now - last < pdMS_TO_TICKS(40) && dial_auto_ts());
    last = now;
    if (to < 0)
        return;
    hz = covered((uint32_t)to, cycles > 0);
    if (!hz)
        return;
    if (!radio_mode_ok(mode, hz))
        mode = default_mode(hz);
    else if (mode == radio.mode)
        mode = -1;                      /* none asked: off a code plug channel the VFO's own (radio.c) */
    radio_request(hz, mode);
}

static int rf_gain(void)
{
    return radio_want_rf_gain >= 0 ? radio_want_rf_gain : radio.rf_gain;
}

static int percent(int v);

/* @v (0..255) moved by @by percent as the box shows it */
static int level_by(int v, int by)
{
    int p = percent(v) + by;

    p = p < 0 ? 0 : p > 100 ? 100 : p;
    return (p * 255 + 99) / 100;        /* percent() of it is @p */
}

static void volume_by(int by)
{
    int v = level_by(volume(), by);

    if (radio_af_is_bt())
        radio_want_bt_volume = v;
    else
        radio_want_volume = v;
}

/* ------------------------------------------------------------ AF/RF-SQL knob */

/* As the stock firmware: turning the knob moves the AF gain, and a box
 * beside it (ui/level_box.h) shows AF GAIN. Pushing it brings up RF GAIN
 * and SQL, SQL selected (the stock firmware selects RF GAIN; here SQL, as
 * asked); turning then moves the selected one, a tap on the other selects
 * that. When the box goes (KNOB_RF_MS without a turn, or another push),
 * the knob is back on AF. */
#define KNOB_AF_MS  2000
#define KNOB_RF_MS  3000
enum { KNOB_RF, KNOB_SQL };             /* the cells of the RF/SQL box, top down */

static int knob_rf_sql;                 /* the knob is on RF GAIN / SQL */
static int knob_item = KNOB_SQL;        /* which of the two it moves */

static int percent(int v)               /* 0..255 as the stock screen shows it */
{
    return v * 100 / 255;
}

static void knob_rf_sql_show(void);

static void knob_tapped(int item)
{
    knob_item = item;
    knob_rf_sql_show();
}

static void knob_rf_sql_show(void)
{
    struct ui_level_item items[2] = {
        [KNOB_RF]  = { tr(STR_RADIO_RF_GAIN), percent(rf_gain()) },
        [KNOB_SQL] = { tr(STR_RADIO_SQL),     percent(radio.sql) },
    };

    ui_level_box_show(items, 2, knob_item, KNOB_RF_MS, knob_tapped);
}

static void knob_af_show(void)
{
    struct ui_level_item item = { tr(STR_RADIO_AF_GAIN), percent(volume()) };

    ui_level_box_show(&item, 1, 0, KNOB_AF_MS, 0);
}

/* 1 % a click, KNOB_FAST_BY a click when the clicks come fast: the whole
 * way is then two short twists and one click is still the smallest step */
#define KNOB_FAST_MS 35
#define KNOB_FAST_BY 4

static void knob_turn(int counted)
{
    static int part;
    static uint32_t last;
    uint32_t now = xTaskGetTickCount();
    int steps;

    part += counted;
    steps = part / DIAL_AF_CLICK;
    part %= DIAL_AF_CLICK;
    if (!steps)
        return;
    if (steps > 1 || steps < -1 || now - last < pdMS_TO_TICKS(KNOB_FAST_MS))
        steps *= KNOB_FAST_BY;
    last = now;
    if (knob_rf_sql && !ui_level_box_is_open())
        knob_rf_sql = 0;                /* the box timed out: AF again */
    if (!knob_rf_sql) {
        volume_by(steps);
        knob_af_show();
    } else {
        if (knob_item == KNOB_RF)
            radio_want_rf_gain = level_by(rf_gain(), steps);
        else
            radio_sql(level_by(radio.sql, steps));
        knob_rf_sql_show();
    }
}

static void knob_push(void)
{
    if (knob_rf_sql && ui_level_box_is_open()) {
        ui_level_box_hide();            /* a second push: back to AF */
        knob_rf_sql = 0;
        return;
    }
    knob_rf_sql = 1;
    knob_item = KNOB_SQL;
    knob_rf_sql_show();
}

/* ------------------------------------------------------------ MULTI popup */

/* What stock puts in the MULTI column, mode by mode (the stock screens in
 * the emulator, 2026-12-10). Most are transmit settings: they are kept
 * and saved, but do nothing while transmit is locked. */
/* the places and whether each is live yet: multi_place.h */

static const uint8_t multi_places[RADIO_MODES][UI_MULTI_PLACES] = {
    [RADIO_LSB]  = { M_RF_POWER, M_MIC_GAIN, M_COMP, M_MONITOR },
    [RADIO_USB]  = { M_RF_POWER, M_MIC_GAIN, M_COMP, M_MONITOR },
    [RADIO_CW]   = { M_RF_POWER, M_KEY_SPEED, M_CW_PITCH, M_BKIN_DELAY },
    [RADIO_CWR]  = { M_RF_POWER, M_KEY_SPEED, M_CW_PITCH, M_BKIN_DELAY },
    [RADIO_RTTY] = { M_RF_POWER, M_TPF, M_NONE, M_MONITOR },
    [RADIO_RTTYR] = { M_RF_POWER, M_TPF, M_NONE, M_MONITOR },
    [RADIO_AM]   = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_FM]   = { M_RF_POWER, M_MIC_GAIN, M_TONE, M_MONITOR },     /* TONE: ours (tone_sql.h) */
    [RADIO_WFM]  = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_DV]     = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_DMR]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_YSF]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_P25]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_M17]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_NXDN48] = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_NXDN96] = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
    [RADIO_FDV]    = { M_RF_POWER, M_MIC_GAIN, M_NONE, M_MONITOR },
};

static struct ui_multi_item multi[UI_MULTI_PLACES];

/* @r not 0 (cp_tune.h): a code plug channel is being set or left, so what
 * a key would change now is not kept: said */
static int not_now(int r)
{
    if (r)
        menu_ui_note(r == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
    return r;
}

static int multi_mode;                  /* the mode the open popup's places are for */
/* the FT8 page's: what matters there (radio_ui_power_popup) */
static const uint8_t multi_ft8[UI_MULTI_PLACES] = { M_RF_POWER, M_MONITOR, M_NONE, M_NONE };
static const uint8_t *multi_row = multi_ft8;    /* the open popup's places */

/* the settings, with stock's defaults when none are saved */
static void multi_settings(struct settings *s)
{
    settings_get(s);
    if (!s->multi_saved) {
        s->rf_power = 100, s->mic_gain = 50, s->comp = 5, s->monitor = 50;    /* COMP's level; on/off in FUNCTION, OFF */
        s->key_wpm = 20, s->tpf = 0, s->cw_pitch = 600;
    }
}

/* the band group RF POWER is shown for, as stock's "144M" */
static const char *power_band(uint32_t hz)
{
    return hz < 30000000 ? tr(STR_RADIO_HF) : hz < 74800000 ? "50M" : hz < 200000000 ? "144M" : "430M";
}

static void multi_values(void)
{
    struct settings s;

    multi_settings(&s);
    for (int k = 0; k < UI_MULTI_PLACES; k++) {
        struct ui_multi_item *it = &multi[k];

        it->left[0] = it->value[0] = 0;
        it->level = -1;
        it->amber = false;
        switch (multi_row[k]) {
        case M_NONE:
            it->name = 0;
            break;
        case M_RF_POWER:
            it->name = tr(STR_RADIO_RF_POWER);
            format(it->left, sizeof it->left, "%s", power_band(tuned()));
            {   /* as set, under SET > Function > Max TX Power; and the most
                   that transmits now when less (the battery, tx_guard.h) */
                int most = tx_guard_max_power(), pct = s.rf_power < most ? s.rf_power : most;

                it->level = tx_guard_power(pct);
                if (it->level < pct)
                    format(it->left, sizeof it->left, "%d%% max", it->level);
                format(it->value, sizeof it->value, "%d%%", pct);
            }
            it->amber = true;
            break;
        case M_MIC_GAIN:
            it->name = tr(STR_RADIO_MIC_GAIN);
            format(it->value, sizeof it->value, "%d%%", s.mic_gain);
            it->level = s.mic_gain;
            break;
        case M_COMP:
            it->name = tr(STR_RADIO_COMP);
            format(it->left, sizeof it->left, "%s", s.comp_on == 1 ? "" : tr(STR_RADIO_OFF));    /* FUNCTION's */
            format(it->value, sizeof it->value, "%d", s.comp);
            it->level = s.comp * 10;
            break;
        case M_MONITOR:                 /* the transmit monitor (dsp/mon.c): a touch ON/OFF (as SET > Voice Modes), MULTI its level */
            it->name = tr(STR_RADIO_MONITOR);
            format(it->left, sizeof it->left, "%s", voice_set_monitor(&s) ? tr(STR_RADIO_ON) : tr(STR_RADIO_OFF));
            format(it->value, sizeof it->value, "%d%%", s.monitor);
            it->level = s.monitor;
            break;
        case M_KEY_SPEED:
            it->name = tr(STR_RADIO_KEY_SPEED);
            format(it->value, sizeof it->value, tr(STR_RADIO_WPM), s.key_wpm);
            it->level = (s.key_wpm - 6) * 100 / (48 - 6);
            break;
        case M_CW_PITCH:
            it->name = tr(STR_RADIO_CW_PITCH);
            format(it->value, sizeof it->value, "%dHz", s.cw_pitch);
            it->level = (s.cw_pitch - 300) * 100 / (900 - 300);
            break;
        case M_BKIN_DELAY:              /* the CW keyer's (radio_key), dots */
            it->name = tr(STR_RADIO_BK_IN_DELAY);
            format(it->value, sizeof it->value, "%d.%d", radio_key.delay10 / 10, radio_key.delay10 % 10);
            it->level = (radio_key.delay10 - 20) * 100 / (130 - 20);
            break;
        case M_TPF:                     /* RTTY's twin peak filter (dsp/tpf.c, voice_radio.c) */
            it->name = tr(STR_RADIO_TPF);
            format(it->value, sizeof it->value, "%s", s.tpf == 1 ? tr(STR_RADIO_ON) : tr(STR_RADIO_OFF));
            break;
        case M_TONE:                    /* FM's CTCSS tone, or DTCS's code (tone_sql.h); the mode: FUNCTION */
            it->name = "TONE";
            format(it->left, sizeof it->left, "%s", tone_mode_name(radio_tone.mode));
            if (radio_tone.mode == TONE_DTCS) {
                tone_tag(&radio_tone, it->value, sizeof it->value);
                memmove(it->value, it->value + 5, strlen(it->value + 5) + 1);   /* "DTCS 023N": "023N" */
                it->level = tone_dcs_index(radio_tone.dcs) * 100 / (TONE_DCS_N - 1);
            } else {
                int t = tone_ctcss_dhz[radio_tone.ctcss];

                format(it->value, sizeof it->value, "%d.%dHz", t / 10, t % 10);
                it->level = radio_tone.ctcss * 100 / (TONE_CTCSS_N - 1);
            }
            break;
        }
    }
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* a touch on a place: MONITOR's ON/OFF and TPF's. OFF: any touch turns it
 * ON; ON: the touch that picks it leaves it (MULTI then turns the level),
 * another turns it OFF. The others: only picked */
static void multi_touched(int place, int again)
{
    struct settings s;
    int on;

    multi_settings(&s);
    if (place == M_MONITOR)
        on = voice_set_monitor(&s);
    else if (place == M_TPF)
        on = s.tpf == 1;
    else
        return;
    if (on && !again)
        return;
    if (place == M_MONITOR)
        s.vs_monitor = !on;
    else
        s.tpf = !on;
    s.multi_saved = 1;
    settings_set(&s);
    multi_values();
}

/* MULTI turned with place @k selected: stock's steps, 1 % (COMP 1, KEY
 * SPEED 1 WPM, CW PITCH 5 Hz), saved */
static void multi_adjust(int k, int steps)
{
    struct settings s;

    if (!multi_place_live(multi_row[k]))
        return;                         /* nothing reads it yet: it stays as it is */
    if (steps == UI_MULTI_PICKED || steps == UI_MULTI_AGAIN) {
        multi_touched(multi_row[k], steps == UI_MULTI_AGAIN);
        return;
    }
    multi_settings(&s);
    switch (multi_row[k]) {
    case M_RF_POWER:  s.rf_power = clamp(s.rf_power + steps, 0, tx_guard_max_power()); break;    /* as set: what holds it now (the battery) is not saved */
    case M_MIC_GAIN:  s.mic_gain = clamp(s.mic_gain + steps, 0, 100); break;
    case M_COMP:      s.comp = clamp(s.comp + steps, 0, 10); break;
    case M_KEY_SPEED: s.key_wpm = cw_key_wpm_clamp(s.key_wpm + steps); break;    /* SEND's range (cw_key.h) */
    case M_CW_PITCH:  s.cw_pitch = clamp(s.cw_pitch + steps * 5, 300, 900); break;
    case M_TPF:       s.tpf = steps > 0 ? 1 : 0; break;     /* ON to the right, OFF to the left */
    case M_MONITOR:   s.monitor = clamp(s.monitor + steps, 0, 100); break;
    case M_BKIN_DELAY:
        radio_key.delay10 = clamp(radio_key.delay10 + steps, 20, 130);
        radio_ui_keyer_save();
        multi_values();
        return;
    case M_TONE: {                      /* the tone, or in DTCS the code: N codes then R */
        struct tone_cfg c = radio_tone;

        if (c.mode == TONE_DTCS) {
            int k = clamp(tone_dcs_index(c.dcs) + (c.dcs_inv ? TONE_DCS_N : 0) + steps, 0, 2 * TONE_DCS_N - 1);

            c.dcs = tone_dcs_codes[k % TONE_DCS_N];
            c.dcs_inv = k >= TONE_DCS_N;
        } else {
            c.ctcss = clamp(c.ctcss + steps, 0, TONE_CTCSS_N - 1);
        }
        not_now(cp_tune_tone(&c, cp_tune_now()));       /* FM's tone squelch: saved, to the DSP; it keys nothing */
        multi_values();
        return;
    }
    default:          return;
    }
    s.multi_saved = 1;
    settings_set(&s);
    radio_mic_gain = s.mic_gain;        /* to the DSP (radio.c, mic_word) */
    radio_comp_level = s.comp;          /* and COMP's level (comp_word) */
    radio_tx_power = s.rf_power;        /* the drive (radio.c tx_drive_of, issue #14) */
    radio_key.wpm = s.key_wpm;          /* the keyer (radio.c radio_key_poll) */
    radio_key.pitch = s.cw_pitch;
    multi_values();
}

void radio_ui_keyer_save(void)
{
    struct settings s;

    settings_get(&s);
    s.keyer_saved = 1;
    s.key_type = (uint8_t)radio_key.type;
    s.key_reverse = (uint8_t)radio_key.reverse;
    s.key_iambic_a = (uint8_t)radio_key.iambic_a;
    s.key_ratio = (uint8_t)radio_key.ratio10;
    s.key_rise = (uint8_t)radio_key.rise_ms;
    s.key_side = (uint8_t)radio_key.side;
    s.key_bkin = (uint8_t)radio_key.bkin;
    s.key_delay = (uint8_t)radio_key.delay10;
    settings_set(&s);
}

static void open_multi_popup(void)
{
    multi_mode = tuned_mode();
    multi_row = multi_places[multi_mode];
    multi_values();
    ui_multi_popup_open(multi, multi_adjust);
}

void radio_ui_power_popup(void)
{
    multi_mode = RADIO_USB;
    multi_row = multi_ft8;
    multi_values();
    ui_multi_popup_open(multi, multi_adjust);
}

/* ------------------------------------------------- mode and filter popups */

static struct ui_mode_item modes[RADIO_MODES] = {
    { "LSB", "SSB", false }, { "USB", "SSB", false }, { "CW", 0, false }, { "CW-R", 0, false },
    { "RTTY", "FSK", false }, { "AM", 0, false }, { "FM", 0, false }, { "WFM", "BC", false },
    /* page 2: the digital voice modes (our DSP program's) */
    { "DV", "D-STAR", false }, { "DMR", 0, false }, { "YSF", "C4FM", false }, { "P25", 0, false },
    { "M17", 0, false }, { "NXDN-N", "4800", false }, { "NXDN", "9600", false },
    { "RTTY-R", "FSK", false },         /* RTTY on the upper sideband, receive only; shown after RTTY (mode_tiles) */
    { "FreeDV", "700D", false },        /* its sub: the FreeDV mode now (open_mode_popup) */
};
/* the MODE popup's tiles in the order shown, not the enum's (which keeps
 * RTTY-R late so saved mode bytes do not move, radio.h): RTTY-R right after
 * RTTY, then WFM and the digital voice modes. FreeDV only in a build with
 * its modem; else it is an app (FREEDV.BIN) and not a tile. */
static const uint8_t mode_tiles[] = {
    RADIO_LSB, RADIO_USB, RADIO_CW, RADIO_CWR, RADIO_RTTY, RADIO_RTTYR, RADIO_AM, RADIO_FM,
    RADIO_WFM, RADIO_DV, RADIO_DMR, RADIO_YSF, RADIO_P25, RADIO_M17, RADIO_NXDN48, RADIO_NXDN96,
#ifdef SBX_FREEDV
    RADIO_FDV,
#endif
};
#define MODE_SCREEN ((int)(sizeof mode_tiles / sizeof mode_tiles[0]))
static struct ui_mode_item mode_shown[MODE_SCREEN];   /* modes[] in mode_tiles order, built at each open */
/* the filters: known by their widths alone (the DSP's, any width it is
 * given), not numbered */
static struct ui_filter_item filters[RADIO_FILTERS];

/* each mode's filter widths, Hz, widest first, as radio.c's modes[]: stock's
 * three from the passbands the stock screen showed (DSP.md "Filter
 * passband") [VM], in SSB after two wider for eSSB; WFM has none */
static const uint16_t filter_bw[RADIO_MODES][RADIO_FILTERS] = {
    [RADIO_LSB] = { 5000, 4000, 3000, 2400, 1800 },
    [RADIO_USB] = { 5000, 4000, 3000, 2400, 1800 },
    [RADIO_CW] = { 1200, 500, 250 },    [RADIO_CWR] = { 1200, 500, 250 },
    [RADIO_RTTY] = { 2400, 500, 250 },  [RADIO_RTTYR] = { 2400, 500, 250 },
    [RADIO_AM] = { 9000, 6000, 3000 },
    [RADIO_FM] = { 15000, 10000, 7000 },
    [RADIO_FDV] = { 2400 },             /* 300..2700 Hz, its one (radio.c modes[]) */
};

/* "2.4k", "500" */
static const char *bw_text(int hz)
{
    static char text[8];

    if (hz >= 1000)
        lv_snprintf(text, sizeof text, "%d.%dk", hz / 1000, hz % 1000 / 100);
    else
        lv_snprintf(text, sizeof text, "%d", hz);
    return text;
}

/* the filter the radio is on, or the one just asked for */
static int filter_now(void)
{
    return radio_want_filter >= 0 ? radio_want_filter : radio.filter;
}

static int agc_now(void)
{
    return radio_want_agc >= 0 ? radio_want_agc : radio.agc;
}

/* "40M  7.100.000": the band and the frequency, top right in the popups */
static const char *where_text(void)
{
    static char where[32];
    uint32_t hz = tuned();

    format(where, sizeof where, "%s  %lu.%03lu.%03lu", radio_ui_band_label(hz),
           (unsigned long)(hz / 1000000), (unsigned long)(hz / 1000 % 1000),
           (unsigned long)(hz % 1000));
    return where;
}

/* the mode's name on the screen: DSB, ISB, ISB-U, ISB-L in LSB and USB
 * with one chosen (ssb_rx.h) */
static const char *mode_label(int mode)
{
    const char *n = ssb_rx_name(mode, dsp_from_sd);

    return n ? n : mode_names[mode];
}

/* the tile index (mode_tiles) of @mode, or -1 if it is not shown */
static int mode_tile_of(int mode)
{
    for (int i = 0; i < MODE_SCREEN; i++)
        if ((int)mode_tiles[i] == mode)
            return i;
    return -1;
}

static void mode_chosen(int tile)
{
    if (tile >= 0 && tile < MODE_SCREEN)
        radio_request(tuned(), mode_tiles[tile]);
}

/* the MODE popup: its tiles in mode_tiles order (not the enum's), each
 * enabled only where the radio can do it now. FreeDV is a tile only in a
 * build with its modem (SBX_FREEDV); else it is an app, FREEDV.BIN (MENU >
 * TOOLS > APPS), and mode_tiles leaves it out. */
static void open_mode_popup(void)
{
    for (int i = 0; i < MODE_SCREEN; i++) {
        int m = mode_tiles[i];

        mode_shown[i] = modes[m];
        mode_shown[i].enabled = radio_mode_ok(m, tuned());
#ifdef SBX_FREEDV
        if (m == RADIO_FDV)
            mode_shown[i].sub = radio_fdv_name(radio_fdv_mode());
#endif
    }
    ui_mode_popup_open(mode_shown, MODE_SCREEN, mode_tile_of(tuned_mode()), where_text(), mode_chosen);
}

static void filter_chosen(int filter)
{
    radio_want_filter = filter;
    radio_cp_hand = 1;
}

/* @mode's filter @f's width, Hz: the preset its stock slot is set to (the
 * FILTER popup's, radio_fil_preset), else its own */
static int filter_width(int mode, int f)
{
    int p, s = radio_filter_slot(mode, f);

    if (mode < 0 || mode >= RADIO_MODES || f < 0 || f >= radio_filter_count(mode))
        return 0;
    if (s >= 0 && mode < FILP_MODES && (p = radio_fil_preset[mode][s]) && filp_slot_ok(mode, p))
        return filp_width(mode, p - 1);
    return filter_bw[mode][f];
}

/* the receive filter's shape bit of @mode (passband.h PASSBAND_SOFT_...),
 * 0 where it has none (RTTY, AM: SHARP only) */
static int shape_bit(int mode)
{
    return mode == RADIO_LSB || mode == RADIO_USB ? PASSBAND_SOFT_SSB
           : mode == RADIO_CW || mode == RADIO_CWR ? PASSBAND_SOFT_CW : 0;
}

static int filter_popup_mode = -1;      /* the mode the open FILTER popup is for */
static struct ui_filter_more filter_more;

void radio_ui_filter_text(char *out, int size)
{
    int mode = radio.mode, f = filter_now(), n;
    struct settings s;

    if (!radio.rx || mode < 0 || mode >= RADIO_MODES || f < 0) {
        format(out, size, "no filter (%s)", radio.rx && mode >= 0 && mode < RADIO_MODES ? mode_names[mode] : "-");
        return;
    }
    settings_get(&s);
    n = format(out, size, "%s FIL%d:", mode_names[mode], f + 1);
    for (int i = 0; i < radio_filter_count(mode) && n < size; i++) {
        int sl = radio_filter_slot(mode, i);

        n += format(out + n, size - n, " %s%s", bw_text(filter_width(mode, i)),
                    sl >= 0 && mode < FILP_MODES && radio_fil_preset[mode][sl] ? "*" : "");
    }
    if (n < size)
        n += format(out + n, size - n, " | %s | PBT %s%d", !shape_bit(mode) ? "-"
                    : radio_shape_of(mode) == PASSBAND_SOFT ? "SOFT" : "SHARP",
                    radio_pbt[mode] > 0 ? "+" : "", radio_pbt_ok(mode) ? radio_pbt[mode] : 0);
    if (n < size && mode < FILP_MODES)
        format(out + n, size - n, " | kept %d %d %d %s%d", s.fil_preset[mode][0], s.fil_preset[mode][1],
               s.fil_preset[mode][2], s.pbt[mode] > 0 ? "+" : "", s.pbt[mode]);
}

/* the FILTER popup: the current filter @f set to preset @p, kept in its
 * stock slot (0, the stock filter, when that is as wide) and sent; SSB's
 * two wide filters take none */
static void preset_chosen(int f, int p)
{
    int mode = filter_popup_mode, v, sl = radio_filter_slot(mode, f);
    struct settings s;

    if (mode != radio.mode || mode < 0 || mode >= FILP_MODES || sl < 0 || !filp_width(mode, p))
        return;
    v = filp_width(mode, p) == filter_bw[mode][f] ? 0 : p + 1;
    radio_fil_preset[mode][sl] = (uint8_t)v;
    settings_get(&s);
    s.fil_preset[mode][sl] = (uint8_t)v;
    settings_set(&s);
    radio_want_filter = f;              /* radio_poll(): the filter's words again */
    LOGI("FIL%d %s (FILTER popup)", sl + 1, bw_text(filp_width(mode, p)));
}

/* the FILTER popup's SHAPE: SHARP <-> SOFT, the same setting as SET >
 * Function's SSB / CW Filter Shape */
static int shape_touched(void)
{
    int bit = shape_bit(filter_popup_mode);
    struct settings s;

    if (!bit || filter_popup_mode != radio.mode)
        return radio_shape_of(radio.mode);
    settings_get(&s);
    s.rx_soft = (s.rx_soft & (PASSBAND_SOFT_SSB | PASSBAND_SOFT_CW)) ^ bit;
    settings_set(&s);
    radio_rx_soft = s.rx_soft;
    radio_want_passband = 1;            /* radio_poll(): the passband again, with the shape */
    LOGI("filter shape %s (FILTER popup)", s.rx_soft & bit ? "SOFT" : "SHARP");
    return s.rx_soft & bit ? PASSBAND_SOFT : PASSBAND_SHARP;
}

#ifdef SBX_FREEDV
/* FreeDV's FIL: its three modes, as the TS popup's tiles */
static void fdv_chosen(int i)
{
    radio_set_fdv_mode(i);
    radio_ui_update();
}

static void open_fdv_popup(void)
{
    static const char *names[RADIO_FDV_MODES];

    for (int i = 0; i < RADIO_FDV_MODES; i++)
        names[i] = radio_fdv_name(i);
    ui_ts_popup_open(tr(STR_RADIO_FDV), names, RADIO_FDV_MODES, radio_fdv_mode(), where_text(), fdv_chosen);
}
#endif

/* the filters of the mode the radio is in: none while it is not receiving,
 * and none in a mode without them (WFM); in LSB .. AM the preset widths
 * and the SHAPE tile too; FreeDV's FIL picks its
 * mode instead (open_fdv_popup) */
static void open_filter_popup(void)
{
    static char title[24];
    int mode = radio.mode, nf = radio_filter_count(mode), n = filp_count(mode);

#ifdef SBX_FREEDV
    if (radio.rx && RADIO_MODE_FDV(mode)) {
        open_fdv_popup();
        return;
    }
#endif
    if (!radio.rx || !radio_func_ok(RADIO_FUNC_FILTER, mode))
        return;
    for (int i = 0; i < nf; i++) {
        filters[i].bw_hz = filter_width(mode, i);
        filters[i].enabled = radio_filter_ok(mode, i);      /* SSB's wide ones: our DSP */
    }
    filter_popup_mode = mode;
    filter_more.npreset = n < UI_FILTER_PRESETS ? n : UI_FILTER_PRESETS;
    for (int i = 0; i < filter_more.npreset; i++)
        filter_more.preset_hz[i] = filp_width(mode, i);
    filter_more.preset_from = nf - 3 > 0 ? nf - 3 : 0;     /* SSB's wide ones: no presets */
    filter_more.preset_chosen = preset_chosen;
    filter_more.shape = n ? radio_shape_of(mode) : -1;
    filter_more.shape_enabled = shape_bit(mode) != 0;
    filter_more.shape_touched = shape_touched;
    lv_snprintf(title, sizeof title, tr(STR_RADIO_FILTER), mode_names[mode]);
    ui_filter_popup_open(title, filters, nf, filter_now(), where_text(), filter_chosen,
                         n ? &filter_more : 0);
}

/* ------------------------------------------------------------ FUNC popup */

/* the tiles: in the analog modes P.AMP, NB, NR, NOTCH, then COMP on the
 * second row (in CW BK-IN there instead, upstream's); in the digital voice
 * modes P.AMP, CALL and HISTORY (NB, NR, NOTCH and COMP are not theirs);
 * SPLIT after them outside the DV modes (txfreq.h). In FM and the DV modes
 * DUP and REV after those (drivers/duplex.h): DUP steps SIMPLEX -> DUP- ->
 * DUP+ (saved), REV listens on the input. In FM TONE in COMP's place
 * (drivers/tone_sql.h): OFF -> TONE -> TSQL -> DTCS (saved) */
enum { F_PREAMP, F_NB, F_NR, F_NOTCH, F_COMP, F_CALL, F_HISTORY, F_BKIN, F_SPLIT, F_DUP, F_REV, F_TONE, F_LOG, F_WX, F_AB, F_AEQB, F_FILTERS, F_COUNT };
static const uint16_t preamp_names[RADIO_PREAMPS] = { STR_RADIO_P_AMP1, STR_RADIO_P_AMP2, STR_RADIO_OFF, STR_RADIO_ATT };
static int func_state[F_COUNT];         /* what the popup shows */
static int func_tiles[UI_FUNC_MAX], func_n;     /* the popup's tiles: F_* */

/* ---- VFO A and B (vfo_ab.h) */
static struct vfo_ab vfos;
static int key_mic_vm(void);
static int on_memory(void);
static int memory_now(void);

static int vfo_can(uint32_t hz, int mode)
{
    return radio_can_tune(hz) && mode < RADIO_MODES && radio_mode_ok(mode, hz);
}

void radio_ui_vfo_load(const struct settings *s)
{
    vfo_ab_load(&vfos, s->vfo_b_hz, s->vfo_b_mode, s->vfo_sel, vfo_can);
}

static int vfo_put(struct settings *s, void *arg)
{
    (void)arg;
    s->vfo_b_hz = vfos.hz;
    s->vfo_b_mode = (uint8_t)(vfos.hz ? vfos.mode + 1 : 0);
    s->vfo_sel = (uint8_t)vfos.on_b;
    return 1;
}

/* the frequency A/B would go to: SPLIT's transmit one, else the other VFO's */
static uint32_t vfo_other_hz(void)
{
    return txfreq_split() && txfreq_split_hz() ? txfreq_split_hz() : vfos.hz;
}

/* A/B, or A=B with @copy. Not while the radio sends or a code plug's
 * channel has it; from a memory channel A/B only goes back to the VFO */
static void vfo_key(int copy)
{
    uint32_t hz = tuned();
    int mode = tuned_mode();
    char t[24];

    if (!radio.rx || !hz)
        return;
    if (radio_tx.on) {
        menu_ui_note(tr(STR_CP_TRANSMITTING));
        return;
    }
    if (not_now(cp_tune_stay()))
        return;
    if (on_memory()) {
        key_mic_vm();
        return;
    }
    if (copy) {
        vfo_ab_copy(&vfos, hz, mode);
        settings_update(vfo_put, 0);
        menu_ui_note("A=B");
        return;
    }
    if (txfreq_split() && txfreq_split_hz()) {          /* receive and transmit exchanged */
        uint32_t to = txfreq_split_hz();

        if (!vfo_can(to, mode) || txfreq_set_split_hz(hz))
            return;
        txfreq_keep();
        vfos.on_b = !vfos.on_b;
        mode = -1;
        hz = to;
    } else {
        vfo_ab_swap(&vfos, &hz, &mode);
    }
    settings_update(vfo_put, 0);
    radio_request(hz, mode);
    lv_snprintf(t, sizeof t, "VFO %s", vfos.on_b ? "B" : "A");
    menu_ui_note(t);
}

/* an FM voice transmission is on: TONE's key sends the 1750 Hz tone */
static int burst_now(void)
{
    return radio_tx.on && radio.mode == RADIO_FM && !radio_tx_digital && dsp_from_sd;
}

static void func_item(int i, struct ui_func_item *it)
{
    static const uint16_t names[F_COUNT] = { STR_RADIO_P_AMP, STR_RADIO_NB, STR_RADIO_NR, STR_RADIO_NOTCH, STR_RADIO_COMP,
                                             STR_RADIO_CALL, STR_RADIO_HISTORY, STR_RADIO_BK_IN, STR_RADIO_SPLIT,
                                             STR_RADIO_DUP, STR_RADIO_REV, STR_NONE, STR_QSO_LOG, STR_RADIO_WX };
    static char comp[24];
    static const int func[F_NOTCH + 1] = { RADIO_FUNC_PREAMP, RADIO_FUNC_NB, RADIO_FUNC_NR,
                                           RADIO_FUNC_NOTCH };
    static char count[8];
    int v = func_state[i];

    it->name = i == F_PREAMP && v == RADIO_ATT ? tr(STR_RADIO_ATT) : tr_id(names[i]);
    if (i == F_CALL) {
        it->enabled = true;
        it->value = call_ui_show_name(v);
        it->on = v != CALL_SHOW_OFF;
        return;
    }
    if (i == F_COMP) {                  /* SSB's, with our DSP (as stock's: SSB only) */
        struct settings s;

        settings_get(&s);
        it->enabled = radio.rx && dsp_from_sd && (radio.mode == RADIO_LSB || radio.mode == RADIO_USB);
        if (v)
            format(comp, sizeof comp, "%s %d", tr(STR_RADIO_ON), s.comp);
        it->value = v ? comp : tr(STR_RADIO_OFF);
        it->on = v;
        return;
    }
    if (i == F_TONE && burst_now()) {   /* sending: the 1750 Hz tone some repeaters open on */
        it->name = "1750 Hz";
        it->enabled = true;
        it->value = radio_tone_burst > 0 ? tr(STR_RADIO_ON) : tr(STR_RADIO_BURST_SEND);
        it->on = radio_tone_burst > 0;
        return;
    }
    if (i == F_TONE) {                  /* FM, our DSP's tone squelch (tone_sql.h): OFF TONE TSQL DTCS */
        it->name = "TONE";
        it->enabled = radio.rx && dsp_from_sd && radio.mode == RADIO_FM;
        it->value = v ? tone_mode_name(v) : tr(STR_RADIO_OFF);
        it->on = v != TONE_OFF;
        return;
    }
    if (i == F_BKIN) {                  /* CW, our DSP's keyer: semi break-in */
        it->enabled = radio.rx && dsp_from_sd;
        it->value = v ? tr(STR_RADIO_BK_IN) : tr(STR_RADIO_OFF);
        it->on = v;
        return;
    }
    if (i == F_DUP || i == F_REV) {     /* duplex: what a key-up here would do */
        int from_auto, d = duplex_dir_at(tuned_mode(), tuned(), &from_auto);

        it->enabled = radio.rx && (i == F_DUP || (d != DUP_SIMPLEX && !cp_tune_channel()));
        it->value = i == F_REV ? (d == DUP_SIMPLEX ? tr(STR_RADIO_OFF) : duplex_name(d))
                  : v != DUP_SIMPLEX ? duplex_name(v)
                  : from_auto ? tr(STR_RADIO_AUTO) : duplex_name(d);       /* a code plug channel's own too */
        it->on = i == F_DUP && d != DUP_SIMPLEX;
        return;
    }
    if (i == F_SPLIT) {                 /* transmit on the other VFO (txfreq.h) */
        it->enabled = radio.rx && radio.mode != RADIO_WFM;
        it->value = v ? tr(STR_RADIO_ON) : tr(STR_RADIO_OFF);
        it->on = v;
        return;
    }
    if (i == F_HISTORY) {
        lv_snprintf(count, sizeof count, "%d", call_log_count());
        it->enabled = true;
        it->value = count;
        it->on = false;
        return;
    }
    if (i == F_LOG) {                   /* the one-touch entry card (qso_entry.c); keys nothing */
        it->enabled = true;
        it->value = tr(STR_QSO_SAVE);
        it->on = false;
        return;
    }
    if (i == F_WX) {                    /* opens the WEATHER page; keys nothing */
        it->enabled = true;
        it->value = tr(STR_RADIO_OPEN);
        it->on = false;
        return;
    }
    if (i == F_FILTERS) {               /* opens the FILTERS page; keys nothing */
        it->name = tr(STR_FILTER_TITLE);
        it->enabled = true;
        it->value = tr(STR_RADIO_OPEN);
        it->on = false;
        return;
    }
    if (i == F_AB || i == F_AEQB) {     /* the two VFOs (vfo_ab.h); keys nothing */
        static char other[16];
        uint32_t hz = vfo_other_hz();

        it->name = i == F_AB ? "A/B" : "A=B";
        it->enabled = radio.rx;
        if (i == F_AB && hz)
            lv_snprintf(other, sizeof other, "%s %lu.%03lu", vfos.on_b ? "A" : "B", (unsigned long)(hz / 1000000),
                        (unsigned long)(hz % 1000000 / 1000));
        it->value = i == F_AEQB ? tr(STR_RADIO_VFO_COPY) : hz ? other : vfos.on_b ? "A" : "B";
        it->on = false;
        return;
    }
    it->enabled = radio.rx && radio_func_ok(func[i], radio.mode);
    if (i == F_PREAMP) {
        it->value = radio_func_ok(RADIO_FUNC_ATT, radio.mode) ? tr_id(preamp_names[v])
                  : v == RADIO_PAMP_OFF ? tr(STR_RADIO_OFF) : tr(STR_RADIO_ON);         /* V/UHF: one preamp */
        it->on = v != RADIO_PAMP_OFF;
    } else {
        it->value = v ? (i == F_NOTCH ? tr(STR_RADIO_AUTO) : tr(STR_RADIO_ON)) : tr(STR_RADIO_OFF);
        it->on = v;
    }
}

#define BURST_MS 1000                   /* the 1750 Hz tone, a touch */

/* the TONE tile again, if the popup shows it */
static void func_tone_show(void)
{
    struct ui_func_item it;

    for (int t = 0; t < func_n; t++)
        if (func_tiles[t] == F_TONE) {
            func_item(F_TONE, &it);
            ui_func_popup_set(t, &it);  /* nothing when the popup is closed */
        }
}

/* the gui tick: TONE's tile is 1750 Hz's while an FM transmission is on */
static void func_tone_poll(void)
{
    static int shown;
    int now = burst_now() ? 1 + (radio_tone_burst > 0) : 0;

    if (now != shown) {
        shown = now;
        func_tone_show();
    }
}

/* a touch steps the function on; the radio task carries it out */
static void func_tapped(int tile)
{
    struct ui_func_item it;
    int i = func_tiles[tile];

    if (i == F_AB || i == F_AEQB) {
        ui_popup_close();
        vfo_key(i == F_AEQB);
        return;
    }
    if (i == F_HISTORY) {
        call_ui_history_open();         /* closes the popup */
        return;
    }
    if (i == F_LOG) {                   /* the entry card, filled from the radio; keys nothing */
        qso_offer_from_radio();
        return;
    }
    if (i == F_FILTERS) {               /* the FILTERS page (closes the popup) */
        menu_ui_show(P_FILTERS);
        return;
    }
    if (i == F_WX) {                    /* the WEATHER page (closes the popup) */
        menu_ui_show(P_WEATHER);
        return;
    }
    if (i == F_DUP) {                   /* SIMPLEX -> DUP- -> DUP+, saved (duplex_store) */
        struct settings s;

        if (not_now(cp_tune_stay()))
            return;
        if (cp_tune_channel()) {        /* its own shift, or SIMPLEX by hand: talk around */
            if (duplex_by_hand())
                duplex_clear();
            else
                duplex_set(DUP_SIMPLEX);
            func_state[i] = DUP_SIMPLEX;
            return;
        }
        func_state[i] = (func_state[i] + 1) % DUP_N;
        duplex_set(func_state[i]);
        settings_get(&s);
        duplex_store(&s);
        settings_set(&s);
    } else if (i == F_REV) {            /* the input: tuned, the direction swapped; saved with the frequency */
        uint32_t to;
        int d;

        if (duplex_reverse(tuned_mode(), tuned(), &to, &d) == 0) {
            if (not_now(cp_tune_dup_rev(tuned_mode(), to, d, cp_tune_now())))
                return;
            func_state[F_DUP] = duplex_get();
        }
    } else if (i == F_CALL) {
        func_state[i] = (func_state[i] + 1) % CALL_SHOW_N;
        call_ui_set_show(func_state[i]);
    } else if (i == F_PREAMP) {
        if (radio_func_ok(RADIO_FUNC_ATT, radio.mode))
            func_state[i] = (func_state[i] + 1) % RADIO_PREAMPS;
        else                            /* V/UHF: on or off */
            func_state[i] = func_state[i] == RADIO_PAMP_OFF ? RADIO_PAMP1 : RADIO_PAMP_OFF;
        radio_want_preamp = func_state[i];
    } else if (i == F_TONE) {           /* OFF -> TONE -> TSQL -> DTCS -> OFF */
        struct tone_cfg c = radio_tone;

        if (radio_tx.on) {              /* never another tone in mid-transmission */
            if (burst_now())
                radio_tone_burst = BURST_MS;    /* on the one going; it keys nothing, and ends by itself */
            func_tone_show();
            return;
        }
        c.mode = (c.mode + 1) % TONE_MODES;
        if (not_now(cp_tune_tone(&c, cp_tune_now())))
            return;
        func_state[i] = c.mode;
    } else {
        if (i == F_SPLIT && not_now(cp_tune_stay()))
            return;
        func_state[i] = !func_state[i];
        if (i == F_NB)
            radio_want_nb = func_state[i];
        else if (i == F_NR)
            radio_want_nr = func_state[i];
        else if (i == F_NOTCH)
            radio_want_notch = func_state[i];
        else if (i == F_COMP) {
            struct settings s;

            settings_get(&s);
            s.comp_on = (uint8_t)func_state[i];
            settings_set(&s);
            radio_comp_on = func_state[i];      /* to the DSP (radio.c comp_word) */
        } else if (i == F_BKIN) {
            radio_key.bkin = func_state[i];     /* radio.c radio_key_poll */
            radio_ui_keyer_save();
        } else if (i == F_SPLIT) {
            if (func_state[i] && vfos.hz && txfreq_cross(tuned(), vfos.hz))
                txfreq_set_split_hz(vfos.hz);   /* cross-band split: the other VFO's */
            if (func_state[i])
                txfreq_split_from(tuned());     /* the other VFO: kept in this band, else from here */
            txfreq_set_split(func_state[i]);
            txfreq_keep();
            LOGI("SPLIT %s, TX %lu Hz", func_state[i] ? "on" : "off", (unsigned long)txfreq_split_hz());
        }
    }
    for (int t = 0; t < func_n; t++)    /* DUP and REV say each other's change too */
        if (t == tile || ((i == F_DUP || i == F_REV) && (func_tiles[t] == F_DUP || func_tiles[t] == F_REV))) {
            func_item(func_tiles[t], &it);
            ui_func_popup_set(t, &it);
        }
}

static void open_func_popup(void)
{
    struct ui_func_item items[UI_FUNC_MAX];

    func_state[F_PREAMP] = radio.preamp;
    func_state[F_NB] = radio.nb;
    func_state[F_NR] = radio.nr;
    func_state[F_NOTCH] = radio.notch;
    func_state[F_COMP] = radio_comp_on;
    func_state[F_BKIN] = radio_key.bkin;
    func_state[F_CALL] = call_ui_show();
    func_state[F_DUP] = duplex_get();
    func_state[F_SPLIT] = txfreq_split();
    func_state[F_TONE] = radio_tone.mode;
    func_n = 0;
    if (RADIO_MODE_DV(tuned_mode())) {
        func_tiles[func_n++] = F_PREAMP;
        func_tiles[func_n++] = F_CALL;
        func_tiles[func_n++] = F_HISTORY;
    } else {
        for (int i = F_PREAMP; i <= F_COMP; i++)
            func_tiles[func_n++] = i == F_COMP && (tuned_mode() == RADIO_CW || tuned_mode() == RADIO_CWR)
                                   ? F_BKIN : i == F_COMP && tuned_mode() == RADIO_FM ? F_TONE : i;
        func_tiles[func_n++] = F_SPLIT;
    }
    if (duplex_mode_ok(tuned_mode())) { /* FM and DV: after the rest, so their places stay */
        func_tiles[func_n++] = F_DUP;
        func_tiles[func_n++] = F_REV;
    }
    func_tiles[func_n++] = F_AB;
    func_tiles[func_n++] = F_AEQB;
    func_tiles[func_n++] = F_LOG;       /* last, so the other tiles keep their places */
    func_tiles[func_n++] = F_WX;        /* the WEATHER page shortcut */
    if (func_n < UI_FUNC_MAX)           /* FM's popup is full: SET > Tone Control/TBW has the key too */
        func_tiles[func_n++] = F_FILTERS;
    for (int t = 0; t < func_n; t++)
        func_item(func_tiles[t], &items[t]);
    ui_func_popup_open(items, func_n, where_text(), func_tapped);
}

/* the AGC key: FAST -> MID -> SLOW -> FAST */
static void next_agc(void)
{
    if (radio.rx && radio_func_ok(RADIO_FUNC_AGC, radio.mode))
        radio_want_agc = (agc_now() + 1) % 3;
}

/* ------------------------------------------------------------ band popup */

/* a band key: where it was left (SETTINGS.BIN), else its default */
static void band_chosen(int k)
{
    struct settings s;
    uint32_t hz = keys[k].hz;
    int mode = keys[k].mode;

    settings_get(&s);
    if (s.band_hz[k] && radio_can_tune(s.band_hz[k])) {
        hz = s.band_hz[k];
        if (s.band_mode[k])
            mode = s.band_mode[k] - 1;
    }
    if (!radio_mode_ok(mode, hz))
        mode = default_mode(hz);
    radio_request(hz, mode);
}

/* F-INP: a frequency typed in, the mode kept as it is */
static bool band_typed(uint32_t hz)
{
    if (!radio_can_tune(hz))
        return false;
    radio_request(hz, -1);
    return true;
}

int radio_ui_band_named(const char *name)
{
    for (int i = 0; i < UI_BAND_KEYS; i++) {
        const char *a = keys[i].name, *b = name;

        while (*a && *b && (*b >= 'a' && *b <= 'z' ? *b - 'a' + 'A' : *b) == *a)
            a++, b++;
        if (!*a && !*b)
            return i;
    }
    return -1;
}

void radio_ui_band_go(int k)
{
    if (k >= 0 && k < UI_BAND_KEYS)
        band_chosen(k);
}

static void open_band_popup(void)
{
    static const struct ui_band_cbs cbs = { band_chosen, band_typed };
    struct ui_band_item items[UI_BAND_KEYS];

    for (int i = 0; i < UI_BAND_KEYS; i++) {
        items[i].name = keys[i].key;
        items[i].enabled = radio_can_tune(keys[i].hz);
    }
    ui_band_popup_open(items, radio_ui_band_key(tuned()), where_text(), &cbs);
}

/* a touch on the frequency, as stock: the MHz digits, the band popup; the
 * kHz digits, TS on/off, and held, the TS popup */
static void on_freq(lv_event_t *e)
{
    lv_obj_t *f = lv_event_get_target(e);
    lv_point_t p;
    lv_area_t a;
    int x, held = lv_event_get_code(e) == LV_EVENT_LONG_PRESSED;

    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(f, &a);
    x = p.x - a.x1;
    if (x < ui_freq_mhz_width(f) + 4) {
        if (!held)
            open_band_popup();
    } else if (x < ui_freq_khz_end(f) + 4) {
        if (held) {
            open_ts_popup();
        } else {
            ts_toggle();
            radio_ui_update();
        }
    }
}

/* "VFO A" touched: to a memory channel and back, as the microphone's V/M */
static void on_vfo(lv_event_t *e)
{
    (void)e;
    key_mic_vm();
    radio_ui_update();
}

/* in "7.074.00", the index of the digit a tuning step of @step Hz moves
 * (its highest: 8.33 kHz the 1 kHz digit), as freq.c; -1 none (under 10 Hz) */
static int step_digit(const char *text, uint32_t step)
{
    static const uint32_t steps[] = { 1000000, 100000, 10000, 1000, 100, 10 };
    int k = -1, dot1, dot2;

    for (int i = 5; i >= 0; i--)
        if (step >= steps[i])
            k = i;
    if (k < 0 || step > 9999999)
        return -1;
    for (dot1 = 0; text[dot1] && text[dot1] != '.'; dot1++)
        ;
    for (dot2 = dot1 + 1; text[dot2] && text[dot2] != '.'; dot2++)
        ;
    return k == 0 ? dot1 - 1 : k <= 3 ? dot1 + k : dot2 + k - 3;
}

/* "1.1 W" from mW */
static void watts(char *t, int size, int mw)
{
    lv_snprintf(t, size, "%d.%d W", mw / 1000, mw % 1000 / 100);
}

/* The PA's protection on the screen (ui/warn.c): while it holds the power
 * under RF POWER's, a bubble says why and what is left ("SWR 3.2: power
 * reduced", "10 W -> 1.1 W") and a tag says "SWR" or "PA", until a second
 * after it lets go; a transmission it ended, three seconds. A high SWR at
 * a power too low to fold back (SWR_WARN for 0.3 s, until under
 * SWR_CLEAR) is said too: the antenna may be off. */
#define SWR_WARN  30
#define SWR_CLEAR 25
volatile int radio_ui_warn_test;

/* an SWR x 10 as shown: "3.2", "23" from 10 up, ">99" for a total
 * reflection (radio_tx_swr_x10's 999: too much to work out), "?" none */
static const char *swr_text(int swr)
{
    static char t[8];

    if (swr < 0)
        return "?";
    if (swr >= 999)
        return ">99";
    if (swr >= 100)
        lv_snprintf(t, sizeof t, "%d", (swr + 5) / 10);
    else
        lv_snprintf(t, sizeof t, "%d.%d", swr / 10, swr % 10);
    return t;
}

/* the warning's tag: "SWR 3.2" (@swr x 10), or with @swr -2 the PA's
 * current, "PA 2.8A" */
static const char *swr_tag(int swr, int ma)
{
    static char t[16];

    if (swr == -2)
        lv_snprintf(t, sizeof t, tr(STR_RADIO_PA_A), ma / 1000, ma % 1000 / 100);
    else
        lv_snprintf(t, sizeof t, tr(STR_RADIO_SWR), swr_text(swr));
    return t;
}

static void tx_warning(void)
{
    static unsigned trips;
    static TickType_t until;            /* the bubble stays till then */
    static TickType_t high_since;       /* the SWR over SWR_WARN since, 0 not */
    static int high;                    /* ... said */
    TickType_t now = xTaskGetTickCount();
    char a[40], b[40], w1[12], w2[12];
    int swr = radio_tx.on ? radio_tx_swr : -1;

    if (swr >= SWR_WARN) {
        if (!high_since)
            high_since = now;
        if (now - high_since >= pdMS_TO_TICKS(300))
            high = 1;
    } else {
        high_since = 0;
        if (swr < SWR_CLEAR)
            high = 0;
    }

    if (radio_ui_warn_test) {           /* "ui warn": made-up figures */
        radio_ui_warn_test = 0;
        ui_warn_show(tr(STR_RADIO_SWR_3_2_POWER), "10.0 W  ->  1.1 W", tr(STR_RADIO_SWR_3_2));
        until = now + pdMS_TO_TICKS(5000);
        return;
    }
    if (radio_tx_trips != trips) {
        trips = radio_tx_trips;
        lv_snprintf(a, sizeof a, tr(STR_RADIO_TX_STOPPED), (const char *)radio_tx_tripped);
        ui_warn_show(a, tr(STR_RADIO_THE_PA_DREW_TOO), tr(STR_RADIO_PA));
        until = now + pdMS_TO_TICKS(3000);
        return;
    }
    if (radio_tx_fold != RADIO_FOLD_NONE && radio_tx.on) {
        int swr = radio_tx_fold_swr, ma = radio_tx_fold_ma, po = radio_tx_po_mw(radio.band, radio_tx.now[0]);

        if (radio_tx_fold == RADIO_FOLD_SWR) {
            lv_snprintf(a, sizeof a, tr(STR_RADIO_SWR_POWER_REDUCED), swr_text(swr));
        } else {
            lv_snprintf(a, sizeof a, tr(STR_RADIO_PA_A_POWER_REDUCED), ma / 1000, ma % 1000 / 100);
        }
        watts(w1, sizeof w1, tx_guard_power(radio_tx_power) * 100);     /* RF POWER of 10 W, as held */
        if (po >= 0) {
            watts(w2, sizeof w2, po);
            lv_snprintf(b, sizeof b, "%s  ->  %s", w1, w2);
        } else {
            lv_snprintf(b, sizeof b, tr(STR_RADIO_UNDER_THE_ASKED_FOR), w1);
        }
        ui_warn_show(a, b, swr_tag(radio_tx_fold == RADIO_FOLD_SWR ? swr : -2, ma));
        until = now + pdMS_TO_TICKS(1000);
        return;
    }
    if (high) {                         /* high, but the power too low to fold back */
        int po = radio_tx_po_mw(radio.band, radio_tx.now[0]);

        lv_snprintf(a, sizeof a, tr(STR_RADIO_SWR_CHECK_THE_ANTENNA), swr_text(swr));
        if (po >= 0) {
            watts(w2, sizeof w2, po);
            lv_snprintf(b, sizeof b, tr(STR_RADIO_LOW_ENOUGH_NOT_REDUCED), w2);
        } else {
            lv_snprintf(b, sizeof b, tr(STR_RADIO_LOW_POWER_NOT_REDUCED));
        }
        ui_warn_show(a, b, swr_tag(swr, 0));
        until = now + pdMS_TO_TICKS(1000);
        return;
    }
    if (radio_tx.on && web_ptt_keyed()) {   /* the web page's PTT holds the transmitter (web_ptt.h) */
        ui_warn_show(tr(STR_RADIO_WEB_PTT), tr(STR_RADIO_WEB_PTT_NOTE), tr(STR_RADIO_WEB_PTT));
        until = now + pdMS_TO_TICKS(300);
        return;
    }
    if (until && (int32_t)(now - until) >= 0) {
        until = 0;
        ui_warn_hide();
    }
}

/* The filter chip (the layout's "filter_chip"; 0 none) and whether it
 * shows a PBT shift: then its text is longer ("2.4k -1200"), so smaller
 * and without the picture; -1 not set yet */
static lv_obj_t *filter_chip;
static const lv_font_t *chip_font;      /* the layout's for it */
static int chip_shifted = -1;

static void filter_chip_shifted(int on)
{
    const lv_font_t *font;

    if (!filter_chip || on == chip_shifted)
        return;
    chip_shifted = on;
    font = on ? &ui_font_semi_12 : chip_font;
    lv_obj_set_style_text_font(filter_chip, font, 0);
    lv_obj_set_style_pad_left(filter_chip, on ? 2 : 20, 0);
    lv_obj_set_style_pad_right(filter_chip, on ? 2 : 0, 0);
    lv_obj_set_style_pad_top(filter_chip,
                             (lv_obj_get_height(filter_chip) - lv_font_get_line_height(font)) / 2, 0);
    lv_obj_invalidate(filter_chip);
}

/* the filter chip's picture: a passband (a trapezoid) at its left, in
 * the chip's text colour; none with a PBT shift shown */
static void draw_filter_icon(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_draw_line_dsc_t d;
    lv_area_t a;
    int x, y;
    static const int8_t pt[4][2] = { { 0, 9 }, { 4, 0 }, { 12, 0 }, { 16, 9 } };

    if (chip_shifted > 0)
        return;
    lv_obj_get_coords(o, &a);
    x = a.x1 + 8;
    y = (a.y1 + a.y2) / 2 - 4;
    lv_draw_line_dsc_init(&d);
    d.color = lv_obj_get_style_text_color(o, 0);
    d.width = 2;
    d.round_start = d.round_end = 1;
    for (int i = 0; i < 3; i++) {
        d.p1.x = x + pt[i][0], d.p1.y = y + pt[i][1];
        d.p2.x = x + pt[i + 1][0], d.p2.y = y + pt[i + 1][1];
        lv_draw_line(lv_event_get_layer(e), &d);
    }
}

/* the same on the one-line frequency (EXPD), "438.500.00": up to the
 * first dot the MHz, up to the second the kHz */
static void on_freq_line(lv_event_t *e)
{
    lv_obj_t *l = lv_event_get_target(e);
    const char *text = lv_label_get_text(l);
    int held = lv_event_get_code(e) == LV_EVENT_LONG_PRESSED, dots = 0;
    lv_point_t p;
    uint32_t at;

    lv_area_t a;

    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(l, &a);
    p.x -= a.x1;                        /* the label's own coordinates */
    p.y = lv_area_get_height(&a) / 2;   /* its line, though touched just above or below */
    at = lv_label_get_letter_on(l, &p, false);
    for (uint32_t i = 0; text[i] && i < at; i++)
        dots += text[i] == '.';
    if (dots == 0) {
        if (!held)
            open_band_popup();
    } else if (dots == 1) {
        if (held) {
            open_ts_popup();
        } else {
            ts_toggle();
            radio_ui_update();
        }
    }
}

/* the CENT/FIX key or the scope's CENTER chip: the other one (from what
 * was just asked, if the radio task has not taken it yet) */
static void scope_mode_tapped(void)
{
    int fix = radio_want_scope_fix >= 0 ? radio_want_scope_fix : radio.scope_fix;

    radio_want_scope_fix = !fix;
}

/* The scope on the main screen or not, as stock: M.SCOPE turns it on and
 * off, EXIT (nothing else open) takes it away. Off, the screen shows the
 * frequency and the meter alone. */
static int scope_on = 1;

static void scope_show(int on)
{
    scope_on = on;
    if (!scope)
        return;
    if (on)
        lv_obj_remove_flag(scope, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(scope, LV_OBJ_FLAG_HIDDEN);
    ui_layout_update();                 /* the panels that go with its size */
}

/* The scope's size and pictures, kept in the settings: the SCOPE soft key
 * switches normal / enlarged (EXPD, the scope up over the meter, the
 * frequency on one line); held, it goes round both pictures -> the
 * spectrum alone -> the waterfall alone -> the 3D view */
static int scope_expd(void)
{
    struct settings s;

    settings_get(&s);
    return s.scope_expd != 0;
}

/* the needle meter (SET > Display > NEEDLE, or a finger held on the meter):
 * it takes the bar's and the large digits' place, the frequency goes on
 * one line. A card's own layout without it keeps its bar */
static lv_obj_t *needle_panel;

static int needle_on(void)
{
    struct settings s;

    settings_get(&s);
    return needle_panel && s.needle_meter == 1;
}

static void needle_toggle(void)
{
    struct settings s;

    if (!needle_panel)
        return;
    settings_get(&s);
    s.needle_meter = s.needle_meter != 1;
    settings_set(&s);
}

static enum ui_scope_show scope_view(void)
{
    struct settings s;

    settings_get(&s);
    return s.scope_view < UI_SCOPE_SHOWS ? (enum ui_scope_show)s.scope_view : UI_SCOPE_BOTH;
}

/* The scope's scale (ui/scope_scale.h), kept in the settings: a touch on
 * the header's grid text picks what the MULTI knob sets, REF -> the grid's
 * dB a row -> nothing again; the header shows it highlighted */
static int scope_adj;                   /* UI_SCOPE_ADJ_* */

static void scope_scale_saved(int *ref, int *db_row)
{
    struct settings s;

    settings_get(&s);
    *ref = s.scope_ref < -SCOPE_REF_MAX ? -SCOPE_REF_MAX
         : s.scope_ref > SCOPE_REF_MAX ? SCOPE_REF_MAX : s.scope_ref;
    *db_row = scope_db_row_step(s.scope_db_row, 0);     /* one of the steps */
}

static void scope_apply(void)
{
    int ref, db_row;

    if (!scope)
        return;
    ui_scope_set_view(scope, scope_expd(), scope_view());
    {
        struct settings s;

        settings_get(&s);
        ui_scope_set_auto(scope, !s.scope3d_plain);
        _Static_assert(sizeof s.scope_look == SLK_N, "a byte for each choice");
        ui_scope_set_look(scope, (const struct scope_look *)s.scope_look);
        ui_scope_set_full(scope, s.scope_expd == 2);
    }
    scope_scale_saved(&ref, &db_row);
    ui_scope_set_scale(scope, ref, db_row);
    ui_scope_set_adjusting(scope, scope_on ? scope_adj : UI_SCOPE_ADJ_NONE);
}

/* the 3D view's AUTO / PEAK chip: the auto look on or off, kept */
static void scope_auto_tapped(void)
{
    struct settings s;

    settings_get(&s);
    s.scope3d_plain = !s.scope3d_plain;
    settings_set(&s);
    scope_apply();
}

static void scope_grid_tapped(void)
{
    scope_adj = (scope_adj + 1) % 3;    /* NONE -> REF -> ROW -> NONE */
    scope_apply();
}

/* the MULTI knob @steps on the setting picked: REF 1 dB a click, the grid
 * a step of SCOPE_DB_ROWS; clockwise up, zoomed in */
static void scope_scale_turn(int steps)
{
    struct settings s;
    int ref, db_row;

    scope_scale_saved(&ref, &db_row);
    if (scope_adj == UI_SCOPE_ADJ_REF) {
        ref += steps;
        ref = ref < -SCOPE_REF_MAX ? -SCOPE_REF_MAX : ref > SCOPE_REF_MAX ? SCOPE_REF_MAX : ref;
    } else {
        db_row = scope_db_row_step(db_row, steps);
    }
    settings_get(&s);
    s.scope_ref = (int8_t)ref;
    s.scope_db_row = (uint8_t)db_row;
    settings_set(&s);
    scope_apply();
}

static void scope_toggle_expd(void)
{
    struct settings s;

    settings_get(&s);
    s.scope_expd = !s.scope_expd;
    settings_set(&s);
    if (!scope_on)                      /* EXPD wants the scope there */
        scope_show(1);
    scope_apply();
}

/* the scope's view, kept in the settings */
static void scope_set_view(int view)
{
    struct settings s;

    settings_get(&s);
    s.scope_view = (uint8_t)scope_view_valid(view);
    settings_set(&s);
    scope_apply();
}

/* EXPD/SET held: the next view, round */
static void scope_next_view(void)
{
    scope_set_view(scope_view_next(scope_view()));
}

/* ------------------------------------------------------------ SCOPE SET */

/* the panel's rows (ui/scope_panel.h): REF, then scope_look.h's */
static const char *sset_name(int i)
{
    return i ? scope_look_name(i - 1) : tr(STR_SLOOK_REF);
}

static const char *sset_value(int i, char *buf)
{
    struct settings s;
    int ref, db_row;

    settings_get(&s);
    if (i)
        return scope_look_text((const struct scope_look *)s.scope_look, i - 1, buf);
    scope_scale_saved(&ref, &db_row);
    lv_snprintf(buf, 16, "%s%d dB", ref > 0 ? "+" : "", ref);
    return buf;
}

static void sset_step(int i, int d)
{
    struct settings s;
    int ref, db_row;

    settings_get(&s);
    if (i) {
        if (!scope_look_step((struct scope_look *)s.scope_look, i - 1, d))
            return;
    } else {
        scope_scale_saved(&ref, &db_row);
        ref += d;
        if (ref < -SCOPE_REF_MAX || ref > SCOPE_REF_MAX)
            return;
        s.scope_ref = (int8_t)ref;
    }
    settings_set(&s);
    scope_apply();
}

/* the scope over the soft keys too; again: enlarged, as EXPD */
static int sset_full(int toggle)
{
    struct settings s;

    settings_get(&s);
    if (toggle) {
        s.scope_expd = s.scope_expd == 2 ? 1 : 2;
        settings_set(&s);
        scope_apply();
        ui_layout_update();             /* the panels that go with its size */
    }
    return s.scope_expd == 2;
}

static void sset_reset(void)
{
    struct settings s;

    settings_get(&s);
    memset(s.scope_look, 0, sizeof s.scope_look);
    s.scope_ref = 0;
    settings_set(&s);
    scope_apply();
}

static const struct ui_scope_panel scope_set = { sset_name, sset_value, sset_step, sset_full, sset_reset };

/* the popup's tile: a view, or the one after them, SET */
static void scope_view_chosen(int i)
{
    if (i < SCOPE_VIEWS)
        scope_set_view(i);
    else
        ui_scope_panel_open(&scope_set);
}

/* the view chip in the scope's header: the four views in a popup, the
 * one touched shown, and SET */
static void scope_view_tapped(void)
{
    static const char *names[SCOPE_VIEWS + 1];

    for (int i = 0; i < SCOPE_VIEWS; i++)
        names[i] = scope_view_name(i);
    names[SCOPE_VIEWS] = tr(STR_SLOOK_SET);
    ui_view_popup_open(names, SCOPE_VIEWS + 1, scope_view(), scope_view_chosen);
}

/* ------------------------------------------------------------ RDS */

/* the station's name (@ps) or its text, trimmed, into @buf; "" when not
 * in WFM, none yet, or SET > Function > RDS is OFF. The RDS task writes
 * them as groups come: a copy, so that a line is not read half-written. */
static const char *rds_text(int ps, char *buf, int size)
{
    struct settings s;
    const char *src = ps ? rds.ps : rds.rt;
    int a = 0, z, n;

    settings_get(&s);
    if (s.rds_off || radio.mode != RADIO_WFM || !radio.rx || (ps && !rds.ps_have))
        return "";
    for (n = 0; n < (ps ? 8 : 64) && src[n]; n++)
        ;
    while (a < n && src[a] == ' ')
        a++;
    z = n;
    while (z > a && src[z - 1] == ' ')
        z--;
    if (z - a > size - 1)
        z = a + size - 1;
    memcpy(buf, src + a, (size_t)(z - a));
    buf[z - a] = 0;
    return buf;
}

/* the text, where the layout puts it (after the name's fixed width),
 * ending before RIT when that shows */
static void rds_place(void)
{
    lv_obj_t *rt = ui_layout_find("rds_rt");
    int x, w;

    if (!rt)
        return;
    x = lv_obj_get_x(rt);
    w = (offset_on() ? 392 : 474) - x;
    if (w < 20)
        w = 20;
    if (lv_obj_get_width(rt) != w)
        lv_obj_set_width(rt, w);
}

/* ------------------------------------------------------------ the layout's names */

/* what "bind" may name: the values shown */
enum { B_STATUS, B_SMETER, B_FREQ, B_BAND_MODE, B_FILTER, B_OTHER_VFO, B_OTHER, B_STEP, B_RIT,
       B_KEY_MODE, B_KEY_FILTER, B_KEY_AGC, B_KEY_NBNR, B_KEY_SPAN, B_KEY_VFO, B_KEY_SCOPE,
       B_METER, B_TX_ROW, B_M_PO, B_M_SWR, B_M_ID, B_M_VD, B_M_ALC,
       B_VFO, B_TAG_PAMP, B_TAG_NB, B_TAG_NR, B_TAG_ATT, B_TAG_AGC, B_TAG_SPLIT,
       B_FREQ_TEXT, B_S_TEXT, B_SCOPE_NORMAL, B_SCOPE_EXPD, B_KEY_SCOPE_VIEW, B_BAND, B_MODE_NAME,
       B_RDS_PS, B_RDS_RT, B_TAG_TONE, B_NEEDLE, B_METER_LINE, B_METER_SIDE, B_COUNT };
static const char *const binds[B_COUNT] = {
    "status", "smeter", "freq", "band_mode", "filter", "other_vfo", "other", "step", "rit",
    "key_mode", "key_filter", "key_agc", "key_nbnr", "key_span", "key_vfo", "key_scope",
    "meter", "tx_row", "m_po", "m_swr", "m_id", "m_vd", "m_alc",
    "vfo", "tag_pamp", "tag_nb", "tag_nr", "tag_att", "tag_agc", "tag_split",
    "freq_text", "s_text", "scope_normal", "scope_expd", "key_scope_view", "band", "mode_name",
    "rds_ps", "rds_rt", "tag_tone", "needle", "meter_line", "meter_side",
};

/* what "tap" (and a soft key's "hold") may name */
enum { A_MODE, A_FILTER, A_SPAN, A_AGC, A_FUNC, A_SCOPE_MODE, A_SCOPE_EXPD, A_SCOPE_VIEW,
       A_SPAN_PANEL, A_COUNT };
static const char *const actions[A_COUNT] = { "mode", "filter", "span", "agc", "func", "scope_mode",
                                              "scope_expd", "scope_view", "span_panel" };

/* the scope's span, kHz across: the one asked for, else the one sent */
static int span_khz(void)
{
    return radio_want_scope_khz > 0 ? radio_want_scope_khz : radio.scope_khz;
}

/* "±2.5k", "±500k", "±2.5M", "FULL": half the span, as the stock key and
 * scope show it */
static const char *span_text(int khz)
{
    static char text[12];

    if (khz >= SPAN_FULL)
        lv_snprintf(text, sizeof text, tr(STR_RADIO_FULL));
    else if (khz >= 2000 && khz % 2000)
        lv_snprintf(text, sizeof text, "\xC2\xB1%d.%dM", khz / 2000, khz % 2000 / 200);
    else if (khz >= 2000)
        lv_snprintf(text, sizeof text, "\xC2\xB1%dM", khz / 2000);
    else if (khz % 2)
        lv_snprintf(text, sizeof text, "\xC2\xB1%d.5k", khz / 2);
    else
        lv_snprintf(text, sizeof text, "\xC2\xB1%dk", khz / 2);
    return text;
}

/* the SPAN key: the next span, after the widest the narrowest */
static void next_span(void)
{
    int khz = span_khz(), i, n = 0;

    while (n < N_SPANS && spans[n] <= radio_scope_max_khz())
        n++;                            /* the spans there are now */

    for (i = 0; i < n && spans[i] != khz; i++)
        ;
    radio_want_scope_khz = spans[i < n - 1 ? i + 1 : 0];
}

/* ------------------------------------------------------------- SPAN popup */

/* what the SPAN popup shows: the span, the widest there is, CENTER/FIX,
 * and in FIX the window's edges (set by hand, else where it is) */
static struct ui_span_view span_view(void)
{
    struct ui_span_view v;
    uint32_t c = radio_scope_centre(rx_hz()), half;

    v.khz = span_khz();
    v.max_khz = radio_scope_max_khz();
    v.fix = (radio_want_scope_fix >= 0 ? radio_want_scope_fix : radio.scope_fix) != 0;
    half = (uint32_t)v.khz * 500;
    v.lo = radio.scope_hi ? radio.scope_lo : c > half ? c - half : 0;
    v.hi = radio.scope_hi ? radio.scope_hi : c + half;
    return v;
}

static void span_chosen(int khz)
{
    radio_want_scope_khz = khz;
}

static void span_fix(bool on)
{
    radio_want_scope_fix = on;
}

/* an edge from the keypad: with the other one as it is, the window */
static void span_edge(int which, uint32_t hz)
{
    struct ui_span_view v = span_view();

    if (which)
        v.hi = hz;
    else
        v.lo = hz;
    if (v.hi > v.lo) {
        radio_want_scope_lo = v.lo;
        radio_want_scope_hi = v.hi;     /* last: radio_poll() takes both */
    }
}

static void open_span_popup(void)
{
    static const struct ui_span_cbs cbs = { span_chosen, span_fix, span_edge };
    struct ui_span_view v = span_view();

    ui_span_popup_open(spans, SPAN_FULL, &v, &cbs);
}

/* the meters now: while transmitting what the ADC and the sub-CPU read
 * (radio.c), the supply always; -1 what is not known (COMP) */
static struct ui_meter meter_now(void)
{
    struct ui_meter m = { radio_tx.on != 0, UI_METER_S_NONE, -1, -1, -1, -1, -1, radio_vd_mv, -1 };

    if (m.tx) {
        m.po_mw = radio_tx_po_mw(radio.band, radio_tx.now[0]);
        m.id_ma = radio_tx_id_ma(radio_tx.now[2]);
        m.swr_g = radio_tx_gamma(radio.band, radio_tx.now[0], radio_tx.now[1]);
        m.swr_x10 = radio_tx_swr_x10(m.swr_g);
        m.alc = radio_tx_alc_pct(radio.band, radio_tx.alcl);
        if (radio_tx.comp_db10 >= 0)    /* our DSP's, with COMP on in SSB */
            m.comp_db = (radio_tx.comp_db10 + 5) / 10;
    } else if (radio.rx && radio.smeter >= 0) {
        m.s_db = radio_smeter_db(radio.smeter);
    }
    return m;
}

/* "1.15 W", "8.1 V": @milli thousandths, with @decimals figures after
 * the point; "--" when not known */
static const char *milli_text(char *text, int size, int milli, int decimals, const char *unit)
{
    if (milli < 0)
        return "--";
    if (decimals == 1) {
        milli = (milli + 50) / 100;     /* tenths, rounded */
        lv_snprintf(text, size, "%d.%d %s", milli / 10, milli % 10, unit);
    } else {
        milli = (milli + 5) / 10;       /* hundredths */
        lv_snprintf(text, size, "%d.%02d %s", milli / 100, milli % 100, unit);
    }
    return text;
}

/* the status bar's clock: the UTC there is (utc_clock.h) with SET > Time
 * Set's offset, Manual or Auto (GPS) (tz_clock.h) */
static int local_minutes(void)
{
    return utc_clock_local_minutes();
}

/* the status bar's icons (status_bar.h) */
/* the battery and the source for the status bar (charger.c, which
 * charger_poll() reads once a second) */
static void battery_state(struct ui_status *st)
{
    struct settings s;
    int p = charger_percent_shown(), pw = charger_power();

    settings_get(&s);
    st->batt_pct = p;
    st->batt_none = charger_no_battery();
    st->batt_charging = charger.charging;
    st->batt_bars = s.batt_bars;
    st->batt_dim = p >= 0 && p <= 5 && !charger.charging && (xTaskGetTickCount() / pdMS_TO_TICKS(500)) % 2;
    st->power = pw == CHARGER_ON_DC ? UI_PWR_DC : pw == CHARGER_ON_USB ? UI_PWR_USB : UI_PWR_BATTERY;
}

/* Notes when the source comes or goes, and when the battery runs low:
 * BATTERY LOW once under 15 %, BATTERY EMPTY once under 5 % (again
 * after it has been charged over 20 %) */
static void battery_notes(void)
{
    static int power = -1;
    static struct batt_note note;       /* batt_low.h: not by a transmission's sag */
    static unsigned polls;
    int p = charger_percent_shown(), pw = charger_power(), say;
    char t[64];                         /* Japanese is longer */

    if (charger.polls == polls || charger.polls < 3)
        return;                         /* a new reading, once it has settled */
    polls = charger.polls;
    if (power >= 0 && pw != power)
        menu_ui_note(pw == CHARGER_ON_DC ? tr(STR_RADIO_DC_POWER) : pw == CHARGER_ON_USB ? tr(STR_RADIO_USB_POWER)
                                          : tr(STR_RADIO_ON_BATTERY));
    power = pw;
    say = batt_note_step(&note, p, charger.charging || pw == CHARGER_ON_DC, radio_tx.on);
    if (say == 5) {
        menu_ui_note_in(tr(STR_RADIO_BATTERY_EMPTY), UI_RED);
    } else if (say) {
        lv_snprintf(t, sizeof t, tr(STR_RADIO_BATTERY_LOW), p);
        menu_ui_note_in(t, UI_AMBER);
    }
}

static void icon_states(struct ui_status *st)
{
    static struct wifi_status w;        /* static: it holds the scan list */
    enum usb_state u = usb_state();

    st->phones = radio_phones() != 0;
    st->stereo = radio.rx && radio.mode == RADIO_WFM && radio.stereo;
    st->gps = !gps.on ? UI_GPS_OFF : gps.fix ? UI_GPS_FIX : UI_GPS_NO_FIX;
    st->bt = !bt.on ? UI_BT_OFF : bt.connected ? UI_BT_CONNECTED : UI_BT_ON;
    wifi_status(&w);
    switch (w.state) {
    case WIFI_OFF:       st->wifi = UI_WIFI_OFF; break;
    case WIFI_CONNECTED: st->wifi = UI_WIFI_CONNECTED; break;
    case WIFI_FAILED:    st->wifi = UI_WIFI_FAILED; break;
    default:             st->wifi = UI_WIFI_JOINING; break;
    }
    st->wifi_bars = w.rssi >= -60 ? 3 : w.rssi >= -75 ? 2 : 1;
    st->usb = u == USB_NO_CABLE ? UI_USB_NONE :
              u >= USB_CONFIGURED ? UI_USB_CONNECTED : UI_USB_ATTACHING;
    if (ic705_dir)
        st->sd = remote_busy() ? UI_SD_BUSY : UI_SD_OK;
    else
        st->sd = card_result > 0 || card_result == E_NOCARD ? UI_SD_NONE : UI_SD_ERROR;
}

/* SPLIT's place on the tag row (txfreq.h); else FM/DV duplex in force
 * here, manual or the Auto Repeater's (drivers/duplex.h): where a key-up
 * would transmit; "" when neither */
static const char *split_place_text(void)
{
    int from_auto, d;

    if (txfreq_split())
        return tr(STR_RADIO_SPLIT);
    d = radio.rx ? duplex_dir_at(tuned_mode(), tuned(), &from_auto) : DUP_SIMPLEX;
    return d == DUP_SIMPLEX ? "" : duplex_name(d);
}

static void get(int bind, struct ui_value *v)
{
    static char text[32];               /* shown (copied) before the next call */
    static struct ui_status status;

    switch (bind) {
    case B_STATUS:
        status = (struct ui_status){
            .tx = radio_tx.on != 0,
            .fpga_test = radio_fpga_ours != 0 && tx_guard_test_fpga_state() != TXG_FPGA_RELEASE,     /* SET > Function > FPGA (fpga_choice.h) */
            .fpga_tx_refused = radio_fpga_ours != 0 && tx_guard_test_fpga_state() == TXG_FPGA_REFUSED,
            .vox = vox_on() != 0,           /* VOX ON: the mic may key (vox.h) */
            .tx_ok = radio_tx_possible() != 0,
            .minutes = local_minutes(),
        };
        battery_state(&status);
        icon_states(&status);
        v->ptr = &status;
        break;
    /* the functions' tags, as stock: each its text while on, else nothing */
    case B_TAG_PAMP: case B_TAG_NB: case B_TAG_NR: case B_TAG_ATT: case B_TAG_AGC: case B_TAG_SPLIT: {
        static const uint16_t agc_tags[3] = { STR_RADIO_AGC_F, STR_RADIO_AGC_M, STR_RADIO_AGC_S };
        int hf = radio.rx && radio_func_ok(RADIO_FUNC_ATT, radio.mode);

        switch (bind) {
        case B_TAG_PAMP: v->text = !radio.rx || radio.preamp > RADIO_PAMP2 ? "" : !hf ? tr(STR_RADIO_P_AMP)
                                   : radio.preamp == RADIO_PAMP2 ? tr(STR_RADIO_P_AMP2) : tr(STR_RADIO_P_AMP1); break;
        case B_TAG_NB:   v->text = radio.nb && radio_func_ok(RADIO_FUNC_NB, radio.mode) ? tr(STR_RADIO_NB) : ""; break;
        case B_TAG_NR:   v->text = radio.nr && radio_func_ok(RADIO_FUNC_NR, radio.mode) ? tr(STR_RADIO_NR) : ""; break;
        case B_TAG_ATT:  v->text = hf && radio.preamp == RADIO_ATT ? tr(STR_RADIO_ATT) : ""; break;
        case B_TAG_AGC:  v->text = radio.rx && radio_func_ok(RADIO_FUNC_AGC, radio.mode)
                                   ? tr_id(agc_tags[agc_now()]) : ""; break;
        default:         /* SPLIT, else DUP- / DUP+ (split_place_text) */
            v->text = split_place_text();
            break;
        }
        break;
    }
    case B_TAG_TONE:                    /* FM's tone squelch (tone_sql.h): "T 88.5", "TSQL 88.5", "DTCS 023N" */
        if (radio.rx && tuned_mode() == RADIO_FM) {  /* with stock's DSP too: TSQL / DTCS then stay shut */
            if (split_place_text()[0] || offset_on())   /* DUP/SPLIT or RIT on the row too: the short */
                tone_tag_short(&radio_tone, text, sizeof text);   /* form, "TSQL" (test_tone_wiring) */
            else
                tone_tag(&radio_tone, text, sizeof text);
        } else {
            text[0] = 0;
        }
        v->text = text;
        break;
    case B_VFO:                         /* a transverter: the frequency on the air; SPLIT: where it transmits (the other VFO), else VFO A */
        if (xvert_run_text(text, sizeof text, radio_tx.on ? radio_tx.hz : tuned(), radio_tx.on)) {
            v->text = text;
        } else if (txfreq_split() && txfreq_split_hz()) {
            uint32_t t = txfreq_split_hz();

            lv_snprintf(text, sizeof text, tr(STR_RADIO_SPLIT_TX), (unsigned long)(t / 1000000),
                        (unsigned long)(t % 1000000 / 10));
            v->text = text;
        } else if (cp_tune_channel()) {
            lv_snprintf(text, sizeof text, tr(STR_CP_ON), cp_tune_channel()->ch);
            v->text = text;
        } else if (on_memory()) {
            lv_snprintf(text, sizeof text, "M-CH %d", memory_now() + 1);
            v->text = text;
        } else {
            v->text = vfos.on_b ? "VFO B" : "VFO A";
        }
        break;
    case B_BAND:     v->text = radio_ui_band_label(tuned()); break;
    case B_RDS_PS: case B_RDS_RT:       /* WFM's RDS (modes/rds.c), unless SET > Function says OFF */
        v->text = rds_text(bind == B_RDS_PS, text, sizeof text);
        break;
    case B_MODE_NAME: v->text = mode_label(tuned_mode()); break;
    case B_FREQ_TEXT: {                 /* the one-line frequency (EXPD): "438.500.00" */
        uint32_t hz = shown_hz();

        if (freq_line && freq_line_red != (radio_tx.on != 0)) {
            freq_line_red = radio_tx.on != 0;
            lv_obj_set_style_text_color(freq_line, ui_c(freq_line_red ? UI_RED : UI_FG), 0);
        }
        lv_snprintf(text, sizeof text, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                    (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
        v->text = text;
        if (freq_zeros) {               /* "0" / "00" before it, up to three MHz digits */
            const lv_font_t *f = lv_obj_get_style_text_font(freq_line, 0);
            const char *z = hz >= 100000000 ? "" : hz >= 10000000 ? "0" : "00";

            if (lv_strcmp(lv_label_get_text(freq_zeros), z))
                lv_label_set_text(freq_zeros, z);
            /* the line's right end does not move (top_right in the layout),
             * even before its new text is laid out: from there back over
             * the figures, then the zeros */
            int x = lv_obj_get_x(freq_line) + lv_obj_get_width(freq_line)
                    - lv_text_get_width(text, lv_strlen(text), f, 0);
            int at = step_digit(text, step_of(tuned_mode()));

            lv_obj_set_pos(freq_zeros, x - lv_text_get_width(z, lv_strlen(z), f, 0),
                           lv_obj_get_y(freq_line));
            /* the step mark over its digit, as on the large frequency */
            if (at < 0) {
                lv_obj_add_flag(freq_mark, LV_OBJ_FLAG_HIDDEN);
            } else {
                x += lv_text_get_width(text, at, f, 0) + ui_freq_digit_middle(f, text[at])
                     - UI_FREQ_MARK_W / 2;      /* over the digit's middle as drawn */
                lv_obj_set_pos(freq_mark, x, lv_obj_get_y(freq_line) + ui_freq_digit_top(f)
                               - UI_FREQ_MARK_H - UI_FREQ_MARK_GAP);
                lv_obj_remove_flag(freq_mark, LV_OBJ_FLAG_HIDDEN);
            }
        }
        break;
    }
    case B_S_TEXT: {                    /* the signal in figures (EXPD): "S7", "S9+20" */
        int db = radio.rx && radio.smeter >= 0 ? radio_smeter_db(radio.smeter) : UI_SMETER_NONE;

        if (db == UI_SMETER_NONE)
            v->text = "";
        else if (db > 0)
            lv_snprintf(text, sizeof text, "S9+%d", (db + 5) / 10 * 10), v->text = text;
        else
            lv_snprintf(text, sizeof text, "S%d", db <= -48 ? 1 : 9 + (db - 3) / 6), v->text = text;
        break;
    }
    case B_SCOPE_NORMAL: v->enabled = !(scope_on && scope_expd()) && !needle_on(); break;
    case B_SCOPE_EXPD:   v->enabled = (scope_on && scope_expd()) || needle_on(); break;
    case B_NEEDLE:       v->enabled = needle_on() && !(scope_on && scope_expd()); break;
    case B_METER_LINE:   v->enabled = scope_on && scope_expd(); break;
    case B_METER_SIDE:   v->enabled = !(scope_on && scope_expd()); break;
    case B_KEY_SCOPE_VIEW: {
        v->text = scope_view_name(scope_view());
        v->active = scope_on && scope_expd();
        break;
    }
    case B_SMETER:   v->num = radio.rx && radio.smeter >= 0 ? radio_smeter_db(radio.smeter) : UI_SMETER_NONE;
                     break;
    case B_FREQ:     v->num = shown_hz(), v->num2 = step_of(tuned_mode()), v->active = radio_tx.on != 0; break;
    case B_BAND_MODE:
        lv_snprintf(text, sizeof text, "%s \xC2\xB7 %s", radio_ui_band_label(tuned()),
                    mode_label(tuned_mode()));
        v->text = text;
        break;
    case B_STEP: {
        uint32_t st = step_of(tuned_mode());

        if (st >= 1000)
            lv_snprintf(text, sizeof text, tr(STR_RADIO_TS_KHZ), (unsigned long)(st / 1000));
        else
            lv_snprintf(text, sizeof text, tr(STR_RADIO_TS_HZ), (unsigned long)st);
        v->text = text;
        break;
    }
    case B_KEY_MODE: v->text = mode_label(tuned_mode()); break;
    case B_FILTER:
    case B_KEY_FILTER:
        if (!radio.rx || filter_now() < 0) {
            v->text = bind == B_FILTER ? "" : "-";      /* the chip: hidden */
            v->enabled = false;
            break;
        }
        if (RADIO_MODE_FDV(radio.mode)) {     /* FreeDV: its mode, 700D / 700E / 1600 */
            v->text = radio_fdv_name(radio_fdv_mode());
            if (bind == B_FILTER)
                filter_chip_shifted(0);
            break;
        }
        if (ssb_rx_active(radio.mode, dsp_from_sd)) {
            /* DSB +-3 kHz, ISB 300 .. 3000 Hz each side: fixed, nothing
             * for the FILTER key to choose (ssb_rx.h) */
            v->text = ssb_rx_how() == SSBRX_DSB ? "6.0k" : "2x2.7k";
            v->enabled = bind == B_FILTER;
            if (bind == B_FILTER)
                filter_chip_shifted(0);
            break;
        }
        /* its width: "2.4k" (the chip draws a passband before it); with
         * PBT moved, the shift after it, "2.4k +150" (filter_chip_shifted) */
        if (bind == B_FILTER) {
            static char t[20];
            int shift = radio_pbt_ok(radio.mode) ? radio_pbt[radio.mode] : 0;

            filp_text(t, sizeof t, filter_width(radio.mode, filter_now()), shift);
            filter_chip_shifted(shift != 0);
            v->text = t;
            break;
        }
        v->text = bw_text(filter_width(radio.mode, filter_now()));
        break;
    case B_KEY_AGC: {
        static const uint16_t agc_names[3] = { STR_RADIO_FAST, STR_RADIO_MID, STR_RADIO_SLOW };

        v->text = radio.rx ? tr_id(agc_names[agc_now()]) : "-";
        v->enabled = radio.rx && radio_func_ok(RADIO_FUNC_AGC, radio.mode);
        break;
    }
    case B_KEY_NBNR: {                  /* the FUNC key: what is on */
        int n = 0;

        if (radio.rx && RADIO_MODE_DV(radio.mode)) {    /* the digital modes: CALL */
            v->text = call_ui_show() ? call_ui_show_name(call_ui_show()) : tr(STR_RADIO_OFF);
            v->enabled = true;
            break;
        }
        text[0] = 0;
        if (radio.nb && radio_func_ok(RADIO_FUNC_NB, radio.mode))
            n += lv_snprintf(text + n, sizeof text - n, tr(STR_RADIO_NB_2));
        if (radio.nr && radio_func_ok(RADIO_FUNC_NR, radio.mode))
            n += lv_snprintf(text + n, sizeof text - n, tr(STR_RADIO_NR_2));
        if (radio.notch && radio_func_ok(RADIO_FUNC_NOTCH, radio.mode))
            n += lv_snprintf(text + n, sizeof text - n, tr(STR_RADIO_AN));
        if (n)
            text[n - 1] = 0;
        v->text = n ? text : tr(STR_RADIO_OFF);
        v->enabled = radio.rx;
        break;
    }
    case B_KEY_SPAN: v->text = span_khz() ? span_text(span_khz()) : "-", v->enabled = radio.rx; break;
    case B_OTHER_VFO:                   /* "B 146.520": the one the radio is not on */
        text[0] = 0;
        if (vfos.hz && !cp_tune_channel())
            lv_snprintf(text, sizeof text, "%s %lu.%03lu", vfos.on_b ? "A" : "B", (unsigned long)(vfos.hz / 1000000),
                        (unsigned long)(vfos.hz % 1000000 / 1000));
        v->text = text;
        break;
    case B_KEY_VFO:  v->text = vfos.on_b ? "B" : "A", v->enabled = radio.rx; break;
    case B_RIT:                         /* "RIT +0.02", "dTX +0.02", both "R+dTX", kHz, as stock; empty when off */
        if (offset_on()) {
            int r = rit_now(), a = r < 0 ? -r : r;
            uint16_t f = !txfreq_dtx() ? STR_RADIO_RIT : !rit_on_now() ? STR_RADIO_DTX : STR_RADIO_RIT_DTX;

            if (split_place_text()[0])  /* beside DUP / SPLIT no room for the words: "d+0.02" (#269) */
                lv_snprintf(text, sizeof text, "%s%s%c%d.%02d", rit_on_now() ? "R" : "", txfreq_dtx() ? "d" : "",
                            r < 0 ? '-' : '+', a / 1000, a % 1000 / 10);
            else
                lv_snprintf(text, sizeof text, tr_id(f), r < 0 ? '-' : '+', a / 1000, a % 1000 / 10);
            v->text = text;
        }
        break;
    case B_KEY_SCOPE: {                 /* what it is now, or was just asked */
        int fix = radio_want_scope_fix >= 0 ? radio_want_scope_fix : radio.scope_fix;

        v->text = fix ? tr(STR_RADIO_FIX) : tr(STR_RADIO_CENTER);
        v->enabled = radio.rx;
        break;
    }
    case B_METER: {
        static struct ui_meter m;

        m = meter_now();
        v->ptr = &m;
        break;
    }
    case B_TX_ROW:   v->enabled = radio_tx.on != 0; break;     /* the meters in figures: transmitting */
    case B_M_PO: case B_M_SWR: case B_M_ID: case B_M_VD: case B_M_ALC: {
        struct ui_meter m = meter_now();

        if (bind == B_M_PO)
            v->text = milli_text(text, sizeof text, m.po_mw, 2, "W");
        else if (bind == B_M_ID)
            v->text = milli_text(text, sizeof text, m.id_ma, 2, "A");
        else if (bind == B_M_VD)
            v->text = milli_text(text, sizeof text, m.vd_mv, 1, "V");
        else if (bind == B_M_SWR && m.swr_x10 >= 999)
            v->text = ">9.9";                   /* total reflection */
        else if (bind == B_M_SWR && m.swr_x10 >= 0)
            lv_snprintf(text, sizeof text, "%d.%d", m.swr_x10 / 10, m.swr_x10 % 10), v->text = text;
        else if (bind == B_M_ALC && m.alc >= 0)
            lv_snprintf(text, sizeof text, "%d%%", m.alc), v->text = text;
        else
            v->text = "--";
        break;
    }
    default:         break;             /* other VFO: none, hidden */
    }
}

static void act(int action)
{
    if (action == A_SPAN) {
        if (ui_span_popup_is_open())    /* the key again: the popup closed */
            ui_popup_close();
        else
            next_span();
        radio_ui_update();              /* the key and the scope now, not at the next tenth */
    } else if (action == A_SPAN_PANEL) {
        open_span_popup();
    } else if (action == A_AGC) {
        next_agc();
        radio_ui_update();
    } else if (action == A_FUNC) {
        open_func_popup();
    } else if (action == A_SCOPE_MODE) {
        scope_mode_tapped();
        radio_ui_update();
    } else if (action == A_SCOPE_EXPD) {
        scope_toggle_expd();
        radio_ui_update();
    } else if (action == A_SCOPE_VIEW) {
        scope_next_view();
        radio_ui_update();
    } else if (action == A_FILTER) {
        open_filter_popup();
    } else {
        open_mode_popup();
    }
}

static const struct ui_layout_app app = {
    binds, B_COUNT, actions, A_COUNT, get, act,
};


/* what the layout does not show by "bind": the scope's touch, the
 * frequency's */
static void setup_scope(void)
{
    lv_obj_t *f;

    ready_shown = -1;                   /* a new scope: its note again */
    freq_line = freq_zeros = freq_mark = 0;    /* the old screen's are gone */
    freq_line_red = false;
    filter_chip = ui_layout_find("filter_chip");   /* a new screen's: its shift shown again */
    chip_shifted = -1;
    if ((f = filter_chip)) {            /* a passband before the width */
        chip_font = lv_obj_get_style_text_font(f, 0);
        lv_obj_set_style_pad_left(f, 20, 0);
        lv_obj_add_event_cb(f, draw_filter_icon, LV_EVENT_DRAW_MAIN_END, 0);
    }
    if ((f = ui_layout_find("freq"))) {
        lv_obj_add_flag(f, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(f, on_freq, LV_EVENT_SHORT_CLICKED, 0);    /* not after a hold */
        lv_obj_add_event_cb(f, on_freq, LV_EVENT_LONG_PRESSED, 0);
    }
    if ((f = ui_layout_find("freq_line"))) {   /* the scope enlarged: the same */
        freq_line = f;
        freq_zeros = ui_text(lv_obj_get_parent(f), lv_obj_get_style_text_font(f, 0), 0x343E4E, "");
        freq_mark = ui_freq_mark_create(lv_obj_get_parent(f));
        lv_obj_add_flag(f, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(f, 6);
        lv_obj_add_event_cb(f, on_freq_line, LV_EVENT_SHORT_CLICKED, 0);
        lv_obj_add_event_cb(f, on_freq_line, LV_EVENT_LONG_PRESSED, 0);
    }
    if ((f = ui_layout_find("vfo"))) {
        lv_obj_add_flag(f, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(f, 8);
        lv_obj_add_event_cb(f, on_vfo, LV_EVENT_SHORT_CLICKED, 0);
    }
    needle_panel = ui_layout_find("needle");
    ui_meter_on_hold = needle_toggle;
    if (!(scope = ui_layout_find("scope")))
        return;
    ui_scope_on_mode_tap(scope, scope_mode_tapped);
    ui_scope_on_grid_tap(scope, scope_grid_tapped);
    ui_scope_on_view_tap(scope, scope_view_tapped);
    ui_scope_on_auto_tap(scope, scope_auto_tapped);
    ui_scope_on_spot_tap(scope, aid_spot_tapped);   /* a mode label (scope_spots) */
    span_shown = -1;                    /* its window: radio_ui_update */
    ft8_spots_n = -1;                   /* its labels (scope_spots) */
    scope_apply();                      /* its size and pictures, as last chosen */
    scope_show(scope_on);               /* as M.SCOPE / EXIT left it */
}

/* what the layout does not have: who is calling (call_ui.c) */
static void setup_call(void)
{
    call_ui_attach(screen);
}

/* the code plug channel the radio is on, over the scope's foot; none on
 * the VFO. And one to come back to after a start (cp_tune.h) */
static lv_obj_t *cp_sign;
static char cp_sign_text[64];

static void cp_poll(void)
{
    char t[sizeof cp_sign_text] = "";
    const struct sbx_cp_channel *c;
    unsigned was = (unsigned)cp_tune_homing();
    struct tx_guard_cp_ch g;

    if (cp_tune_home_poll() == CPT_HOME_LOST) {
        char n[160];

        lv_snprintf(n, sizeof n, tr(STR_CP_LOST), was);
        menu_ui_note_in(n, UI_AMBER);
    }
    c = cp_tune_channel();
    if (c && tx_guard_cp_on(&g))
        lv_snprintf(t, sizeof t, g.rx_only ? tr(STR_CP_ON_RX) : tr(STR_CP_ON_NAME), c->ch, c->name);
    if (!strcmp(t, cp_sign_text) && (cp_sign || !t[0]))
        return;
    lv_snprintf(cp_sign_text, sizeof cp_sign_text, "%s", t);
    if (cp_sign)
        lv_obj_delete(cp_sign);
    cp_sign = 0;
    if (!t[0])
        return;
    cp_sign = ui_text(screen, &ui_font_semi_14, UI_FG, t);
    lv_obj_set_style_bg_opa(cp_sign, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(cp_sign, ui_c(UI_PANEL), 0);
    lv_obj_set_style_border_width(cp_sign, 1, 0);
    lv_obj_set_style_border_color(cp_sign, ui_c(UI_EDGE), 0);
    lv_obj_set_style_radius(cp_sign, 4, 0);
    lv_obj_set_style_pad_hor(cp_sign, 6, 0);
    lv_obj_set_style_pad_ver(cp_sign, 1, 0);
    lv_obj_align(cp_sign, LV_ALIGN_BOTTOM_LEFT, 4, -36);        /* over the soft keys */
}

/* a few seconds of a message at the bottom of the screen */
void radio_ui_toast(const char *text)
{
    lv_obj_t *l = ui_text(lv_layer_top(), &ui_font_semi_14, UI_FG, text);

    lv_obj_set_width(l, LV_HOR_RES - 40);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l, ui_c(0x5A1814), 0);
    lv_obj_set_style_border_width(l, 1, 0);
    lv_obj_set_style_border_color(l, ui_c(UI_RED), 0);
    lv_obj_set_style_radius(l, 6, 0);
    lv_obj_set_style_pad_all(l, 6, 0);
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_delete_delayed(l, 8000);
}

/* ------------------------------------------------------------ public */

void radio_ui_create(void)
{
    char err[96];

    if (radio_ui_layout(0, err, sizeof err))
        LOGE("layout: built-in: %s", err);     /* a mistake in main.jsonc */
}

int radio_ui_layout(const char *text, char *result, int size)
{
    const char *name = text ? LAYOUT_FILE : "built-in";
    char err[80];
    lv_obj_t *scr = ui_layout_build(text ? text : ui_layout_default, &app, err, sizeof err);

    if (!scr) {
        format(result, size, "%s: %s; the layout shown stays", name, err);
        LOGW("layout: %s", result);
        radio_ui_toast(result);
        return -1;
    }
    if (screen) {
        if (lv_screen_active() == screen)
            lv_screen_load(scr);
        lv_obj_delete(screen);
        cp_sign = 0;                    /* went with it: cp_poll's again */
    }
    screen = scr;
    setup_scope();
    setup_call();
    radio_ui_update();
    format(result, size, "%s layout: ok", name);
    return 0;
}

void radio_ui_show(void)
{
    if (screen)
        lv_screen_load(screen);
}

int radio_ui_shown(void)
{
    return screen && lv_screen_active() == screen;
}

/* ------------------------------------------------------------ the physical keys
 *
 * One function a key, called when it goes down (MULTI with RIT on: when it
 * comes up, see radio_ui_input), with the main screen shown and no MENU or
 * history page open (those take their keys first). Each returns 1 when it
 * used the key. A key without its function yet says so (not_yet); its code
 * goes into its function here. */

static int not_yet(enum key k)
{
    char t[32];

    lv_snprintf(t, sizeof t, tr(STR_RADIO_NOT_YET), key_name(k));
    menu_ui_note(t);
    return 1;
}

/* a key that would transmit: locked until it exists and is bench-checked;
 * tx_guard makes the note (shown by main.c) and the log line */
static int no_transmit(const char *what)
{
    tx_guard_feature(what);
    LOGW("TX refused: %s %s", what, tx_guard_why_text(TXG_LOCKED));
    return 1;
}

/* -- the keys under the screen: MENU FUNCTION M.SCOPE QUICK EXIT */
static int key_menu(void)               /* the MENU screen (menu_ui.h) */
{
    menu_ui_open();
    return 1;
}

static int key_function(void)           /* the FUNC popup, or closed */
{
    if (ui_popup_is_open())
        ui_popup_close();
    else
        open_func_popup();
    return 1;
}

static int key_mscope(void)             /* the scope on / off */
{
    scope_show(!scope_on);
    return 1;
}

static int key_quick(void)              /* the QUICK MENU */
{
    menu_ui_quick();
    return 1;
}

static int key_exit(void)               /* a popup closed; none open: the scope goes, as stock */
{
    if (ui_popup_is_open())
        ui_popup_close();
    else
        scope_show(0);
    return 1;
}

/* -- the keys beside the screen and on top */
static int key_auto_tune(void) { return no_transmit(tr(STR_RADIO_AUTO_TUNE)); }        /* an external tuner's tuning */
/* XFC, as stock: while held, the receiver on the transmit frequency
 * (dTX, SPLIT; radio.c xfc_poll) and, with SPLIT on, the MAIN dial moves
 * SPLIT's frequency; let go, back. Receive only. */
static int xfc_held;

static void key_xfc(int down)
{
    xfc_held = down != 0;
    radio_want_xfc = xfc_held;
    if (!down)
        txfreq_keep();                  /* SPLIT's frequency as the dial left it */
}

/* XFC held with SPLIT on: SPLIT's frequency @cycles steps on, in this band
 * (txfreq_plan refuses another band at the key-up; here it just stops) */
static void split_by(int cycles)
{
    int mode = tuned_mode();
    uint32_t hz = txfreq_split_hz();
    int64_t to;

    if (!cycles || !hz)
        return;
    to = step_from(hz, cycles, mode, 0);
    if (to <= 0 || to > TXF_SPLIT_HZ_MAX)
        return;
    txfreq_set_split_hz((uint32_t)to);
}
/* VOX on / off (#118, drivers/vox.h): ON only with Transmit ON, in SSB,
 * AM or FM with no data page sending (tx_guard_vox_mode); "VOX" on the
 * status bar while ON. OFF at every start; radio.c turns it OFF after any
 * cut or refusal, and radio_ui_update says why */
static int key_vox(void)
{
    char t[64];
    int why = vox_set_on(!vox_on(), tx_guard_enabled(), tx_guard_vox_mode(radio.mode, radio_tx_digital));

    if (why) {
        lv_snprintf(t, sizeof t, tr(STR_RADIO_VOX_REFUSED), tx_guard_why_text(why));
        menu_ui_note_in(t, UI_RED);
        LOGW("VOX refused: %s", tx_guard_why_text(why));
    } else {
        menu_ui_note(vox_on() ? tr(STR_RADIO_VOX_ON) : tr(STR_RADIO_VOX_OFF));
        LOGW("VOX %s (the VOX key)", vox_on() ? "ON" : "OFF");
    }
    return 1;
}
/* SPEECH: stock's speaks the frequency and mode; ours is instant replay
 * (replay.h): let go within 1 s it plays the last seconds heard, or stops
 * them; held 1 s it saves them to the card (radio_ui_update). Its notes
 * show as they come (radio_ui_update). */
static void key_speech(int down)
{
    if (down) {
        speech_down = xTaskGetTickCount();
        speech_held = 1;
        return;
    }
    if (!speech_held)                   /* the hold saved: nothing more */
        return;
    speech_held = 0;
    if (replay_playing())
        replay_stop();
    else
        replay_play();
}
static int key_call(void) { return not_yet(KEY_CALL); }         /* the call channel */
static int key_mpad(void)               /* the MPAD page: its memos, WRITE */
{
    menu_ui_show(P_MPAD);
    return 1;
}

static int key_scan(void)               /* the SCAN page, as stock */
{
    menu_ui_show(P_SCAN);
    return 1;
}

/* RIT/dTX: let go within 1 s, RIT on / off; held 1 s, dTX on / off
 * (radio_ui_update), saved; a note says which */
static void key_rit(int down)
{
    if (down) {
        rit_down = xTaskGetTickCount();
        rit_held = 1;
        return;
    }
    if (!rit_held)                      /* the hold switched dTX: nothing more */
        return;
    rit_held = 0;
    radio_want_rit_on = !rit_on_now();
    radio_ui_update();
}

/* -- the knobs, pushed */
/* @mode's PBT into the settings (kept per mode, settings.h pbt) */
static void pbt_keep(int mode)
{
    struct settings s;

    if (mode < 0 || mode >= (int)(sizeof s.pbt / sizeof s.pbt[0]))
        return;
    settings_get(&s);
    s.pbt[mode] = (int8_t)(radio_pbt[mode] / PASSBAND_SHIFT_STEP);
    settings_set(&s);                   /* to the card SETTINGS_SAVE_DELAY_MS after the last click */
}

/* PBT pushed: a passband moved with the dial back to the centre
 * (radio_pbt); with none moved, or in a mode without it (FM, DV), the
 * needle meter on or off (Bruce, 2026-12-28) */
static int key_pbt_push(void)
{
    int mode = radio.mode;

    if (!radio.rx || mode < 0 || mode >= RADIO_MODES || !radio_pbt_ok(mode) || !radio_pbt[mode]) {
        if (!needle_panel)
            return not_yet(KEY_PBT_PUSH);       /* a card's layout without the needle */
        needle_toggle();
        return 1;
    }
    radio_pbt[mode] = 0;
    radio_want_passband = 1;
    pbt_keep(mode);
    return 1;
}

/* the PBT dial: the passband moved PASSBAND_SHIFT_STEP a click (two counts,
 * as the AF knob's: 10 clicks gave 31 % [HW, 2026-12-27]), shown by the scope's passband lane */
static void pbt_turn(int value)
{
    static int counts;
    int mode = radio.mode;

    if (!radio.rx || mode < 0 || mode >= RADIO_MODES || !radio_pbt_ok(mode))
        return;
    counts += value;
    if (counts / 2) {
        radio_pbt[mode] = passband_shift_step(radio_pbt[mode], counts / 2);
        radio_want_passband = 1;
        pbt_keep(mode);
    }
    counts %= 2;
}

static int key_multi_push(void)         /* the MULTI column; a second push closes it */
{
    if (ui_multi_popup_is_open())
        ui_multi_popup_push();
    else
        open_multi_popup();
    return 1;
}

static int key_af_push(void)            /* RF GAIN / SQL on the knob */
{
    knob_push();
    return 1;
}

/* -- the microphone's */
static int key_mic_up(void)             /* a step up, as a detent of the MAIN dial */
{
    tune_by(1);
    return 1;
}

static int key_mic_dn(void)
{
    tune_by(-1);
    return 1;
}

/* VFO / memory: a quick toggle (vm_core.h). On the VFO it saves the VFO
 * and recalls a memory (the one it last recalled if it still holds a
 * channel, else the lowest non-empty one); on a memory it puts the VFO
 * back, each with its shift, tone and width (mem_extra.h). Receive side
 * only (radio_request; never keys). The MEMORY page is the way to pick a
 * particular channel. */
static struct vm vm_state = { 0, -1, 0, 0 };
static struct mem_extra_vfo vm_vfo;

static int on_memory(void)
{
    return vm_state.on_mem;
}

static int memory_now(void)
{
    return vm_state.ch;
}

static int key_mic_vm(void)
{
    struct mem_ch c;
    struct vm_act a;
    char t[40];
    int ch, ok = 0, r;
    const struct vm was = vm_state;

    if (!vm_state.on_mem) {             /* going to a memory: choose one */
        ch = vm_state.ch;
        if (ch < 0 || ch >= MEM_N || !memory_get(ch, &c))
            for (ch = 0; ch < MEM_N; ch++)
                if (memory_get(ch, &c))
                    break;
        ok = ch >= 0 && ch < MEM_N && memory_get(ch, &c) &&
             radio_can_tune(c.hz) && radio_mode_ok(c.mode, c.hz);
    } else {
        ch = -1;
    }
    r = vm_toggle(&vm_state, radio.hz, radio.mode, ok, ok ? c.hz : 0,
                  ok ? c.mode : 0, ok ? ch : -1, &a);
    if (r == VM_NONE) {
        menu_ui_note(tr(STR_RADIO_VM_NONE));
        return 1;
    }
    if (radio_tx.on || not_now(cp_tune_leave(a.hz, a.mode))) {  /* never while sending; off a code plug channel first */
        if (radio_tx.on)
            menu_ui_note(tr(STR_CP_TRANSMITTING));
        vm_state = was;
        return 1;
    }
    if (r == VM_TO_MEM)
        mem_extra_vfo_save(&vm_vfo, &c);
    radio_request(a.hz, a.mode);
    radio_cp_hand = 1;
    if (r == VM_TO_MEM) {
        lv_snprintf(t, sizeof t, tr(STR_RADIO_VM_MEM), a.ch + 1);
        menu_ui_note(mem_extra_apply(&c) ? tr(STR_MEM_SHIFT_NOT_SET) : t);
    } else {
        mem_extra_vfo_back(&vm_vfo);
        menu_ui_note(tr(STR_RADIO_VM_VFO));
    }
    return 1;
}
static int key_mic_4(void) { return not_yet(KEY_MIC_4); }       /* the fourth level (HM-243: none) */

static int (*const key_fn[KEY_COUNT])(void) = {
    [KEY_MENU] = key_menu,         [KEY_FUNCTION] = key_function, [KEY_MSCOPE] = key_mscope,
    [KEY_QUICK] = key_quick,       [KEY_EXIT] = key_exit,         [KEY_AUTO_TUNE] = key_auto_tune,
    [KEY_VOX] = key_vox,
    [KEY_CALL] = key_call,         [KEY_MPAD] = key_mpad,
    [KEY_SCAN] = key_scan,         [KEY_PBT_PUSH] = key_pbt_push, [KEY_MULTI_PUSH] = key_multi_push,
    [KEY_AF_PUSH] = key_af_push,   [KEY_MIC_UP] = key_mic_up,     [KEY_MIC_DN] = key_mic_dn,
    [KEY_MIC_VM] = key_mic_vm,     [KEY_MIC_4] = key_mic_4,
};

static int on_key(enum key k)
{
    return k > KEY_NONE && k < KEY_COUNT && key_fn[k] ? key_fn[k]() : 0;
}

int radio_ui_input(const struct input_event *e)
{
    static int counts;                  /* main dial counts short of a cycle */

    if (!radio_ui_shown())
        return 0;
    /* SET > Function > Emergency Key: its key's presses go to the quick
     * press detector, on every page (emg_ui.h); OFF, the key as ever */
    if (emg_ui_key(e))
        return 1;
    /* EXIT stops a replay playing first, wherever it is pressed */
    if (e->type == INPUT_KEY && e->id == KEY_EXIT && e->value && replay_playing()) {
        replay_stop();
        return 1;
    }
    if (call_alert_input(e))            /* CALLS TO YOU, over any page */
        return 1;
    if (menu_ui_input(e))               /* a MENU / SET / QUICK page open: its keys */
        return 1;
    if (call_ui_input(e))               /* a history page open: the dial and EXIT are its */
        return 1;
    /* a scan running: any key but the AF knob's push (SQL), or the MAIN
     * dial, stops it where it is */
    if (scan_ui_running() && scan_stopped_by(e->type, e->id, e->value)) {
        scan_ui_stop();
        return 1;
    }
    switch (e->type) {
    case INPUT_DIAL:
        if (e->id == DIAL_MAIN) {
            counts += e->value;
            if (xfc_held && txfreq_split())
                split_by(counts / 4);   /* XFC held in SPLIT: the TX frequency, as stock */
            else
                tune_by(counts / 4);
            counts %= 4;
        } else if (e->id == DIAL_AF) {
            knob_turn(e->value);
        } else if (e->id == DIAL_PBT) {
            pbt_turn(e->value);         /* PBT: the passband moved */
        } else if (e->id == DIAL_MULTI && ui_span_popup_is_open()) {
            ui_span_popup_turn(e->value);       /* the SPAN popup's width */
        } else if (e->id == DIAL_MULTI && scope_adj && scope_on && !ui_multi_popup_is_open()) {
            scope_scale_turn(e->value); /* the scope's REF or grid, picked in its header */
        } else if (e->id == DIAL_MULTI && offset_on() && !ui_multi_popup_is_open()) {
            rit_by(e->value);           /* RIT or dTX on: the knob is their offset's, as stock */
        } else if (e->id == DIAL_MULTI) {
            ui_multi_popup_turn(e->value);      /* closed: nothing, as stock */
        } else {
            return 0;
        }
        return 1;
    case INPUT_KEY:
        if (e->id == KEY_SPEECH) {      /* down and up both: held, it saves */
            key_speech(e->value);
            return 1;
        }
        if (e->id == KEY_RIT) {         /* down and up both: held, dTX */
            key_rit(e->value);
            return 1;
        }
        if (e->id == KEY_XFC) {         /* down and up both: listening while held */
            key_xfc(e->value);
            return 1;
        }
        if (e->id == KEY_MULTI_PUSH && ui_span_popup_is_open()) {
            if (e->value)
                ui_span_popup_push();   /* the width: 1-2-5 or fine */
            return 1;
        }
        /* MULTI held 1 s (radio_ui_update, while it is held): with RIT or
         * dTX on it clears their offset (stock's CLR), else it opens MENU;
         * shorter, on release, as below */
        if (e->id == KEY_MULTI_PUSH && !ui_multi_popup_is_open()) {
            if (e->value) {
                multi_down = xTaskGetTickCount();
                multi_held = 1;
                return 1;
            }
            if (!multi_held)            /* the hold did its part, or the push closed the popup */
                return 1;
            multi_held = 0;
        } else if (!e->value) {         /* act on the key going down */
            return 0;
        }
        return on_key((enum key)e->id);
    default:
        return 0;
    }
}

/* made-up scope data: noise and a few stations, moving a little */
static void demo_line(uint32_t centre)
{
    static uint8_t line[240];
    static uint32_t seed = 1;
    static unsigned t;
    static const struct { int at, width, level; } st[] = {
        { 40, 10, 150 }, { 96, 14, 120 }, { 120, 16, 210 }, { 168, 12, 170 }, { 214, 9, 90 },
    };

    t++;
    for (int i = 0; i < 240; i++) {
        int v;

        seed = seed * 1103515245 + 12345;
        v = 40 + (seed >> 16 & 31);
        for (unsigned k = 0; k < sizeof st / sizeof st[0]; k++) {
            int d = i - st[k].at, w = st[k].width;

            if (d > -w && d < w) {
                int lvl = st[k].level - (int)((t * 7 + k * 40) % 60);

                v += lvl * (w * w - d * d) / (w * w);
            }
        }
        line[i] = v > 255 ? 255 : v;
    }
    ui_scope_push(scope, line, 240);
}

/* The FT8 / FT4 decodes on the scope (ft8_view.h, ft8_marks): the calls
 * heard in the last two slots on this very dial (one of the FT8 page's
 * TUNE frequencies, USB), each at its RF, dial + its audio; CQs green,
 * those with our call red, the rest cyan. Worked out again with each new
 * decode and each second (they age out). The decodes come from the FT8
 * page's receiver, which runs only while that page is open (or FT8 in
 * background): after it closes they show until they age. Into @out (at
 * most @max), how many. */
#define FT8_SPOT_LINES 32               /* the newest decodes looked at */

static int ft8_spots(struct ft8_mark *out, int max)
{
    struct ft8_line l[FT8_SPOT_LINES];
    struct settings set;
    char me[sizeof set.ft8_call];
    uint32_t seq = ft8_rx_seq(), dial = radio_want_hz ? radio_want_hz : radio.hz;
    int n = 0;

    while (n < FT8_SPOT_LINES && seq > (uint32_t)n && !ft8_rx_line(seq - 1 - (uint32_t)n, &l[n]))
        n++;
    settings_get(&set);
    memcpy(me, set.ft8_call, sizeof me);
    me[sizeof me - 1] = 0;
    return ft8_marks(l, n, radio.mode == RADIO_USB, dial, ft8_rx_utc_ms(), me, out, max);
}

/* ---- the mode labels (SET > Function > Mode Labels on Scope, autoid.h):
 * the mode detector (autoid_rx.c) runs while the scope is in sight and the
 * receivers' work area is free; each answer for a signal in the passband
 * becomes a label at its RF, amber, dimmed after AUTOID_FADE_MS, gone
 * after AUTOID_GONE_MS. A touch on one opens its page (autoid_open). */
#define AID_COLOUR      UI_AMBER
#define AID_COLOUR_FADE 0x9C7434        /* amber dimmed */
#define AID_RANK        4000            /* over FT8's calls where they collide (ft8_label_rank < 4000) */
#define AID_RANK_FADE   500             /* ... dimmed: under the CQs */
#define AID_NOTE_RANK   (-1000)         /* "Labels paused": under everything */

static struct autoid_marks aid;
static volatile int aid_touched;        /* a label touched: its slot + 1, for the next update */
static char aid_busy[32];               /* the scope's note while paused, "" none */

static uint32_t aid_now(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void aid_spot_tapped(int tap)
{
    aid_touched = tap;                  /* acted on in radio_ui_update, not in LVGL's handler */
}

/* what the detector should do now; its new answers as labels */
static void aid_poll(void)
{
    static uint32_t seq_seen;
    struct settings set;
    struct autoid_in in;
    struct ft8_rx_status fs;
    struct autoid_rx_status st;
    int run;

    settings_get(&set);
    ft8_rx_status(&fs);
    in.setting = set.scope_labels;
    in.scope_shown = scope && scope_on && !demo && radio.rx && !menu_ui_is_open();
    in.radio_mode = radio.mode;
    in.ft8_on = fs.state != FT8_RX_OFF;
    in.wspr_on = wspr_rx_wanted();
    in.owner = sbx_rxmode_owner();
    run = autoid_run(&in);
    autoid_rx_want(run);
    autoid_busy_text(&in, aid_busy, sizeof aid_busy);
    if (run == AID_OFF || run == AID_MODE)
        autoid_clear(&aid);
    autoid_rx_status(&st);
    if (st.seq != seq_seen) {
        seq_seen = st.seq;
        if (run != AID_OFF && autoid_mode_ok(st.mode)) {
            int label = autoid_label(st.code, st.mode == RADIO_USB, st.dial_hz);
            int width = label == AID_RTTY || label == AID_AFSK ? st.shift_hz : 0;

            if (label != AID_NONE &&
                autoid_in_passband(&st.side, st.freq_hz, st.freq_hz + width, st.pb_lo, st.pb_hi))
                autoid_put(&aid, label, &st.side, st.dial_hz, st.freq_hz, st.shift_hz, aid_now());
        }
    }
    autoid_expire(&aid, aid_now());
}

/* HELL's ink tone in the settings, where HELL.BIN reads it at its start;
 * @hz: set to it first (in the page's range, on its step), 0 only read */
static int hell_tone_kept(int hz)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    if (hz) {
        d.hell.tone = hell_tone(hz);
        dig_cfg_store(&d);
    }
    return d.hell.tone;
}

/* RTTY's and PSK's, for RTTY.BIN and PSK.BIN: the tones of the signal, the
 * rest of the page's choices as saved */
static void rtty_kept(int mark_hz, int shift_hz, int reverse)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    for (int i = 0; i < DIG_SHIFTS; i++)
        if (dig_shift_hz[i] == shift_hz)
            d.rtty.shift_i = i;
    d.rtty.mark = mark_hz;
    d.rtty.rev = reverse != 0;
    dig_cfg_store(&d);
}

static void psk_kept(int hz, int psk63)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.psk.hz = hz < DIG_CFG_PSK_LO ? DIG_CFG_PSK_LO : hz > DIG_CFG_PSK_HI ? DIG_CFG_PSK_HI : hz;
    d.psk.mode = psk63 != 0;
    dig_cfg_store(&d);
}

/* a label touched: its page, set to the signal (autoid_open). Receive
 * pages only; the dial moves only when the signal is outside the page's
 * tone range. */
static void aid_open_page(int slot)
{
    struct autoid_side side;
    struct autoid_open o;
    const struct autoid_mark *m;

    if (slot < 0 || slot >= AUTOID_MARKS || (m = &aid.m[slot])->label == AID_NONE)
        return;
    if (!radio_rx_side(&side.carrier, &side.lower, &side.bfo))
        return;
    autoid_open(m, radio.mode, rx_hz(), &side, cw_ui_pitch(), hell_tone_kept(0), &o);
    LOGI("mode label %d touched: page %s, tone %d, shift %d%s, dial moved %ld Hz", m->label, menu_nav_name(o.page),
         o.tone_hz, o.shift_hz, o.reverse ? " (reverse)" : "", (long)o.move_hz);
    if (o.page == P_NONE) {
        if (o.note[0])
            menu_ui_note(o.note);       /* a label with no page (AUTOID_NO_DECODER) */
        return;
    }
    if (o.move_hz)
        radio_request((uint32_t)((int64_t)tuned() + o.move_hz), -1);
    switch (o.page) {
    case P_CW: cw_ui_tune(o.tone_hz); break;
    case P_RTTY: rtty_kept(o.tone_hz, o.shift_hz, o.reverse); break;
    case P_PSK: psk_kept(o.tone_hz, o.psk63); break;
    case P_HELL: hell_tone_kept(o.tone_hz); break;
    case P_FT8: ft8_rx_set_ft4(o.ft4); break;
    default: break;
    }
    menu_ui_show(o.page);
    if (o.note[0])
        menu_ui_note(o.note);
}

/* what the scope labels: FT8's calls, the mode labels, the note while
 * they are paused; given to the scope when that changes (each new decode
 * and each second, as the labels age) */
#define SPOT_TEXT 20

static void scope_spots(void)
{
    static TickType_t at;
    static uint32_t seq_seen;
    static struct { uint32_t hz, colour; int rank, tap; char text[SPOT_TEXT]; } shown[UI_SCOPE_SPOTS];
    static char text[UI_SCOPE_SPOTS][SPOT_TEXT];
    struct ft8_mark m[UI_SCOPE_SPOTS];
    struct ui_spot sp[UI_SCOPE_SPOTS];
    uint32_t seq = ft8_rx_seq(), now = aid_now();
    int k, n, same, ft8_seen = 0;

    if (aid_touched) {
        int t = aid_touched;

        aid_touched = 0;
        aid_open_page(t - 1);
    }
    if (seq == seq_seen && xTaskGetTickCount() - at < pdMS_TO_TICKS(200) && ft8_spots_n >= 0)
        return;
    seq_seen = seq;
    at = xTaskGetTickCount();
    aid_poll();
    k = ft8_spots(m, UI_SCOPE_SPOTS);
    for (n = 0; n < k; n++) {
        lv_snprintf(text[n], SPOT_TEXT, "%s", m[n].call);
        sp[n].hz = m[n].hz;
        sp[n].colour = m[n].kind == FT8_ME ? UI_RED : m[n].kind == FT8_CQ ? UI_GREEN : UI_CYAN;
        sp[n].rank = m[n].rank;
        sp[n].tap = 0;
        ft8_seen = 1;
    }
    for (int i = 0; i < AUTOID_MARKS && n < UI_SCOPE_SPOTS; i++) {
        const struct autoid_mark *a = &aid.m[i];
        int age = autoid_age(a, now);

        /* FT8's own calls there: no "FT8" over them */
        if (age == AID_AGE_GONE || (ft8_seen && (a->label == AID_FT8 || a->label == AID_FT4Q)))
            continue;
        autoid_text(a->label, a->shift_hz, text[n], SPOT_TEXT);
        sp[n].hz = a->rf_hz;
        sp[n].colour = age == AID_AGE_FRESH ? AID_COLOUR : AID_COLOUR_FADE;
        sp[n].rank = age == AID_AGE_FRESH ? AID_RANK : AID_RANK_FADE;
        sp[n].tap = i + 1;
        n++;
    }
    if (aid_busy[0] && n < UI_SCOPE_SPOTS) {
        lv_snprintf(text[n], SPOT_TEXT, "%s", aid_busy);
        sp[n].hz = rx_hz();
        sp[n].colour = UI_DIM;
        sp[n].rank = AID_NOTE_RANK;
        sp[n].tap = 0;
        n++;
    }
    same = n == ft8_spots_n;
    for (int i = 0; i < n; i++) {
        sp[i].text = text[i];
        same = same && sp[i].hz == shown[i].hz && sp[i].colour == shown[i].colour && sp[i].rank == shown[i].rank &&
               sp[i].tap == shown[i].tap && !strcmp(text[i], shown[i].text);
    }
    if (same)
        return;
    for (int i = 0; i < n; i++) {
        shown[i].hz = sp[i].hz;
        shown[i].colour = sp[i].colour;
        shown[i].rank = sp[i].rank;
        shown[i].tap = sp[i].tap;
        memcpy(shown[i].text, text[i], SPOT_TEXT);
    }
    ft8_spots_n = n;
    ui_scope_set_spots(scope, sp, n);
}

void radio_ui_update(void)
{
    static struct scan_draw text_draw, scope_draw;
    uint32_t hz = tuned();
    int hopping, draw;                  /* a scan's channels are not all drawn (scan_look.h); the scope, now */

    {                                   /* another station: RDS starts again */
        static uint32_t rds_hz;

        if (radio.hz != rds_hz) {
            rds_hz = radio.hz;
            rds_clear();
        }
    }
    func_tone_poll();
    /* the scope's size as the settings say, like the panels round it
     * (B_SCOPE_NORMAL / B_SCOPE_EXPD): set once at start-up only, it kept
     * the normal size when the settings came in after it, and the
     * enlarged view had a gap over the scope until EXPD was pressed twice
     * [HW]. Nothing happens while it is right (ui_scope_set_view). */
    scope_apply();

    if (!screen)
        return;
    scan_ui_poll();                     /* a scan running: on to its next channel */
    {                                   /* a transmission refused: who we are not set, or the band */
        static unsigned refusals;

        if (radio_tx_refusals != refusals) {
            char t[96];                 /* DR's reasons, and Japanese, need more than 48 */

            refusals = radio_tx_refusals;
            if (radio_tx_refused_band || dr_ui_is_tx_text((const char *)radio_tx_refused))
                lv_snprintf(t, sizeof t, "%s", (const char *)radio_tx_refused);
            else
                lv_snprintf(t, sizeof t, tr(STR_RADIO_NO_SET_DV_MY), (const char *)radio_tx_refused);
            menu_ui_note_in(t, radio_tx_refused_band ? UI_RED : UI_CYAN);
        }
    }
    cp_poll();                          /* the code plug channel the radio is on */
    {                                   /* VOX turned itself OFF (radio.c: a cut, a refusal,
                                           Transmit OFF, no level from the DSP): why */
        static int vox_was;
        int v = vox_on();

        if (vox_was && !v && vox_why()[0]) {
            char t[64];

            lv_snprintf(t, sizeof t, tr(STR_RADIO_VOX_OFF_WHY), vox_why());
            menu_ui_note_in(t, UI_AMBER);
        }
        vox_was = v;
    }
    tx_warning();
    battery_notes();
    if (ui_span_popup_is_open()) {      /* the span and edges as they are now */
        struct ui_span_view v = span_view();

        ui_span_popup_refresh(&v);
    }
    if (menu_ui_is_open())
        multi_held = 0;                 /* a page came over it: the knob is the page's */
    if (multi_held && xTaskGetTickCount() - multi_down >= pdMS_TO_TICKS(1000)) {
        multi_held = 0;
        if (offset_on())
            radio_want_rit = 0;         /* CLR: the RIT/dTX offset to 0 */
        else
            menu_ui_open_multi();
    }
    if (rit_held && xTaskGetTickCount() - rit_down >= pdMS_TO_TICKS(1000)) {
        rit_held = 0;                   /* held: dTX on / off, saved */
        if (!not_now(cp_tune_stay())) {
            txfreq_set_dtx(!txfreq_dtx());
            txfreq_keep();
            LOGI("dTX %s (RIT/dTX held)", txfreq_dtx() ? "on" : "off");
        }
    }
    if (speech_held && xTaskGetTickCount() - speech_down >= pdMS_TO_TICKS(1000)) {
        speech_held = 0;                /* held: the replay saved */
        replay_save();
    }
    {
        struct replay_status rp;

        replay_status(&rp);
        if (rp.note_seq != replay_seq) {
            char t[sizeof rp.note + 1];  /* "Replay: x" as "Replay:\nx", like the others */
            static const char head[] = "Replay: ";
            int k = 0;

            while (head[k] && rp.note[k] == head[k])
                k++;
            replay_seq = rp.note_seq;
            if (!head[k])
                lv_snprintf(t, sizeof t, "Replay:\n%s", rp.note + k);
            else
                lv_snprintf(t, sizeof t, "%s", rp.note);
            menu_ui_note(t);
        }
    }
    hopping = scan_ui_hopping();
    if (scan_draw_due(&text_draw, hopping, lv_tick_get(), SCAN_TEXT_MS))
        ui_layout_update();
    rds_place();
    /* until the receiver is set up, the scope says how the DSP's start-up
     * goes: the step under way, or the one that failed */
    if (scope && !demo && (radio.rx != ready_shown ||
                           (!radio.rx && dsp_status.seq != dsp_seq_shown))) {
        char note[72];

        lv_strlcpy(note, tr(STR_RADIO_DSP_STARTING), sizeof note);
        ready_shown = radio.rx;
        dsp_seq_shown = dsp_status.seq;
        for (int i = 0; i < DSP_LINES; i++)
            if (dsp_status.state[i] == DSP_BAD)
                format(note, sizeof note, tr(STR_RADIO_DSP), dsp_status.line[i]);
        ui_scope_clear(scope, radio.rx ? 0 : note);
    }
    /* the saved view and size: the settings are read from the card (the
     * remote task) after the screen was built, so apply them here, not
     * only at setup_scope(); no change, nothing happens */
    {   /* cross-band split's TRACK: SPLIT's frequency along with the dial, kept once it rests */
        static uint32_t was, moved_at;
        static int moved;
        uint32_t hz = tuned();

        if (was && hz != was && txfreq_track(was, hz)) {
            moved = 1;
            moved_at = lv_tick_get();
        }
        was = hz;
        xvert_run_dial(hz);             /* a transverter on: its transmit frequency and limits along */
        if (moved && lv_tick_elaps(moved_at) > 2000) {
            moved = 0;
            txfreq_keep();
        }
    }
    scope_apply();
    /* a new span: its label, and the waterfall cleared (its lines were
     * another width) */
    /* the window: in CENTER on the station; in FIX where radio.c puts it
     * (radio_scope_centre). A new span, mode or FIX window clears the
     * waterfall: its lines were of another window. */
    draw = scan_draw_due(&scope_draw, hopping, lv_tick_get(), SCAN_DRAW_MS);
    if (scope && draw) {
        static uint32_t centre_shown;
        static int fix_shown = -1;
        int khz = span_khz() ? span_khz() : 1000, fix = radio.scope_fix;
        uint32_t rx = rx_hz();          /* the marker and the window: the receiver's (RIT) */
        uint32_t centre = radio_scope_centre(rx);   /* CENTER: rx, unless pushed in */

        if (khz != span_shown || fix != fix_shown || (fix && centre != centre_shown)) {
            if (span_shown > 0 && !demo && radio.rx)
                ui_scope_clear(scope, 0);
            span_shown = khz;
            fix_shown = fix;
            centre_shown = centre;
        }
        ui_scope_set_span(scope, centre, (uint32_t)khz * 1000, fix);
        ui_scope_set_tuning(scope, rx);
        ui_scope_set_tx(scope, txfreq_split() ? txfreq_split_hz() : 0);
        /* the receive passband, for the 3D view's lane and its flag */
        {
            int lo, hi, f = filter_now();
            char name[8] = "";

            if (demo || !radio_rx_passband(&lo, &hi))
                lo = hi = 0;
            else if (f >= 0)
                lv_snprintf(name, sizeof name, tr(STR_RADIO_FIL), f + 1);
            ui_scope_set_passband(scope, lo, hi, name);
        }
    }
    /* each new sweep: the spectrum, and a waterfall line */
    if (scope && !demo && radio.rx && draw) {
        static uint32_t seen;
        uint32_t n = scope_sweeps;

        if (n != seen) {
            seen = n;
            ui_scope_push(scope, scope_line(), SCOPE_BINS);
        }
    }
    if (scope && !demo)
        scope_spots();                  /* FT8's calls, the mode labels */
    else
        aid_poll();                     /* no scope to label: the detector told so */
    if (scope && demo) {
        const struct ui_spot spots[] = {
            { 0, "DEMO", UI_AMBER, 0, 0 },
        };
        struct ui_spot sp = spots[0];

        sp.hz = hz;
        ui_scope_set_spots(scope, &sp, 1);
        ft8_spots_n = -1;               /* the decodes given again after it */
        demo_line(hz);
    }
    if (ui_multi_popup_is_open()) {
        multi_values();
        ui_multi_popup_refresh();
    }
    menu_ui_update(RADIO_MODE_DV(radio.mode));
    call_ui_update(rx_hz(), radio.rx && (RADIO_MODE_DV(radio.mode) || RADIO_MODE_FDV(radio.mode)),
                   radio.rx && radio.smeter >= 0 ? radio_smeter_db(radio.smeter) : -128);
#ifdef SBX_FREEDV
    call_ui_fdv(radio.rx && RADIO_MODE_FDV(radio.mode));
#endif
    call_alert_update(rx_hz());         /* somebody called us: the note, the beep, the mark */
    pic_alert_update(screen);           /* a D-STAR picture coming in: small, the beep, the mark */
    pic_ui_strip();                     /* one going out, its page left: how much, STOP */
    tx_box_update();                    /* the SWR trip: why, RESET */
}

void radio_ui_demo(int on)
{
    if (on == demo)
        return;
    demo = on;
    if (!on && scope) {
        ui_scope_set_spots(scope, 0, 0);
        ui_scope_clear(scope, 0);
        ready_shown = -1;               /* the start-up note, if it is still on */
    }
}
