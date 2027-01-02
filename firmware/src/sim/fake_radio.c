/* The screen simulator's radio (docs/SIMULATOR.md): what drivers/radio.c
 * and the DSP give the screen, made up. radio.h's requests are done at
 * once, as radio_poll() does them, without a DSP: the frequency, mode,
 * filter, AGC, the scope's span and window. The band scope shows a noise
 * floor and some stations at fixed frequencies (STATIONS below), so it
 * moves with the dial; the S-meter reads the one the receiver is on.
 * Nothing is sent and nothing transmits. */
#include <math.h>
#include <stdlib.h>
#include "FreeRTOS.h"
#include "call_rx.h"
#include "dsp.h"
#include "filpreset.h"
#include "gps.h"
#include "passband.h"
#include "power.h"
#include "play_tx.h"
#include "radio.h"
#include "tx_guard.h"
#include "ssb_rx.h"
#include "radio_ui.h"
#include "scope_rx.h"
#include "settings.h"
#include "voice_radio.h"
#include "sim.h"

struct radio_state radio = { .band = -1, .mode = RADIO_WFM, .smeter = -1 };
struct radio_tx_state radio_tx;
volatile int radio_tx_away;

volatile uint32_t radio_want_hz;
volatile int radio_want_mode = -1;
volatile unsigned radio_want_seq;
volatile int radio_want_volume = -1;
volatile int radio_want_bt_volume = -1;
volatile int radio_want_rf_gain = -1;
volatile int radio_want_scope_khz = -1;
volatile uint32_t radio_want_scope_lo, radio_want_scope_hi;
volatile int radio_want_scope_fix = -1;
volatile int radio_want_rit_on = -1;
volatile int radio_want_xfc;
volatile int radio_want_rit = RADIO_RIT_NONE;
volatile int radio_want_filter = -1, radio_filter_before = -1;
volatile int radio_want_agc = -1;
volatile int radio_want_preamp = -1;
volatile int radio_want_nb = -1, radio_want_nr = -1, radio_want_notch = -1;
volatile int radio_link_wide;
volatile int radio_want_fcal = -1;
volatile int radio_want_audio = -1;
volatile int radio_want_tx, radio_want_dsp_flash;
volatile int radio_hold, radio_held;
volatile int radio_tx_hold, radio_tx_end;
volatile int radio_tx_digital;
volatile int radio_cp_hand;             /* a code plug channel (radio.h) */
void (*volatile radio_cp_leave)(void);
volatile int radio_audio_out;
volatile int radio_sub_readings = 1;
volatile int radio_ssb_hpf, radio_ssb_lpf;
volatile int radio_pbt[RADIO_MODES];
volatile int radio_rx_soft;
volatile uint8_t radio_fil_preset[FILP_MODES][3];
volatile int radio_want_passband;
volatile int radio_ssb_tbw = PASSBAND_TBW_MID;
uint32_t radio_passband;
int radio_tx_drive = -1, radio_tx_power = 100, radio_tx_level = 0x64;
volatile int radio_mic_gain = 50;
int radio_tx_fidv = -1, radio_tx_didv = -1;
volatile int radio_vd_mv = 7800;        /* the supply: 7.8 V, as a charged battery */
volatile int radio_sub_cmd = -1, radio_sub_reg = -1, radio_sub_val;
volatile const char *radio_tx_refused;
volatile int radio_tx_refused_band;
volatile int radio_tx_hotspot_why;
volatile unsigned radio_tx_refusals;
volatile const char *radio_tx_tripped;
volatile unsigned radio_tx_trips;
volatile int radio_tx_fold, radio_tx_fold_swr, radio_tx_fold_ma;
volatile int radio_tx_swr = -1;
volatile int radio_status_on = 1;
int radio_ref = 0x100;
int radio_fpga_ours;
/* upstream's keyer (9bd89ef), as radio.c starts it; no paddle */
struct radio_keyer radio_key = { 0, 0, 0, 30, 4, 50, 0, 75, 20, 600 };
volatile int radio_key_paddle;
int radio_wfm_mono;

int radio_phones(void)                  /* no headphones in the simulator */
{
    return 0;
}

int radio_tx_possible(void)             /* the simulator never transmits: the TX frame grey */
{
    return 0;
}
const char *(*radio_tx_check)(int mode, int src);
int dsp_from_sd = 1;                    /* our DSP program from the card: the digital voice modes */
struct dsp_status dsp_status = {
    .state = { DSP_GOOD, DSP_GOOD, DSP_GOOD, DSP_GOOD },
    .line = { "Flash  simulator", "FPGA   simulator", "SHARC  simulator", "Tags   simulator" },
};

/* Network Terminal (app/nt.c) hands the PTT and the radio task's poll to
 * itself through these (radio.h); the simulator's radio has no PTT task,
 * so they are only held */
void (*volatile radio_net_ptt)(int edge);
void (*volatile radio_net_poll)(void);

/* the console's "coldstart" (app/ui_cmd.c): the start's order and the LO,
 * as a radio started warm would have them; the image flash's wait is
 * drivers/flash_wait.c's own (its result all zero: "not read") */
struct radio_start_times radio_start_times;
int radio_pll_unlk(void) { return 0; }
/* no dated readings: a scan goes by its fixed times (app/scan_look.h) */
int radio_look_get(struct radio_look *out) { (void)out; return 0; }
int radio_lo_now(void) { return 0; }
uint32_t radio_sub_sent_hz(void) { return radio.hz; }
int power_rails_were_off(void) { return 0; }
const char *dsp_error(int e) { return e ? "error (simulator)" : "ok"; }

/* ------------------------------------------------------------ the bands */

/* the stock firmware's band records by their lower edge (drivers/radio.c) */
static const uint32_t band_from[29] = {
       30000,   1600000,   2000000,   3400000,   4700000,   6000000,   6900000,
     7300001,   8000000,  11000000,  13900000,  14350001,  15000000,  20000000,
    20900000,  21450001,  22000000,  25000000,  26000000,  30000000,  33000000,
    40000000,  45000000,  50000000,  60000000,  74800000, 108000000, 137000000,
   400000000,
};
#define BAND_TOP    470000000u
#define HF_TOP_BAND 24

static int band_of(uint32_t hz)
{
    int b = -1;

    if (hz < band_from[0] || hz >= BAND_TOP)
        return -1;
    for (int i = 0; i < 29 && hz >= band_from[i]; i++)
        b = i;
    return b;
}

int radio_can_tune(uint32_t hz)
{
    return band_of(hz) >= 0;
}

int radio_ptt_held(void)
{
    return 0;
}

int radio_mode_ok(int mode, uint32_t hz)
{
    return mode >= 0 && mode < RADIO_MODES && mode != RADIO_CWR && radio_can_tune(hz);
}

static uint8_t mode_filter[RADIO_MODES], mode_agc[RADIO_MODES], hf_pre[HF_TOP_BAND + 1], vuhf_off[2];

/* P.AMP per band, as radio.c: OFF below 11 MHz, P.AMP1 above */
static int preamp_of(int band)
{
    if (band < 0 || band > HF_TOP_BAND)
        return band > HF_TOP_BAND && vuhf_off[band == 28] ? RADIO_PAMP_OFF : RADIO_PAMP1;
    if (!hf_pre[band])
        return band >= 9 ? RADIO_PAMP1 : RADIO_PAMP_OFF;
    return hf_pre[band] - 1;
}

/* the filters, as radio.c's: stock's three (DV and FreeDV one, WFM none),
 * in SSB two wider before them (5.0k, 4.0k: our DSP program's, which the
 * simulator has) */
int radio_filter_count(int mode)
{
    if (mode < 0 || mode >= RADIO_MODES || mode == RADIO_WFM)
        return 0;
    if (RADIO_MODE_DV(mode) || RADIO_MODE_FDV(mode))
        return 1;
    return mode == RADIO_LSB || mode == RADIO_USB ? 5 : 3;
}

int radio_filter_ok(int mode, int f)
{
    return f >= 0 && f < radio_filter_count(mode) && (dsp_from_sd || radio_filter_count(mode) - f <= 3);
}

int radio_filter_slot(int mode, int f)
{
    int n = radio_filter_count(mode);

    if (f < 0 || f >= n)
        return -1;
    return n < 3 ? f : f - (n - 3) >= 0 ? f - (n - 3) : -1;
}

static int filter_of(int mode)
{
    int n = radio_filter_count(mode), f;

    if (!n)
        return -1;
    if (RADIO_MODE_DV(mode) || RADIO_MODE_FDV(mode))
        return 0;
    f = mode_filter[mode] - 1;
    if (!mode_filter[mode] || !radio_filter_ok(mode, f))
        f = mode == RADIO_FM ? 0 : n - 2;
    return f;
}

/* as radio.c's: kept for the next time the radio goes to @mode */
void radio_mode_keep(int mode, int filter, int agc)
{
    if (mode < 0 || mode >= RADIO_MODES)
        return;
    if (filter >= 0 && radio_filter_ok(mode, filter))
        mode_filter[mode] = (uint8_t)(filter + 1);
    if (agc >= RADIO_AGC_FAST && agc <= RADIO_AGC_SLOW && mode != RADIO_FM && mode != RADIO_WFM &&
        !RADIO_MODE_DV(mode))
        mode_agc[mode] = (uint8_t)(agc + 1);
}

int radio_mode_filter(int mode)
{
    return mode >= 0 && mode < RADIO_MODES ? filter_of(mode) : -1;
}

static int agc_of(int mode)
{
    if (mode == RADIO_FM || mode == RADIO_WFM || RADIO_MODE_DV(mode))
        return RADIO_AGC_FAST;
    return mode_agc[mode] ? mode_agc[mode] - 1 : RADIO_AGC_MID;
}

int radio_func_ok(int func, int mode)
{
    if (func == RADIO_FUNC_PREAMP)
        return radio.band >= 0;
    if (func == RADIO_FUNC_ATT)
        return radio.band >= 0 && radio.band <= HF_TOP_BAND;
    if (RADIO_MODE_DV(mode))
        return 0;
    switch (func) {
    case RADIO_FUNC_NB:     return mode != RADIO_FM && mode != RADIO_WFM;
    case RADIO_FUNC_NR:     return mode != RADIO_WFM;
    case RADIO_FUNC_NOTCH:  return mode == RADIO_LSB || mode == RADIO_USB || mode == RADIO_AM ||
                                   mode == RADIO_FM;
    case RADIO_FUNC_AGC:    return mode != RADIO_FM && mode != RADIO_WFM;
    case RADIO_FUNC_FILTER: return mode != RADIO_WFM && !ssb_rx_active(mode, dsp_from_sd);
    default:                return 0;
    }
}

int radio_pbt_ok(int mode)
{
    if (ssb_rx_active(mode, dsp_from_sd))
        return 0;                       /* DSB, ISB: fixed passbands */
    return mode == RADIO_LSB || mode == RADIO_USB || mode == RADIO_CW || mode == RADIO_CWR ||
           mode == RADIO_RTTY || mode == RADIO_RTTYR;
}

int radio_shape_of(int mode)
{
    if (mode == RADIO_LSB || mode == RADIO_USB)
        return radio_rx_soft & PASSBAND_SOFT_SSB ? PASSBAND_SOFT : PASSBAND_SHARP;
    if (mode == RADIO_CW || mode == RADIO_CWR)
        return radio_rx_soft & PASSBAND_SOFT_CW ? PASSBAND_SOFT : PASSBAND_SHARP;
    return PASSBAND_SHARP;
}

uint32_t radio_rx_hz(uint32_t hz)
{
    return radio.rit_on ? (uint32_t)((int32_t)hz + radio.rit) : hz;
}

/* the squelch: open everywhere (n_busy -1), or on these only */
static uint32_t busy_hz[8];
static int n_busy = -1;

static int squelch_at(uint32_t hz)
{
    if (n_busy < 0)
        return 1;
    for (int i = 0; i < n_busy; i++)
        if (busy_hz[i] == hz)
            return 1;
    return 0;
}

/* dv_look.h's count, for the scans: a frame each 60 ms of a station there */
uint32_t sim_dv_count(int mode)
{
    static uint32_t n, last;
    uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;

    (void)mode;
    if (now - last >= 60) {
        last = now;
        n += (uint32_t)squelch_at(radio.hz);
    }
    return n;
}

void sim_busy(int n, const uint32_t *hz)
{
    n_busy = n < 0 ? -1 : n > 8 ? 8 : n;
    for (int i = 0; i < n_busy; i++)
        busy_hz[i] = hz[i];
    radio.squelch_open = radio.channel_busy = squelch_at(radio.hz);
}

int radio_set(uint32_t shown, int mode)
{
    uint32_t hz = radio_rx_hz(shown);

    if (!radio_mode_ok(mode, hz))
        return -1;
    radio.band = band_of(hz);
    radio.preamp = preamp_of(radio.band);
    radio.mode = mode;
    radio.filter = filter_of(mode);
    radio.agc = agc_of(mode);
    radio.rx = 1;
    radio.squelch_open = radio.channel_busy = squelch_at(shown);
    radio.hz = shown;
    tx_guard_set_dial(shown);           /* as radio.c set_at */
    if (radio.scope_khz > radio_scope_max_khz())
        radio_scope_span(radio_scope_max_khz());
    return 0;
}

int radio_restart(uint32_t hz, int mode)
{
    return radio_set(hz, mode);
}

int radio_tune(uint32_t hz)
{
    return radio_set(hz, radio.mode);
}

void radio_rit(int on, int hz)
{
    if (hz > RADIO_RIT_MAX)
        hz = RADIO_RIT_MAX;
    if (hz < -RADIO_RIT_MAX)
        hz = -RADIO_RIT_MAX;
    if (on >= 0)
        radio.rit_on = !!on;
    radio.rit = hz;
}

void radio_filter(int f)
{
    if (!radio.rx || !radio_filter_ok(radio.mode, f) || !radio_func_ok(RADIO_FUNC_FILTER, radio.mode))
        return;
    mode_filter[radio.mode] = (uint8_t)(f + 1);
    radio.filter = f;
}

void radio_agc(int a)
{
    if (!radio.rx || a < 0 || a > 2 || !radio_func_ok(RADIO_FUNC_AGC, radio.mode))
        return;
    mode_agc[radio.mode] = (uint8_t)(a + 1);
    radio.agc = a;
}

void radio_preamp(int p)
{
    if (!radio.rx || p < 0 || p >= RADIO_PREAMPS || !radio_func_ok(RADIO_FUNC_PREAMP, radio.mode))
        return;
    if (radio.band > HF_TOP_BAND) {
        if (p != RADIO_PAMP1 && p != RADIO_PAMP_OFF)
            return;
        vuhf_off[radio.band == 28] = p == RADIO_PAMP_OFF;
    } else {
        hf_pre[radio.band] = (uint8_t)(p + 1);
    }
    radio.preamp = p;
}

void radio_funcs(int nb, int nr, int notch)
{
    if (nb >= 0)
        radio.nb = !!nb;
    if (nr >= 0)
        radio.nr = !!nr;
    if (notch >= 0)
        radio.notch = !!notch;
}

static int clamp255(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

void radio_volume(int v)
{
    radio.volume = clamp255(v);
}

void radio_bt_volume(int v)
{
    radio.bt_volume = clamp255(v);
}

void radio_rf_gain(int v)
{
    radio.rf_gain = clamp255(v);
}

void radio_sql(int v)
{
    radio.sql = clamp255(v);
}

int radio_af_is_bt(void)
{
    return 0;
}

int radio_audio_route(void)
{
    return 1;                           /* the speaker */
}

void radio_ref_trim(int v)
{
    radio_ref = v;
}

void radio_init(void)
{
}

/* the request kept as the bare write was; no transmitter here. Asked to
 * transmit, tx_guard answers as in radio.c tx_poll (its note goes on the
 * screen: "transmit is off" while SET > Function > Transmit is OFF) */
volatile int radio_comp_on, radio_comp_level = 5;   /* COMP (radio.h): FUNCTION and MULTI set them; no SHARC here */
/* FM's tone squelch (radio.h): FUNCTION and MULTI set it; no SHARC here, so no reading */
struct tone_cfg radio_tone = { TONE_OFF, TONE_CTCSS_DEFAULT, TONE_DCS_DEFAULT, 0 };
volatile int radio_tone_burst, radio_tone_reading, radio_tone_open = 1;
volatile int radio_tone_scan, radio_tone_found = -1;

static uint32_t cp_id_now(void);

void radio_tx_ask(int seconds, int src)
{
    radio_want_tx = seconds;
    tx_guard_cp_sends(cp_id_now());
    if (seconds > 0)
        tx_guard_may_key(src, radio.hz, radio.mode, radio_tx_digital);
}

/* the hotspot's: no transmitter, so no moment of keying to compare at */
int radio_tx_ask_at(int seconds, int src, uint32_t hz, int mode)
{
    if (seconds > 0 && (hz != radio.hz || mode != radio.mode))
        return 1;
    radio_tx_ask(seconds, src);
    return 1;
}

/* where a key-up would transmit: no duplex or split of the operator's here */
struct duplex_tx;
/* which band record (drivers/radio_band.c, not linked here): coarse, as the
 * pages only ask whether two frequencies are on HF, 2 m or 70 cm */
int radio_band_of(uint32_t hz)
{
    return hz < 30000 || hz >= 470000000u ? -1 : hz >= 400000000u ? 28 : hz >= 137000000u ? 27 : 0;
}

int radio_tx_freq(int src, uint32_t *hz, struct duplex_tx *dup)
{
    (void)src;
    (void)dup;
    *hz = radio.hz;
    return 0;                           /* TXF_OK */
}

/* The simulator's script console stands in for the USB console: local. */
int remote_local(void)
{
    return 1;
}

void radio_sub_apply(void)
{
}

void radio_sub_resend(void)
{
}

void radio_sub2_send(void)
{
}

int radio_rx_led(void)
{
    return radio.squelch_open;
}

void radio_tx_force_off(int irq)
{
    (void)irq;
    radio_tx.on = 0;
}

int radio_tx_audio_source(int src)
{
    (void)src;
    return -1;
}

int radio_tx_audio_feed(const int16_t *s, int n)
{
    (void)s, (void)n;
    return -1;
}

/* the meters: as they would read with nothing transmitting */
int radio_tx_po_mw(int band, int forl)
{
    return -1;
}

int radio_tx_id_ma(int idl)
{
    return idl * 47 / 10;
}

int radio_tx_gamma(int band, int forl, int refl)
{
    return -1;
}

int radio_tx_swr_x10(int gamma)
{
    return gamma < 0 ? -1 : 10;
}

int radio_tx_alc_pct(int band, int alcl)
{
    return -1;
}

/* the S-meter field as stock's S value: 0x100 is S9, about 6 dB a 0x20 below */
int radio_smeter_scaled(int m)
{
    int s = m <= 0x100 ? m * 8191 / 0x100 : 8191 + (m - 0x100) * 8192 / 0x100;

    return s < 0 ? 0 : s > 17293 ? 17293 : s;
}

int radio_smeter_db(int m)
{
    int s = radio_smeter_scaled(m);

    if (s <= 0)
        return -54;
    if (s < 8191)
        return s * 54 / 8191 - 54;
    s = (s - 8191) * 60 / 8192;
    return s > 60 ? 60 : s;
}

/* how RF becomes audio, as radio.c's (its modes' 11 words: CW 600, RTTY 2125) */
int radio_rx_side(int *carrier, int *lower, int *bfo)
{
    if (!radio.rx)
        return 0;
    *carrier = radio.mode == RADIO_AM || radio.mode == RADIO_FM;
    /* RTTY-R hears the upper sideband (not "lower"); its mark is still 2125 */
    *lower = radio.mode == RADIO_LSB || radio.mode == RADIO_RTTY;
    *bfo = radio.mode == RADIO_CW || radio.mode == RADIO_CWR ? 600
           : radio.mode == RADIO_RTTY || radio.mode == RADIO_RTTYR ? 2125 : 0;
    return 1;
}

/* the receive passband about the shown frequency, Hz: by the mode and its
 * filter, as SSB's 5.0 / 4.0 / 3.0 / 2.4 / 1.8 kHz and the like */
int radio_rx_passband(int *lo, int *hi)
{
    static const int ssb[5] = { 5000, 4000, 3000, 2400, 1800 }, cw[3] = { 1200, 500, 250 },
                     am[3] = { 9000, 6000, 3000 }, fm[3] = { 15000, 10000, 7000 };
    int f, w, sl, p = 0;

    if (!radio.rx || radio.mode == RADIO_WFM)
        return 0;
    f = radio.filter < 0 || radio.filter >= radio_filter_count(radio.mode) ? radio_filter_count(radio.mode) - 2
                                                                           : radio.filter;
    sl = radio_filter_slot(radio.mode, f);
    if (sl >= 0 && radio.mode < FILP_MODES && filp_slot_ok(radio.mode, radio_fil_preset[radio.mode][sl]))
        p = filp_width(radio.mode, radio_fil_preset[radio.mode][sl] - 1);   /* the slot's preset */
    if (sl < 0)
        sl = 0;                         /* (not in CW, AM, FM: their three are slots 0..2) */
    switch (radio.mode) {
    case RADIO_USB: *lo = 300; *hi = 300 + (p ? p : ssb[f]); break;
    case RADIO_LSB: *lo = -300 - (p ? p : ssb[f]); *hi = -300; break;
    case RADIO_CW: case RADIO_CWR: case RADIO_RTTY: case RADIO_RTTYR:
        w = p ? p : cw[sl];
        *lo = -w / 2, *hi = w / 2;
        break;
    case RADIO_AM: w = p ? p : am[sl]; *lo = -w / 2, *hi = w / 2; break;
    default:       *lo = -fm[sl] / 2, *hi = fm[sl] / 2; break;
    }
    if (radio_pbt_ok(radio.mode)) {     /* PBT: the lane moves (the lower side the other way) */
        int s = radio.mode == RADIO_LSB || radio.mode == RADIO_RTTY ? -radio_pbt[radio.mode]
                                                                    : radio_pbt[radio.mode];
        *lo += s;
        *hi += s;
    }
    return 1;
}

/* ------------------------------------------------------------- the scope */

volatile uint32_t scope_sweeps;
static uint8_t line[SCOPE_BINS];
void (*scope_rx_sample)(int tag, int16_t s);
void (*scope_fcal_sample)(int tag, int16_t s);
void (*scope_audio_sample)(int16_t s);
void (*scope_audio_right)(int16_t s);
void (*scope_rds_sample)(int tag, int16_t s);

const uint8_t *scope_line(void)
{
    return line;
}

void scope_expect_tag(int tag)
{
    (void)tag;
}

/* the stations on the air: where, how wide (Hz), how strong over the noise
 * (scope steps, 0..255) */
static const struct { uint32_t hz, width; uint8_t level; } stations[] = {
    { 1215000, 9000, 120 }, { 3573000, 2500, 70 }, { 3750000, 2700, 90 },
    { 7030000, 300, 110 }, { 7038000, 200, 80 }, { 7074000, 2500, 75 }, { 7076000, 300, 60 },
    { 7150000, 2700, 105 }, { 7185000, 2700, 85 }, { 7200000, 2700, 70 },
    { 10136000, 2500, 70 }, { 14025000, 300, 95 }, { 14074000, 2500, 85 }, { 14076500, 300, 70 },
    { 14200000, 2700, 120 }, { 14230000, 2700, 90 }, { 14285000, 2700, 100 },
    { 18100000, 2500, 65 }, { 21074000, 2500, 75 }, { 21300000, 2700, 90 },
    { 28074000, 2500, 70 }, { 28400000, 2700, 80 }, { 50313000, 2500, 60 },
    { 88500000, 150000, 160 }, { 95500000, 150000, 140 }, { 102100000, 150000, 170 },
    { 144174000, 2500, 60 }, { 145500000, 12000, 120 }, { 146520000, 12000, 100 },
    { 432100000, 2500, 50 }, { 438500000, 12000, 110 },
};

/* the strongest station's level at @hz over the noise, 0 none */
static int level_at(uint32_t hz, uint32_t bin_hz)
{
    int best = 0;

    for (unsigned i = 0; i < sizeof stations / sizeof stations[0]; i++) {
        int64_t d = (int64_t)hz - stations[i].hz;
        int64_t half = stations[i].width / 2 + bin_hz / 2;

        if (d < 0)
            d = -d;
        if (d <= half) {
            /* a flat top falling off at the edges */
            int v = stations[i].level - (int)(d * 20 / (half + 1));

            if (v > best)
                best = v;
        }
    }
    return best;
}

static uint32_t rng = 12345;

static int noise(int n)
{
    rng = rng * 1103515245u + 12345u;
    return (int)(rng >> 16) % n;
}

/* a hidden transmitter for MENU > FIELD > FOX (the script's "fox"):
 * heard within 5 kHz of where the radio was tuned when it was put, its
 * strength by the GPS's distance from it (the inverse square: S9+40 at
 * 10 m, 20 dB less a decade), less 20 dB with ATT and the RF gain's cut,
 * +-3 dB of noise */
static struct { int on; uint32_t hz; double lat, lon; } fox;

void sim_fox(int on, double lat, double lon)
{
    fox.on = on;
    fox.hz = radio_rx_hz(radio.hz);
    fox.lat = lat;
    fox.lon = lon;
}

/* the fox's dB over S9 here, for a receiver at @hz; -99 not heard */
static int fox_db(uint32_t hz)
{
    double dn, de, d, db;

    if (!fox.on || hz + 5000 < fox.hz || hz > fox.hz + 5000)
        return -99;
    dn = (gps.lat_e6 / 1e6 - fox.lat) * 111195.0;
    de = (gps.lon_e6 / 1e6 - fox.lon) * 111195.0 * cos(fox.lat * M_PI / 180);
    d = sqrt(dn * dn + de * de);
    db = 40 - 20 * log10((d < 10 ? 10 : d) / 10) + (noise(7) - 3);
    if (radio.preamp == RADIO_ATT && radio_func_ok(RADIO_FUNC_ATT, radio.mode))
        db -= 20;
    db -= 20 * log10(255.0 / (radio.rf_gain > 0 ? radio.rf_gain : 1));
    return db < -54 ? -54 : db > 60 ? 60 : (int)db;
}

static void sweep(void)
{
    uint32_t span = (uint32_t)(radio.scope_khz > 0 ? radio.scope_khz : 100) * 1000;
    uint32_t centre = radio_scope_centre(radio_rx_hz(radio.hz));
    uint32_t bin = span / SCOPE_BINS, lo = centre - span / 2;

    for (int i = 0; i < SCOPE_BINS; i++) {
        int v = 28 + noise(14) + level_at(lo + (uint32_t)i * bin, bin), f = fox_db(lo + (uint32_t)i * bin);

        if (f > -54 && 28 + (f + 54) * 2 > v)
            v = 28 + (f + 54) * 2;

        line[i] = (uint8_t)(v > 255 ? 255 : v);
    }
    scope_sweeps++;
}

uint32_t radio_scope_centre(uint32_t hz)
{
    uint32_t span = (uint32_t)radio.scope_khz * 1000, c = hz;

    if (radio.scope_fix && radio.scope_hi > radio.scope_lo)
        c = radio.scope_lo + (radio.scope_hi - radio.scope_lo) / 2;
    else if (radio.scope_fix && span)
        c = hz / span * span + span / 2;
    return c;
}

int radio_scope_max_khz(void)
{
    return 1000;
}

void radio_scope_span(int khz)
{
    if (khz < 1)
        return;
    if (khz > radio_scope_max_khz())
        khz = radio_scope_max_khz();
    radio.scope_lo = radio.scope_hi = 0;
    radio.scope_khz = khz;
}

void radio_scope_fix(int fix)
{
    radio.scope_fix = !!fix;
}

static int audio_users;

int sim_audio_on(void)
{
    return audio_users != 0;
}

void radio_audio_use(int who, int on)
{
    int was = audio_users;

    audio_users = on ? was | who : was & ~who;
    if (!was != !audio_users)
        radio_want_audio = audio_users != 0;
}

void radio_request(uint32_t hz, int mode)
{
    if (radio_want_filter >= 0) {       /* as radio.c */
        radio_filter_before = radio_want_filter;
        radio_want_filter = -1;
    }
    radio_want_hz = hz;
    radio_want_mode = mode;
    radio_want_seq++;
}

/* as radio.c */
static unsigned want_done, named_seq;

int radio_request_mode(int mode, int f)
{
    uint32_t hz = radio_want_hz ? radio_want_hz : radio.hz;

    if (!hz || !radio_mode_ok(mode, hz))
        return 0;
    radio_request(hz, mode);
    named_seq = radio_want_seq;
    if (f >= 0) {
        radio_want_filter = f;
        radio_cp_hand = 1;
    }
    return 1;
}

int radio_request_hz(uint32_t hz)
{
    int named = radio_want_seq != want_done && named_seq == radio_want_seq;

    if (!radio_can_tune(hz) || !radio_mode_ok(named ? radio_want_mode : radio.mode, hz))
        return 0;
    radio_request(hz, named ? radio_want_mode : -1);
    if (named)
        named_seq = radio_want_seq;
    return 1;
}

/* as radio.c: what a PTT would send, of a code plug channel's */
static uint32_t cp_id_now(void)
{
    return radio.mode == RADIO_FM ? tone_tx_id(&radio_tone, radio.filter != 0, 0) : 0;
}

/* as radio.c: off the channel, or a change by hand on it (radio.h) */
static void cp_poll(void)
{
    if ((tx_guard_cp_away() || tx_guard_cp_failed()) && radio_cp_leave) {
        radio_cp_leave();
    }
    if (radio_cp_hand) {
        radio_cp_hand = 0;
        tx_guard_cp_hand(radio.mode, cp_id_now(), -1);  /* no DMR transmit here */
    }
}

/* as radio_poll(): what was asked, done */
static void requests(void)
{
    static unsigned done, therm;
    int v;

    therm = therm >= 0xFFFF ? 1 : therm + 1;
    tx_guard_temp_feed(0, (uint32_t)therm << 16 | 96, 0);  /* a cool PA, always read (radio.c tx_poll) */
    if (radio_want_seq != done) {
        int mode = radio_want_mode;
        struct tx_guard_cp_ch c;

        if (mode < 0) {
            mode = tx_guard_cp_back_mode(radio_want_hz, radio.mode);
            if (!radio_mode_ok(mode, radio_want_hz))
                mode = radio.mode;
        } else if ((tx_guard_cp_on(&c) && radio_want_hz == c.hz && mode != c.mode) ||
                   tx_guard_cp_named(radio_want_hz, mode, radio_want_seq)) {
            radio_cp_hand = 1;
        }
        done = want_done = radio_want_seq;
        if ((radio_want_hz != radio.hz || mode != radio.mode) && radio_set(radio_want_hz, mode) < 0 && radio_want_seq == done) {
            radio_want_hz = radio.hz;
            radio_want_mode = radio.mode;
        }
        tx_guard_cp_tuned(done, radio.mode);    /* as radio.c radio_poll */
    }
    if (tx_guard_cp_away() || tx_guard_cp_failed())
        cp_poll();
    if ((v = radio_want_volume) >= 0 && v != radio.volume)
        radio_volume(v);
    if ((v = radio_want_bt_volume) >= 0 && v != radio.bt_volume)
        radio_bt_volume(v);
    if ((v = radio_want_rf_gain) >= 0 && v != radio.rf_gain)
        radio_rf_gain(v);
    if (radio_want_scope_hi) {
        uint32_t lo = radio_want_scope_lo, hi = radio_want_scope_hi;

        radio_want_scope_hi = 0;
        if (hi > lo && hi - lo >= 1000) {
            radio.scope_fix = 1;
            radio_scope_span((int)((hi - lo) / 1000));
            radio.scope_lo = lo;
            radio.scope_hi = hi;
        }
    }
    if ((v = radio_want_scope_khz) > 0) {
        radio_want_scope_khz = -1;
        if (v != radio.scope_khz)
            radio_scope_span(v);
    }
    if ((v = radio_want_scope_fix) >= 0) {
        radio_want_scope_fix = -1;
        radio_scope_fix(v);
    }
    if (radio_want_rit_on >= 0 || radio_want_rit != RADIO_RIT_NONE) {
        int on = radio_want_rit_on, hz = radio_want_rit;

        radio_want_rit_on = -1;
        radio_want_rit = RADIO_RIT_NONE;
        radio_rit(on, hz != RADIO_RIT_NONE ? hz : radio.rit);
    }
    radio_want_passband = 0;
    if ((v = radio_want_filter) >= 0 || (v = radio_filter_before) >= 0) {
        radio_want_filter = radio_filter_before = -1;
        radio_filter(v);
    }
    if ((v = radio_want_agc) >= 0) {
        radio_want_agc = -1;
        radio_agc(v);
    }
    if ((v = radio_want_preamp) >= 0) {
        radio_want_preamp = -1;
        radio_preamp(v);
    }
    if (radio_want_nb >= 0 || radio_want_nr >= 0 || radio_want_notch >= 0) {
        int nb = radio_want_nb, nr = radio_want_nr, notch = radio_want_notch;

        radio_want_nb = radio_want_nr = radio_want_notch = -1;
        radio_funcs(nb, nr, notch);
    }
    radio_want_fcal = -1;
    radio_want_audio = -1;
    cp_poll();
}

/* the dsp task's start (app/main.c): where the radio was left */
void sim_radio_start(void)
{
    struct settings s;

    settings_get(&s);
    radio_volume(s.rx_saved ? s.af : 0x36);
    radio_bt_volume(s.bt_af);
    radio_mic_gain = s.multi_saved ? s.mic_gain : 50;
    radio_tx_power = s.multi_saved ? s.rf_power : 100;
    radio.rf_gain = 255;
    if (s.rx_saved) {
        radio.rf_gain = s.rf;
        radio_sql(s.sql);
    }
    voice_radio_keep(&s);
    radio_set(radio_ui_start_hz(), radio_ui_start_mode());
    voice_radio_funcs(&s);
    radio_scope_span(s.scope_khz ? s.scope_khz : 50);
    radio_scope_fix(s.scope_fix);
    radio.smeter = 0;
}

/* every 10 ms, as the dsp task's loop (app/main.c): the requests, a sweep
 * every 50 ms, the S-meter, and the radio's state into the settings */
void sim_radio_poll(void)
{
    struct settings s;
    int sig;

    requests();
    if (!radio.rx)
        return;
    voice_radio_poll();                 /* as main.c's, after radio_poll */
    if (sim_ms % 50 < 10)
        sweep();
    sig = level_at(radio_rx_hz(radio.hz), 500);
    radio.smeter = 0x40 + sig * 2 + noise(8);
    {
        int f = fox_db(radio_rx_hz(radio.hz));
        int m = f <= 0 ? (f + 54) * 0x100 / 54 : 0x100 + f * 0x100 / 60;

        if (f > -99 && m > radio.smeter)
            radio.smeter = m;
    }
    settings_get(&s);
    if (radio.hz && (s.hz != radio.hz || s.mode != radio.mode + 1 || s.af != radio.volume ||
                     s.bt_af != radio.bt_volume || s.rf != radio.rf_gain || s.sql != radio.sql ||
                     s.scope_khz != radio.scope_khz || s.scope_fix != radio.scope_fix ||
                     !s.rx_saved)) {
        radio_ui_remember(&s);
        s.af = radio.volume;
        s.bt_af = (uint8_t)radio.bt_volume;
        s.rf = radio.rf_gain;
        s.sql = radio.sql;
        s.scope_khz = (uint16_t)radio.scope_khz;
        s.scope_fix = (uint8_t)radio.scope_fix;
        s.rx_saved = 1;
        settings_set(&s);
    }
}

/* ------------------------------------------- the DSP's other channels */

struct call_rx_stats call_rx_stats;
void (*call_rx_frame)(int codec, const uint8_t *b, int n);

int call_rx_post(int type, const uint8_t *p, int n)
{
    return 0;
}

static struct call sim_call, sim_over;
static int sim_over_n;

void sim_dvcall(int on, uint32_t src, uint32_t dst, int group, int crypt)
{
    if (sim_call.start_ms) {            /* the one before is over: to the RX HISTORY */
        sim_over = sim_call;
        sim_over.active = 0;
        sim_over.last_ms = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
        sim_over_n = 1;
    }
    sim_call = (struct call){ 0 };
    if (!on)
        return;
    sim_call.active = 1;
    sim_call.mode = CALL_P25;
    sim_call.have_ids = 1;
    sim_call.src = src;
    sim_call.dst = dst;
    sim_call.flags = (group ? CALL_GROUP : 0) | (crypt ? CALL_CRYPT : 0);
}

/* heard: @from (a call sign, or an ID in the modes with IDs) to @to, not for me */
void sim_heard(int mode, const char *from, const char *to, const char *msg, int net)
{
    int ids = mode == CALL_DMR || mode == CALL_P25 || mode == CALL_NXDN96;

    sim_dvcall(1, ids ? (uint32_t)atol(from) : 0, ids ? (uint32_t)atol(to) : 0, 1, 0);
    sim_call.mode = mode;
    sim_call.net = (uint8_t)net;
    if (!ids) {
        sim_call.have_ids = 0;
        format(sim_call.text[CALL_T_SRC], sizeof sim_call.text[0], "%s", from);
        format(sim_call.text[CALL_T_DST], sizeof sim_call.text[0], "%s", to);
        format(sim_call.text[CALL_T_MSG], sizeof sim_call.text[0], "%s", msg);
    } else if (mode == CALL_DMR) {
        sim_call.x1 = 1;
        sim_call.x2 = 1;
    }
}

void sim_callme(int mode, const char *from, int crypt, int net)
{
    static struct settings s;
    uint32_t id = (uint32_t)atol(from);

    settings_get(&s);
    format(s.my_call, sizeof s.my_call, "Q0ME");
    s.dv_call_own = 1;                  /* not SET > My Station's */
    s.dmr_id = s.p25_id = 1000001;
    s.nxdn_id = 1001;
    settings_set(&s);
    sim_dvcall(1, id, mode == CALL_NXDN96 || mode == CALL_NXDN48 ? 1001 : 1000001, 0, crypt);
    sim_call.mode = mode;
    sim_call.net = (uint8_t)net;
    if (mode == CALL_DSTAR || mode == CALL_YSF || mode == CALL_M17) {
        sim_call.have_ids = 0;
        sim_call.src = sim_call.dst = 0;
        format(sim_call.text[CALL_T_SRC], sizeof sim_call.text[0], "%s", from);
        format(sim_call.text[CALL_T_DST], sizeof sim_call.text[0], "Q0ME");
    }
}

uint32_t call_rx_get(struct call *out)
{
    uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;

    if (sim_call.active && !sim_call.start_ms)
        sim_call.start_ms = now;        /* the same for as long as the call goes on */
    *out = sim_call;
    if (sim_call.active)                /* going on now, on a digital channel with its squelch open */
        out->active = RADIO_MODE_DV(radio.mode) && radio.squelch_open,
        out->last_ms = now;
    return 1;
}

int call_rx_active(void)
{
    return 0;
}

int call_rx_ended(struct call *out)
{
    if (!sim_over_n)
        return 0;
    *out = sim_over;
    sim_over_n = 0;
    return 1;
}

struct play_stats play_stats;

void play_stop(void)
{
}

void play_audio_start(void)
{
}

/* the sound sent to the DSP: played out by then (the clock, ms), so
 * play_ahead_ms() moves as the radio's does and a replay takes its time */
static uint32_t play_until;

int play_audio_put(const int16_t *s, int n)
{
    if ((int32_t)(play_until - sim_ms) < 0)
        play_until = sim_ms;
    play_until += (uint32_t)n / 48;     /* 48 kHz */
    return n;
}

/* DMR through a repeater: no repeater here, no clock */
uint32_t scope_clock(uint32_t *epoch) { *epoch = 0; return 0; }
uint32_t scope_word_clock(void) { return 0; }
uint32_t play_ahead_words(void) { return 0; }
int play_tx_put_on(const int16_t *s, const uint8_t *on, int n, int step) { return 0; }
int play_tx_put(const int16_t *s, int n, int step)
{
    return n;
}

int play_ahead_ms(void)
{
    return (int32_t)(play_until - sim_ms) > 0 ? (int)(play_until - sim_ms) : 0;
}

int sim_replay_audio;                   /* the 69 word: the DSP plays the ARM's sound */

void radio_src_stream(int on)
{
    (void)on;                           /* the simulator has no microphone: nothing comes */
}

void radio_replay_audio(int on)
{
    sim_replay_audio = on;
}

uint32_t dsp_word(uint32_t w)
{
    return 0;
}

/* SET > System Check (app/sys_check_ui.c): a healthy radio's numbers */
struct scope_stats scope_stats;

int radio_codec_answer(uint32_t *w)
{
    scope_stats.words++;                /* data arriving, as seen by the page */
    *w = 0x04;                          /* probed, nothing wrong (dsp/codec_pick.h CS_PROBED) */
    return 1;
}
