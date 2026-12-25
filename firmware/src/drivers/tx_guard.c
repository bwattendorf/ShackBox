/* Transmit safeguards: see tx_guard.h. No hardware here. */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "radio.h"
#include "rx800.h"
#include "tx_guard.h"
#include "../app/gen_tx.h"             /* GEN_TX_BENCH_FDV, FreeDV's bench switch */

static const char *const why_text[TXG_WHY_N] = {
    [TXG_OK] = "ok",
    [TXG_OUT_OF_BAND] = "outside the amateur band",
    [TXG_NO_MODE] = "no transmit in this mode",
    [TXG_LOCKED] = "locked until bench-checked",
    [TXG_HIGH_SWR] = "high SWR (latched)",
    [TXG_PTT_LOCK] = "PTT Lock is on",
    [TXG_FAULT] = "transmit fault (latched)",
    [TXG_TIME_OUT] = "time-out timer",
    [TXG_HOT] = "PA temperature",
    [TXG_NO_OPERATOR] = "no operator: touch a key",
    [TXG_NO_REPLY] = "no reply: tries used",
    [TXG_BUDGET] = "hourly transmit budget used",
    [TXG_TOO_SOON] = "too soon after the last",
    [TXG_REGION] = "radio region not known",
    [TXG_TX_OFF] = "transmit is off (SET > Function)",
    [TXG_TEST_FPGA] = "test FPGA, not allowed yet",
    [TXG_RX_ONLY] = "mode is receive only (ISB)",
    [TXG_RX_PAGE] = "a receive-only page is open",
    [TXG_BATTERY] = "the battery is empty (no DC)",
    [TXG_BENCH_4M] = "4 m: not bench-checked yet",
    [TXG_DSB_DATA] = "DSB: voice only (data in SSB)",
    [TXG_TX_FREQ] = "no usable TX frequency (duplex/dTX/SPLIT)",
    [TXG_BUSY] = "busy channel",
    [TXG_VOX_MODE] = "VOX: voice modes only",
    [TXG_CP_RX_ONLY] = "code plug: receive only here, or not as the channel says",
};

const char *tx_guard_why_text(int why)
{
    return why >= 0 && why < TXG_WHY_N && why_text[why] ? why_text[why] : "?";
}

/* -------------------------------------------------------- the band plan */

/* The entries come from the radio's board (board/NAME/board_tx_bands_us.h
 * and _jp.h; the IC-705's by default, with their sources and what is left
 * out on purpose): which legal amateur segments its transmitter covers.
 * Only the values come from the board: the arrays, their names and every
 * decision below stay here (docs/PORTING.md). */

/* the US plan (TXG_REGION_US) */
const struct tx_guard_band tx_guard_bands[] = {
#include "board_tx_bands_us.h"
};
const int tx_guard_n_bands = (int)(sizeof tx_guard_bands / sizeof tx_guard_bands[0]);

/* Japan's (TXG_REGION_JP) */
const struct tx_guard_band tx_guard_bands_jp[] = {
#include "board_tx_bands_jp.h"
};
const int tx_guard_n_bands_jp = (int)(sizeof tx_guard_bands_jp / sizeof tx_guard_bands_jp[0]);

/* The UK's: the stock UK plan (2) AND Ofcom's Full licence, Schedule 1
 * Table C (OFW611, 2024-02-21); tx_guard.h has the reading and its
 * sources. 60 m and 431-432 MHz left out; 4 m in, locked until the bench
 * check (tx_guard_freq). */
const struct tx_guard_band tx_guard_bands_uk[] = {
    {   1810000,   2000000, "160 m" },
    {   3500000,   3800000, "80 m" },
    {   7000000,   7200000, "40 m" },
    {  10100000,  10150000, "30 m" },
    {  14000000,  14350000, "20 m" },
    {  18068000,  18168000, "17 m" },
    {  21000000,  21450000, "15 m" },
    {  24890000,  24990000, "12 m" },
    {  28000000,  29700000, "10 m" },
    {  50000000,  52000000, "6 m" },
    {  70000000,  70500000, "4 m" },        /* locked: TX_GUARD_4M_CHECKED, tx_guard_freq */
    { 144000000, 146000000, "2 m" },
    { 430000000, 431000000, "70 cm" },
    { 432000000, 440000000, "70 cm" },
};
const int tx_guard_n_bands_uk = (int)(sizeof tx_guard_bands_uk / sizeof tx_guard_bands_uk[0]);

/* Europe's common plan: the ECA table (ERC Report 25) AND the European
 * stock plans 0, 2 and 4; tx_guard.h has the reading and its sources */
const struct tx_guard_band tx_guard_bands_eu[] = {
    {   1810000,   1825000, "160 m" },
    {   3500000,   3540000, "80 m" },
    {   7000000,   7100000, "40 m" },
    {  10100000,  10150000, "30 m" },
    {  14000000,  14350000, "20 m" },
    {  18068000,  18168000, "17 m" },
    {  21000000,  21450000, "15 m" },
    {  24890000,  24990000, "12 m" },
    {  28000000,  29700000, "10 m" },
    {  50000000,  52000000, "6 m" },
    { 144000000, 146000000, "2 m" },
    { 430000000, 440000000, "70 cm" },
};
const int tx_guard_n_bands_eu = (int)(sizeof tx_guard_bands_eu / sizeof tx_guard_bands_eu[0]);

/* The narrowest: US AND UK AND EU (tests/test_tx_guard.c computes the
 * intersection from the three tables and checks this is it) */
const struct tx_guard_band tx_guard_bands_narrow[] = {
    {   1810000,   1825000, "160 m" },
    {   3500000,   3540000, "80 m" },
    {   7000000,   7100000, "40 m" },
    {  10100000,  10150000, "30 m" },
    {  14000000,  14350000, "20 m" },
    {  18068000,  18168000, "17 m" },
    {  21000000,  21450000, "15 m" },
    {  24890000,  24990000, "12 m" },
    {  28000000,  29700000, "10 m" },
    {  50000000,  52000000, "6 m" },
    { 144000000, 146000000, "2 m" },
    { 430000000, 431000000, "70 cm" },
    { 432000000, 440000000, "70 cm" },
};
const int tx_guard_n_bands_narrow = (int)(sizeof tx_guard_bands_narrow / sizeof tx_guard_bands_narrow[0]);

/* The region: the radio task reads, any task writes (one word each).
 * radio_plan: the radio's own destination code's (tx_guard_set_radio_plan;
 * the US plan until it is told, as before plans existed: app/radio_region.c
 * holds every keying until then and makes it the narrowest at its begin);
 * chosen: the operator's (-1 none); region: the one in force. */
static volatile int radio_jp = TX_GUARD_RADIO_JP;
static volatile int radio_plan = TXG_REGION_US;
static volatile int chosen = -1;
static volatile int region = TX_GUARD_RADIO_JP ? TXG_REGION_JP : TXG_REGION_US;
static volatile int tx_enabled;         /* SET > Function > Transmit: OFF at power-on */
static int word_is(const char *a, const char *b);

static const char *const region_names[TXG_REGION_N] = {
    [TXG_REGION_US] = "us", [TXG_REGION_JP] = "jp", [TXG_REGION_UK] = "uk",
    [TXG_REGION_EU] = "eu", [TXG_REGION_NARROW] = "narrow",
};

static int region_ok(int r)
{
    return r >= 0 && r < TXG_REGION_N;
}

/* the plan in force: Japan's on a J radio; else the operator's choice, else
 * the radio's own */
static void region_update(void)
{
    int c = chosen, p = radio_plan;

    region = radio_jp ? TXG_REGION_JP : region_ok(c) ? c : region_ok(p) ? p : TXG_REGION_NARROW;
}

int tx_guard_region(void)
{
    return region;
}

const char *tx_guard_region_name(int r)
{
    return region_ok(r) ? region_names[r] : "?";
}

int tx_guard_region_of_name(const char *name)
{
    for (int r = 0; name && r < TXG_REGION_N; r++)
        if (word_is(name, region_names[r]))
            return r;
    return -1;
}

const struct tx_guard_band *tx_guard_plan(int r, int *n)
{
    switch (r) {
    case TXG_REGION_US:
        *n = tx_guard_n_bands;
        return tx_guard_bands;
    case TXG_REGION_JP:
        *n = tx_guard_n_bands_jp;
        return tx_guard_bands_jp;
    case TXG_REGION_UK:
        *n = tx_guard_n_bands_uk;
        return tx_guard_bands_uk;
    case TXG_REGION_EU:
        *n = tx_guard_n_bands_eu;
        return tx_guard_bands_eu;
    case TXG_REGION_NARROW:
        *n = tx_guard_n_bands_narrow;
        return tx_guard_bands_narrow;
    default:
        *n = 0;
        return 0;
    }
}

int tx_guard_plan_within(int a, int b)
{
    int na, nb;
    const struct tx_guard_band *pa = tx_guard_plan(a, &na), *pb = tx_guard_plan(b, &nb);

    if (!pa || !pb)
        return 0;
    for (int i = 0; i < na; i++) {
        int in = 0;

        /* inside ONE of b's: two of b's that meet would be counted as not
           covering it, the cautious side (no table here has any that meet) */
        for (int j = 0; j < nb && !in; j++)
            in = pa[i].lo >= pb[j].lo && pa[i].hi <= pb[j].hi;
        if (!in)
            return 0;
    }
    return 1;
}

int tx_guard_region_may(int r, int local)
{
    if (!region_ok(r))
        return -1;
    if (radio_jp && r != TXG_REGION_JP)
        return -1;
    if (r == region || tx_guard_plan_within(r, region))
        return 0;                       /* narrowing: from anywhere */
    if (!local || tx_enabled)
        return -1;                      /* widening: USB only, Transmit OFF */
    return 0;
}

int tx_guard_set_region(int r, int local)
{
    if (tx_guard_region_may(r, local))
        return -1;
    chosen = r;
    region_update();
    return 0;
}

void tx_guard_set_radio_plan(int r)
{
    radio_plan = region_ok(r) && r != TXG_REGION_JP ? r : TXG_REGION_NARROW;
    region_update();
}

int tx_guard_radio_plan(void)
{
    return radio_plan;
}

static const uint8_t saved_of[TXG_REGION_N] = {
    [TXG_REGION_US] = TXG_SAVED_US, [TXG_REGION_JP] = TXG_SAVED_JP, [TXG_REGION_UK] = TXG_SAVED_UK,
    [TXG_REGION_EU] = TXG_SAVED_EU, [TXG_REGION_NARROW] = TXG_SAVED_NARROW,
};

int tx_guard_region_saved(int r)
{
    return region_ok(r) ? saved_of[r] : TXG_SAVED_NONE;
}

int tx_guard_region_of_saved(int saved)
{
    for (int r = 0; r < TXG_REGION_N; r++)
        if (saved != TXG_SAVED_NONE && saved_of[r] == saved)
            return r;
    return -1;
}

void tx_guard_load_region(int saved)
{
    chosen = tx_guard_region_of_saved(saved);
    region_update();
}

void tx_guard_set_radio_jp(void)
{
    radio_jp = 1;
    region_update();
}

int tx_guard_radio_jp(void)
{
    return radio_jp;
}

/* --------------------------------------------- the master switch, ceiling */

static volatile int max_pct = TX_GUARD_MAX_POWER_DEFAULT;      /* ... > Max TX Power */
static void note_set(const char *head, const char *why);
static void sess_end_all(void);

/* ------------------------------------------------------ 4 m (tx_guard.h) */

static volatile int bench4m;            /* "tx bench4m on": RAM only, off at every start */

int tx_guard_in_4m(uint32_t lo, uint32_t hi)
{
    return lo <= hi && lo >= TX_GUARD_4M_LO && hi <= TX_GUARD_4M_HI;
}

int tx_guard_bench4m(int on, int local)
{
    if (!on) {
        bench4m = 0;
        return 0;
    }
    if (!local || tx_enabled || radio_jp)
        return -1;                      /* the USB console, Transmit OFF, not a J radio */
    bench4m = 1;
    note_set("4 m bench:", "on: dummy load, 1 % max");
    return 0;
}

int tx_guard_bench4m_on(void)
{
    return bench4m;
}

/* 4 m open without the bench: checked on the bench, and the UK plan */
static int four_m_open(void)
{
    return TX_GUARD_4M_CHECKED && region == TXG_REGION_UK && !radio_jp;
}

/* the emission of @mode at @hz wholly inside 4 m */
static int emission_in_4m(uint32_t hz, int mode, int digital)
{
    int32_t lo, hi;

    if (tx_guard_emission(mode, digital, hz, &lo, &hi))
        return 0;
    if (hz < (uint32_t)-lo || hz > 0xFFFFFFFFu - (uint32_t)hi)
        return 0;
    return tx_guard_in_4m(hz - (uint32_t)-lo, hz + (uint32_t)hi);
}

int tx_guard_enabled(void)
{
    return tx_enabled;
}

void tx_guard_set_enabled(int on)
{
    int was = tx_enabled;

    tx_enabled = on == 1;
    if (!tx_enabled)
        sess_end_all();                 /* Transmit OFF ends the three sessions' exceptions too */
    if (was && !tx_enabled && tx_guard_keyed_now())
        note_set("TX off:", why_text[TXG_TX_OFF]);  /* the radio task cuts it */
}

int tx_guard_enabled_of(int saved)
{
    return saved == TXG_ENABLE_ON;
}

int tx_guard_raw_ok(int local)
{
    /* never while keyed: a raw DAC or register write then (the drive DAC
       at 0xFF, say) stays for the whole transmission, round the Max TX
       Power cap that tx_poll only applies when its own drive changes */
    return local && tx_enabled && !tx_guard_keyed_now();
}

int tx_guard_max_power(void)
{
    return max_pct;
}

int tx_guard_set_max_power(int pct)
{
    if (pct < 1 || pct > 100)
        return -1;
    max_pct = pct;
    return 0;
}

int tx_guard_max_power_of(int saved)
{
    return saved >= 1 && saved <= 100 ? saved : TX_GUARD_MAX_POWER_DEFAULT;
}

int tx_guard_ceiling(void)
{
    int m = max_pct;

    if (m < 1 || m > 100)
        m = 1;                              /* never wider for a bad word: 1 %, not the default (100 %) */
    if (bench4m && m > TX_GUARD_4M_BENCH_PCT)
        m = TX_GUARD_4M_BENCH_PCT;          /* the 4 m bench check: 1 % on every band */
    return m < TX_GUARD_POWER_MAX_PCT ? m : TX_GUARD_POWER_MAX_PCT;
}

static volatile int hold;               /* TXG_HOLD_*: none at power-on */

void tx_guard_hold(int how)
{
    if (hold == TXG_HOLD_STUCK)
        return;                         /* until power-off */
    hold = how == TXG_HOLD_NONE || how == TXG_HOLD_WAIT ? how : TXG_HOLD_STUCK;
}

int tx_guard_held(void)
{
    return hold;
}

/* Each mode's emission around the frequency shown, Hz. Wider than the
 * signal (dsp/tx.c) so a small error stays inside:
 *   SSB: 300..2700 Hz audio on one side, taken as 0..3000; DSB (chosen
 *     in LSB or USB, tx_guard_set_dsb) on both sides, -3000..3000 on
 *     every band; FreeDV (an
 *     audio modem through USB's modulator, dsp/tx.c) as USB;
 *   CW, RTTY: a keyed carrier on the frequency; +-1000 Hz, room for the
 *     keying's sidebands and for a later CW offset by the pitch (<= 900);
 *   AM: 3 kHz audio both sides, +-5000;
 *   FM and the digital voice modes: 5 kHz deviation, 3 kHz audio
 *     (Carson: 16 kHz), +-8000; DMR/P25/NXDN/YSF/M17/D-STAR fit in that;
 *   the digital modulator in a non-DV mode (FT8): the tones 300..2650 Hz
 *     above the carrier in USB, taken as SSB; in FM (APRS's AFSK as the
 *     deviation) FM's, both sides of the carrier. */
#define SSB_W   3000
#define CW_W    1000
#define AM_W    5000
#define FM_W    8000
#define HF_TOP  30000000u

static volatile uint8_t dsb;            /* DSB chosen: tx_guard_set_dsb, below */

int tx_guard_emission(int mode, int digital, uint32_t hz, int32_t *lo, int32_t *hi)
{
    int both = !TX_GUARD_HF_SIDEBAND_CHECKED && hz < HF_TOP;

    if (digital && !RADIO_MODE_DV(mode) && mode != RADIO_WFM && mode != RADIO_FM)
        mode = mode == RADIO_LSB ? RADIO_LSB : RADIO_USB;
    if (dsb && (mode == RADIO_LSB || mode == RADIO_USB))
        both = 1;                       /* DSB: both sidebands, every band */
    switch (mode) {
    case RADIO_FDV:
    case RADIO_USB:
        *lo = both ? -SSB_W : 0;
        *hi = SSB_W;
        return 0;
    case RADIO_LSB:
        *lo = -SSB_W;
        *hi = both ? SSB_W : 0;
        return 0;
    case RADIO_CW:
    case RADIO_CWR:
    case RADIO_RTTY:
        *lo = -CW_W;
        *hi = CW_W;
        return 0;
    case RADIO_AM:
        *lo = -AM_W;
        *hi = AM_W;
        return 0;
    case RADIO_WFM:
        *lo = *hi = 0;
        return -1;                      /* broadcast receive only */
    default:
        if (mode == RADIO_FM || RADIO_MODE_DV(mode)) {
            *lo = -FM_W;
            *hi = FM_W;
            return 0;
        }
        *lo = *hi = 0;
        return -1;                      /* not a mode */
    }
}

int tx_guard_band_of(uint32_t lo, uint32_t hi)
{
    int n;
    const struct tx_guard_band *b = tx_guard_plan(radio_jp ? TXG_REGION_JP : region, &n);

    if (lo > hi)
        return -1;
    for (int i = 0; i < n; i++)
        if (lo >= b[i].lo && hi <= b[i].hi)
            return i;
    return -1;
}

int tx_guard_freq(uint32_t hz, int mode, int digital)
{
    int32_t lo, hi;

    if (tx_guard_emission(mode, digital, hz, &lo, &hi))
        return TXG_NO_MODE;
    /* the edges as unsigned Hz, without wrapping */
    if (hz < (uint32_t)-lo || hz > 0xFFFFFFFFu - (uint32_t)hi)
        return TXG_OUT_OF_BAND;
    /* Nothing transmits from 470 MHz up (the 800 MHz receive-only option)
     * or in the US cellular segments, whatever a band plan says
     * (rx800_tx_refused, tested in test_rx800). No plan here reaches above
     * 450 MHz, so the plans below already refuse it; this keeps it so if
     * one ever does. The whole emission, both edges. */
    if (rx800_tx_refused(hz - (uint32_t)-lo, hz + (uint32_t)hi))
        return TXG_OUT_OF_BAND;
    /* 4 m: the bench path (any plan but a J radio's), or the UK plan once
       bench-checked; the UK plan while locked says why */
    if (tx_guard_in_4m(hz - (uint32_t)-lo, hz + (uint32_t)hi)) {
        if (four_m_open() || (bench4m && !radio_jp))
            return TXG_OK;
        return region == TXG_REGION_UK && !radio_jp ? TXG_BENCH_4M : TXG_OUT_OF_BAND;
    }
    if (tx_guard_band_of(hz - (uint32_t)-lo, hz + (uint32_t)hi) < 0)
        return TXG_OUT_OF_BAND;
    return TXG_OK;
}

/* ------------------------------------------- automatic control (97.221) */

/* tx_guard.h has the reading and its sources */
const struct tx_guard_seg tx_guard_auto_segs[] = {
    {  50100000,  54000000, "6 m (97.305(c) data from 50.1)" },
    { 144100000, 148000000, "2 m (97.305(c) data from 144.1)" },
#if TX_GUARD_70CM_FROM_420
    { 420000000, 450000000, "70 cm" },
#else
    { 430000000, 450000000, "70 cm" },
#endif
};
const int tx_guard_n_auto_segs = (int)(sizeof tx_guard_auto_segs / sizeof tx_guard_auto_segs[0]);

const struct tx_guard_seg tx_guard_auto_keepout[] = {
    {  50000000,  50300000, "6 m CW, SSB, beacons" },
    { 144000000, 144300000, "2 m weak signal, beacons" },
    { 144380000, 144400000, "APRS 144.39" },
    { 145800000, 146000000, "2 m satellites" },
    { 432000000, 433000000, "70 cm weak signal, EME" },
    { 435000000, 438000000, "70 cm satellites" },
};
const int tx_guard_n_auto_keepout = (int)(sizeof tx_guard_auto_keepout / sizeof tx_guard_auto_keepout[0]);

static const char *const auto_text[TXG_AUTO_N] = {
    [TXG_AUTO_OK] = "automatic control allowed (97.221)",
    [TXG_AUTO_BELOW_6M] = "below 6 m: no automatic control",
    [TXG_AUTO_MODE] = "FM only",
    [TXG_AUTO_REGION] = "not the US plan: 97.221 is US law",
    [TXG_AUTO_OUTSIDE] = "outside the 97.221 segments",
    [TXG_AUTO_KEEPOUT] = "band plan keep-out (APRS, satellites, weak signal)",
};

const char *tx_guard_auto_text(int why)
{
    return why >= 0 && why < TXG_AUTO_N && auto_text[why] ? auto_text[why] : "?";
}

int tx_guard_auto_digital(uint32_t hz, int mode)
{
    int32_t lo, hi;
    uint32_t elo, ehi;
    int in = 0;

    if (hz < 50000000u)
        return TXG_AUTO_BELOW_6M;
    if (mode != RADIO_FM)
        return TXG_AUTO_MODE;
    if (region != TXG_REGION_US || radio_jp)
        return TXG_AUTO_REGION;
    if (tx_guard_freq(hz, mode, 1) != TXG_OK || tx_guard_emission(mode, 1, hz, &lo, &hi))
        return TXG_AUTO_OUTSIDE;
    elo = hz - (uint32_t)-lo;           /* tx_guard_freq: no wrap */
    ehi = hz + (uint32_t)hi;
    for (int i = 0; i < tx_guard_n_auto_segs; i++)
        in |= elo >= tx_guard_auto_segs[i].lo && ehi <= tx_guard_auto_segs[i].hi;
    if (!in)
        return TXG_AUTO_OUTSIDE;
    for (int i = 0; i < tx_guard_n_auto_keepout; i++)
        if (elo < tx_guard_auto_keepout[i].hi && ehi > tx_guard_auto_keepout[i].lo)
            return TXG_AUTO_KEEPOUT;
    return TXG_AUTO_OK;
}

/* ------------------------------------------------------------ the notes */

static struct {
    volatile unsigned seq, shown;       /* written by anyone, the gui task reads */
    char text[64];
} note;

static void note_set(const char *head, const char *why)
{
    format(note.text, sizeof note.text, "%s\n%s", head, why);
    __asm__ volatile("" ::: "memory");
    note.seq++;
}

int tx_guard_note(char *out, int size)
{
    unsigned s = note.seq;

    if (s == note.shown || size <= 0)
        return 0;
    note.shown = s;
    format(out, size, "%s", note.text);
    return 1;
}

/* --------------------------------------------------------------- keying */

static volatile struct {
    int keyed;                          /* between tx_guard_keyed(1) and (0) */
    int ptt;                            /* the PTT held, as last told */
    int swr_latch;                      /* SWR over 5:1 stopped one */
    int folded;                         /* this transmission held at MIN */
    int hi_fold, hi_trip;               /* passes in a row over 3:1, over 5:1 */
    int fast_hi;                        /* the interrupt's samples in a row over 5:1 */
    int fault;                          /* forced off by tx_guard_watch */
    unsigned beats, seen;               /* the heartbeat, and the last one the watch saw */
    int missed;                         /* watch calls in a row without a beat */
    uint32_t keyed_ms;                  /* this transmission so far */
    int tot_latch;                      /* the time-out timer stopped one */
    int temp_down, temp_stop;           /* stock's power-down and inhibit flags */
    int swr_src;                        /* whose keying the SWR latch stopped */
} st;
static volatile int tot_min = TX_GUARD_TOT_DEFAULT;
/* off at power-on (Bruce 2026-12-19: PTT Lock OFF by default; Transmit OFF
 * remains the master switch, and Max TX Power still holds the drive) */
static volatile int ptt_lock = 0;


/* the automatic-transmit watchdog: the radio task's alone, but for
 * @touch and @replied, written by any task (one word or byte each, so no
 * lock) */
static volatile struct {
    unsigned touch, touch_seen;         /* tx_guard_operator's count, the last taken */
    uint32_t idle_ms;                   /* since the last touch taken */
    int stopped;                        /* an automatic one ran to its limit: until a touch */
    int granted;                        /* the source of the last TXG_OK (tx_guard_keyed takes it) */
    int keyed_src;                      /* the transmission's now */
    uint8_t tries[TXG_SRC_N];           /* key-ups with no reply and no touch */
    uint8_t hour_n[TXG_SRC_N];          /* key-ups in this hour */
    uint8_t replied[TXG_SRC_N];         /* tx_guard_auto_reply, not taken yet */
    uint32_t since_ms[TXG_SRC_N];       /* since the last key-up */
    uint32_t hour_ms[TXG_SRC_N];        /* since this hour's first key-up */
    /* the three named session exceptions (tx_guard_exceptions): running;
       since its start or its last key-up */
    int sess[TXG_EXC_N];
    uint32_t sess_ms[TXG_EXC_N];
} au;

/* THE THREE NAMED SESSION EXCEPTIONS (tx_guard.h), and no others */
const struct tx_guard_exception tx_guard_exceptions[TXG_EXC_N] = {
    [TXG_EXC_ARDOP] = { "ARDOP", TXG_SRC_ARDOP, TX_GUARD_ARDOP_SESSION_PER_HOUR, 0,
                        TX_GUARD_ARDOP_TOUCH_MS, TX_GUARD_ARDOP_SESSION_IDLE_MS },
    [TXG_EXC_PCTX]  = { "PC TX via CAT", TXG_SRC_USBAUDIO, TX_GUARD_PCTX_SESSION_PER_HOUR, 1,
                        TX_GUARD_PCTX_TOUCH_MS, TX_GUARD_PCTX_SESSION_IDLE_MS },
    [TXG_EXC_XARA]  = { "XARA", TXG_SRC_XARA, TX_GUARD_XARA_SESSION_PER_HOUR, 0,
                        TX_GUARD_XARA_TOUCH_MS, TX_GUARD_XARA_SESSION_IDLE_MS },
};

/* the exception rule @k has (tx_guard_exceptions' index), -1 none */
static int exc_of(int k)
{
    for (int i = 0; i < TXG_EXC_N; i++)
        if (tx_guard_exceptions[i].src == k)
            return i;
    return -1;
}

int tx_guard_exception_of(int src)
{
    return src >= 0 && src < TXG_SRC_N ? exc_of(src) : -1;
}

/* docs/TX_WATCHDOG.md: the table, and why these numbers.
 *                      key_s tries /hour gap_s */
const struct tx_guard_rule tx_guard_rules[TXG_SRC_N] = {
    [TXG_SRC_MIC]    = {   0,  0,  0,   0 },    /* the TOT alone */
    [TXG_SRC_BT]     = {   0,  0,  0,   0 },
    [TXG_SRC_ASKED]  = {  31,  0,  0,   0 },    /* radio.c asks 30 at most */
    [TXG_SRC_KEY]    = {   0,  0,  0,   0 },    /* BK-IN, the paddle: the operator's, the TOT alone */
    [TXG_SRC_VOX]    = {   0,  0,  0,   0 },    /* VOX: the operator's speech, the TOT alone (as the mic PTT) */
    [TXG_SRC_AUTO]  = {  16,  3, 12,  60 },    /* not said: the strictest */
    [TXG_SRC_FT8]    = {  16,  5, 60,  14 },    /* 12.64 s of symbols; radio.c 14 s + 0.8 s tail */
    [TXG_SRC_WSPR]   = { 120,  5,  6, 230 },    /* 110.6 s; a slot free between, 20 % at most */
    [TXG_SRC_BEACON] = {   5, 10, 30,  60 },    /* a long APRS frame at 1200 bd, with TXDELAY */
    [TXG_SRC_DIGI]   = {   5,  0, 30,   0 },    /* no reply to wait for: the budget alone */
    [TXG_SRC_BBS]    = {  10,  5, 30,   3 },
    [TXG_SRC_CW]     = {  60,  5, 12,  60 },
    [TXG_SRC_WEB]    = {  31, 10, 60,   0 },    /* web PTT: web_ptt.c asks 30 at most; a person, so no gap */
    [TXG_SRC_RTTY]   = {  31,  5, 30,   3 },    /* a line of 63 at most; radio.c asks 30 at most */
    [TXG_SRC_PSK]    = {  31,  5, 30,   3 },    /* a line of 48 at most (PSK31 ~25 s); radio.c asks 30 at most */
    [TXG_SRC_HELL]   = {  31,  5, 30,   3 },    /* a line of 48 at most (~19 s at 2.5 a second); radio.c asks 30 */
    /* the antenna sweep: a step 1 s at most (sweep_tx.c lets go by 0.6 s);
       tries, the hour and the gap count SWEEPS (tx_guard_sweep_begin),
       the gap from the last one's end: 6 an hour, a minute's rest */
    [TXG_SRC_SWEEP]  = {   1,  5,  6,  60 },
    /* its ID: an 11-character call at 20 WPM is about 9 s; once a sweep */
    [TXG_SRC_SWEEP_ID] = { 20, 5,  6,   0 },
    [TXG_SRC_TBEACON] = {  5, 10, 12, 290 },    /* the timed beacon: every 5 min at most, 12 an hour, 10 without a touch */
    [TXG_SRC_FT4]    = {   8,  5, 60,   7 },    /* 5.04 s of symbols; asks 7 s; every other 7.5 s cycle */
    [TXG_SRC_SSTV]   = { 120,  5,  8, 240 },    /* Martin M1 115.2 s at most; asks 118; 4 min apart, 8 an hour */
    [TXG_SRC_JT65]   = {  51,  5, 30, 115 },    /* 46.8 s of symbols; asks 50; every other minute at most */
    [TXG_SRC_OLIVIA] = {  41,  5, 30,   3 },    /* a line in 8/250 about 33 s; asks 40; as FSK Hell's lines */
    [TXG_SRC_DVMEM]  = {  22,  3, 20,   5 },    /* a 20 s memory at most + the header and end; a press each */
    [TXG_SRC_DVREPLY] = {  4,  3, 10,  30 },    /* a header and ~1 s; armed only with the operator there */
    [TXG_SRC_FELD]   = {  31,  5, 30,   3 },    /* a line of 48 at most (~20 s at 2.5 a second); radio.c asks 30 */
    [TXG_SRC_DTMF]   = {  27,  5, 30,   3 },    /* 24 digits at 500 ms and 500 ms, lead and tail: 24.4 s; asks 26 */
    [TXG_SRC_VMEM]   = {  23,  5, 60,   3 },    /* a clip of 20 s at most, lead and tail; asks 22 */
    [TXG_SRC_ARDOP]  = {   9, 10, 60,   1 },    /* a frame: a 2 s leader and ~4 s at most; asks 8. 60/h as every automatic source,
                                                   240 in the operator's ARQ session (tx_guard_ardop_session) */
    [TXG_SRC_USBAUDIO] = { 31, 5, 60, 1 },  /* the PC's sound: one touch, one; asks 30 at most.
                                               240/h, no tries, in the operator's CAT session (tx_guard_pctx_session) */
    [TXG_SRC_XARA]   = {   9, 10, 60,   1 },    /* a frame; asks 8. As ARDOP's: 60/h, 240 in the operator's
                                                   XARA session (tx_guard_xara_session) */
    [TXG_SRC_JS8]    = {  27,  5, 60,   3 },    /* a frame: Slow's 25.3 s the longest, asks 27; 4 frames a touch at most */
    [TXG_SRC_HOTSPOT] = { 120, 10, 60, 0 },    /* a relayed call, 2 min at most; a reply is a call heard on RF; 60 an hour */
};

/* the antenna sweep: open between tx_guard_sweep_begin and _end */
static volatile struct {
    int open;
    int id_done;                        /* its ID granted */
    uint32_t air_ms;                    /* its key-down so far */
} sw;

static int sweep_src(int src)
{
    return src == TXG_SRC_SWEEP || src == TXG_SRC_SWEEP_ID;
}

static int rule_of(int src)
{
    return src >= 0 && src < TXG_SRC_N ? src : TXG_SRC_AUTO;
}
static volatile int auto_min = TX_GUARD_AUTO_MIN_DEFAULT;
static volatile int bbs_auto;           /* the BBS's AUTO ON: its answers need no touch (tx_guard.h) */
static volatile int hs_unattended;      /* the hotspot's relay may key with no touch (tx_guard.h) */

void tx_guard_hotspot_unattended(int on)
{
    hs_unattended = on == 1;
}

int tx_guard_hotspot_unattended_on(void)
{
    return hs_unattended;
}

static uint32_t add_sat(uint32_t a, uint32_t b)
{
    return a + b < a ? 0xFFFFFFFFu : a + b;
}

int tx_guard_auto_min(void)
{
    return auto_min;
}

void tx_guard_set_auto_min(int min)
{
    auto_min = min <= 0 ? TX_GUARD_AUTO_MIN_DEFAULT : min > TX_GUARD_AUTO_MIN_MAX ? TX_GUARD_AUTO_MIN_MAX : min;
}

void tx_guard_operator(void)
{
    au.touch++;
}

uint32_t tx_guard_touches(void)
{
    return au.touch;
}

void tx_guard_auto_used(int src, int *tries, int *hour_n)
{
    int ok = src >= 0 && src < TXG_SRC_N && TXG_SRC_AUTOMATIC(src);

    if (tries)
        *tries = ok ? au.tries[src] : 0;
    if (hour_n)
        *hour_n = ok ? au.hour_n[src] : 0;
}

static void sess_end_all(void)
{
    for (int i = 0; i < TXG_EXC_N; i++)
        au.sess[i] = 0;
}

/* exception @i's session: (1) begun by the operator's touch, (0) over */
static int exc_session(int i, int on)
{
    if (!on) {
        au.sess[i] = 0;
        return TXG_OK;
    }
    if (!tx_enabled)
        return TXG_TX_OFF;
    if (!tx_guard_touched_within(tx_guard_exceptions[i].touch_ms))
        return TXG_NO_OPERATOR;         /* the operator's own CONNECT or CAT ON, a hand on the panel */
    au.sess_ms[i] = 0;
    au.sess[i] = 1;
    return TXG_OK;
}

int tx_guard_ardop_session(int on)
{
    return exc_session(TXG_EXC_ARDOP, on);
}

int tx_guard_pctx_session(int on)
{
    return exc_session(TXG_EXC_PCTX, on);
}

int tx_guard_xara_session(int on)
{
    return exc_session(TXG_EXC_XARA, on);
}

int tx_guard_ardop_in_session(void)
{
    return au.sess[TXG_EXC_ARDOP] && tx_enabled;
}

int tx_guard_pctx_in_session(void)
{
    return au.sess[TXG_EXC_PCTX] && tx_enabled;
}

int tx_guard_xara_in_session(void)
{
    return au.sess[TXG_EXC_XARA] && tx_enabled;
}

int tx_guard_per_hour(int src)
{
    int k = rule_of(src);

    if (exc_of(k) >= 0 && au.sess[exc_of(k)] && tx_enabled)
        return tx_guard_exceptions[exc_of(k)].per_hour;     /* a named exception (tx_guard.h) */
    return tx_guard_rules[k].per_hour;
}

int tx_guard_tries(int src)
{
    int k = rule_of(src);

    if (exc_of(k) >= 0 && tx_guard_exceptions[exc_of(k)].no_tries && au.sess[exc_of(k)] && tx_enabled)
        return 0;                       /* PC TX via CAT in its session: no touch a frame */
    return tx_guard_rules[k].tries;
}

void tx_guard_auto_reply(int src)
{
    if (src >= 0 && src < TXG_SRC_N && TXG_SRC_AUTOMATIC(src))
        au.replied[src] = 1;
}

/* a touch since the last look: the time starts again, every source's
 * tries too; a reply: that source's tries */
static void take_touch(void)
{
    unsigned t = au.touch;

    for (int k = 0; k < TXG_SRC_N; k++)
        if (au.replied[k]) {
            au.replied[k] = 0;
            au.tries[k] = 0;
        }
    if (t == au.touch_seen)
        return;
    au.touch_seen = t;
    au.idle_ms = 0;
    au.stopped = 0;
    for (int k = 0; k < TXG_SRC_N; k++)
        au.tries[k] = 0;
}

void tx_guard_clock(uint32_t ms)
{
    take_touch();
    au.idle_ms = add_sat(au.idle_ms, ms);
    for (int i = 0; i < TXG_EXC_N; i++) {
        if (!au.sess[i])
            continue;
        au.sess_ms[i] = add_sat(au.sess_ms[i], ms);     /* a session never ended: over by itself */
        if (au.sess_ms[i] >= tx_guard_exceptions[i].idle_ms || !tx_enabled)
            au.sess[i] = 0;
    }
    for (int k = 0; k < TXG_SRC_N; k++) {
        au.since_ms[k] = add_sat(au.since_ms[k], ms);
        if (!au.hour_n[k])
            continue;
        au.hour_ms[k] = add_sat(au.hour_ms[k], ms);
        if (au.hour_ms[k] >= 3600000u)
            au.hour_n[k] = 0;           /* the hour is over */
    }
}

uint32_t tx_guard_idle_ms(void)
{
    return au.idle_ms;
}

int tx_guard_ask_max(int src)
{
    return src == TXG_SRC_WSPR || src == TXG_SRC_SSTV || src == TXG_SRC_JT65 || src == TXG_SRC_OLIVIA ||
           src == TXG_SRC_HOTSPOT ? tx_guard_rules[src].key_s : TX_GUARD_ASK_MAX_S;
}

int tx_guard_ask_s(int src, int sec)
{
    int max = tx_guard_ask_max(src);

    return sec < max ? sec : max;
}

int tx_guard_touched_within(uint32_t ms)
{
    return au.touch != au.touch_seen || au.idle_ms <= ms;
}

void tx_guard_bbs_auto(int on)
{
    bbs_auto = on != 0;
}

int tx_guard_bbs_auto_on(void)
{
    return bbs_auto;
}

/* the watchdog's one exception (tx_guard.h): the BBS answering under
 * AUTO, inside the 97.221 segments, 6 m and up, FM */
static int bbs_auto_excepted(int src, uint32_t hz, int mode)
{
    return src == TXG_SRC_BBS && bbs_auto && tx_guard_auto_digital(hz, mode) == TXG_AUTO_OK;
}

/* TXG_OK, or why the automatic source @src may not key now on @hz in @mode */
static int auto_check(int src, uint32_t hz, int mode)
{
    int k = rule_of(src);
    const struct tx_guard_rule *r = &tx_guard_rules[k];

    take_touch();
    if (au.stopped || (au.idle_ms >= (uint32_t)auto_min * 60000u && !bbs_auto_excepted(src, hz, mode) &&
                       !(k == TXG_SRC_HOTSPOT && hs_unattended)))
        return TXG_NO_OPERATOR;
    if (tx_guard_tries(k) && au.tries[k] >= tx_guard_tries(k))
        return TXG_NO_REPLY;
    if (r->per_hour && au.hour_n[k] >= tx_guard_per_hour(k))
        return TXG_BUDGET;
    if (au.since_ms[k] < r->gap_s * 1000u)
        return TXG_TOO_SOON;
    return TXG_OK;
}

/* TXG_OK, or why the sweep's @src may not key now: the watchdog's
 * operator first, as auto_check; then inside an open sweep only, its air
 * time (the steps), its ID once */
static int sweep_check(int src)
{
    take_touch();
    if (au.stopped || au.idle_ms >= (uint32_t)auto_min * 60000u)
        return TXG_NO_OPERATOR;
    if (!sw.open)
        return TXG_LOCKED;
    if (src == TXG_SRC_SWEEP_ID)
        return sw.id_done ? TXG_LOCKED : TXG_OK;
    return sw.air_ms >= TX_GUARD_SWEEP_AIR_MS ? TXG_BUDGET : TXG_OK;
}

/* automatic source @src keys: counted */
static void auto_count(int src)
{
    int k = rule_of(src);

    if (au.tries[k] < 0xFF)
        au.tries[k]++;
    if (!au.hour_n[k])
        au.hour_ms[k] = 0;              /* this hour starts now */
    if (au.hour_n[k] < 0xFF)
        au.hour_n[k]++;
    au.since_ms[k] = 0;
    if (exc_of(k) >= 0)
        au.sess_ms[exc_of(k)] = 0;      /* the session alive */
}

int tx_guard_latched(void)
{
    if (st.fault)
        return TXG_FAULT;
    if (st.temp_stop)
        return TXG_HOT;
    if (st.swr_latch)
        return TXG_HIGH_SWR;
    if (st.tot_latch)
        return TXG_TIME_OUT;
    return TXG_OK;
}

int tx_guard_ptt_lock(void)
{
    return ptt_lock;
}

void tx_guard_set_ptt_lock(int on)
{
    ptt_lock = on != 0;
}

/* Busy Lockout: OFF at power-on (.bss) until the settings say, and the
 * channel quiet until radio.c says otherwise */
static volatile uint8_t bcl_on, bcl_busy;

int tx_guard_bcl_of(uint8_t saved)
{
    return saved == TXG_BCL_SAVED_ON;
}

void tx_guard_set_bcl(int on)
{
    bcl_on = on != 0;
}

int tx_guard_bcl(void)
{
    return bcl_on;
}

void tx_guard_set_busy(int busy)
{
    bcl_busy = busy != 0;
}

int tx_guard_busy(void)
{
    return bcl_busy;
}

/* the Open705 test FPGA: both 0 at power-on (.bss) and tx_guard_init */
static volatile uint8_t test_fpga;      /* the radio runs on it */
static volatile uint8_t test_fpga_ok;   /* the operator allowed transmit on it, this start */

void tx_guard_test_fpga(int running)
{
    test_fpga_ok = 0;                   /* asked again every time */
    test_fpga = running != 0;
}

int tx_guard_test_fpga_state(void)
{
    return !test_fpga ? TXG_FPGA_STOCK : test_fpga_ok ? TXG_FPGA_ALLOWED : TXG_FPGA_REFUSED;
}

/* ISB chosen (ssb_rx.c): LSB and USB refused. 0 at power-on (.bss) and tx_guard_init */
static volatile uint8_t rx_only;

void tx_guard_set_rx_only(int on)
{
    rx_only = on != 0;
}

int tx_guard_rx_only(void)
{
    return rx_only;
}

int tx_guard_rx_only_mode(int mode)
{
    return rx_only && (mode == RADIO_LSB || mode == RADIO_USB);
}

/* DSB chosen (ssb_rx.c): LSB and USB counted both sides, their data refused.
 * The byte is above tx_guard_emission. 0 at power-on (.bss) and tx_guard_init */
void tx_guard_set_dsb(int on)
{
    dsb = on != 0;
}

int tx_guard_dsb(void)
{
    return dsb;
}

int tx_guard_dsb_mode(int mode)
{
    return dsb && (mode == RADIO_LSB || mode == RADIO_USB);
}

/* a receive-only page has the receiver: everything refused. 0 at power-on (.bss) and tx_guard_init */
static volatile uint8_t rx_page;

void tx_guard_set_rx_page(int on)
{
    rx_page = on != 0;
}

int tx_guard_rx_page(void)
{
    return rx_page;
}

/* a code plug channel picked (tx_guard.h): where the radio is, the ranges
 * refused, the channels picked, a pick under way. 0 at power-on (.bss) and
 * tx_guard_init */
static struct {
    volatile uint32_t dial;             /* the radio's frequency as shown (radio.c set_at) */
    volatile uint32_t next;             /* the pick under way: its frequency */
    volatile unsigned seq;              /* its request's radio_want_seq (asked) */
    volatile uint8_t wait, asked, failed;
    volatile uint32_t id;               /* what a key-up would send now, FM or DV (tx_guard_cp_sends) */
    volatile unsigned rev;              /* the locks or the channels changed (cp_state.c saves them) */
    volatile uint32_t miss;             /* the channel whose key-up was refused last: its frequency */
    uint32_t lock[TXG_CP_LOCKS];        /* the newest first, 0 free: kHz from << 13 | kHz long, or TXG_CP_HOLD */
    struct tx_guard_cp_ch ch[TXG_CP_CHANS];     /* the newest first, hz 0 free */
} cp;

#define CP_LEN_BITS 13
#define CP_LEN_MAX  ((1u << CP_LEN_BITS) - 1)
#define CP_LO(w)    (((w) >> CP_LEN_BITS) * 1000u)
#define CP_HI(w)    (((w) >> CP_LEN_BITS) * 1000u + ((w) & CP_LEN_MAX) * 1000u)
#define CP_ON_HZ    2500u               /* this near a picked channel is on it: half the closest raster (5 kHz) */
#define WFM_W       100000

/* half of what @mode takes, Hz: at least the wider side of its emission */
static uint32_t cp_half(int mode, int digital)
{
    int32_t lo, hi;

    if (mode == RADIO_WFM)
        return WFM_W;
    if (tx_guard_emission(mode, digital, 0, &lo, &hi))
        return FM_W;
    return (uint32_t)(-lo > hi ? -lo : hi);
}

/* a plan of some region, or 4 m, has something of @lo..@hi */
static int cp_in_a_plan(uint32_t lo, uint32_t hi)
{
    if (lo <= 70500000u && hi >= 69900000u)
        return 1;
    for (int r = 0; r < TXG_REGION_N; r++) {
        int n;
        const struct tx_guard_band *b = tx_guard_plan(r, &n);

        for (int i = 0; i < n; i++)
            if (lo <= b[i].hi && hi >= b[i].lo)
                return 1;
    }
    return 0;
}

/* lock @i taken out, those after it moved up */
static void cp_drop(uint32_t *l, int n, int i)
{
    for (; i < n - 1; i++)
        l[i] = l[i + 1];
    l[n - 1] = 0;
}

/* the list full: never one let go that a key-up could use. The oldest out
 * of every region's plan first (refused there whatever is asked); else the
 * two nearest made one, what lies between them refused too; too far apart
 * for that: everything */
static void cp_make_room(uint32_t *l, int n)
{
    uint32_t best = 0xFFFFFFFFu;
    int a = 0, b = 1;

    for (int i = n - 1; i >= 0; i--)
        if (!cp_in_a_plan(CP_LO(l[i]), CP_HI(l[i]))) {
            cp_drop(l, n, i);
            return;
        }
    for (int i = 0; i < n; i++)
        for (int k = i + 1; k < n; k++) {
            uint32_t lo = CP_LO(l[i]) < CP_LO(l[k]) ? CP_LO(l[i]) : CP_LO(l[k]);
            uint32_t hi = CP_HI(l[i]) > CP_HI(l[k]) ? CP_HI(l[i]) : CP_HI(l[k]);

            if (hi - lo < best) {
                best = hi - lo;
                a = i;
                b = k;
            }
        }
    if (best / 1000u > CP_LEN_MAX) {
        memset(l, 0, (unsigned)n * sizeof l[0]);
        l[0] = TXG_CP_HOLD;
        return;
    }
    l[a] = (CP_LO(l[a]) < CP_LO(l[b]) ? CP_LO(l[a]) : CP_LO(l[b])) / 1000u << CP_LEN_BITS | best / 1000u;
    cp_drop(l, n, b);
}

/* tx_guard_cp_deny's, in the caller's critical section */
static void cp_deny(uint32_t hz, int mode)
{
    uint32_t l[TXG_CP_LOCKS + 1], half = cp_half(mode, 0), lo, len;

    lo = (hz > half ? hz - half : 0) / 1000u;
    len = (hz + half + 999u) / 1000u - lo;
    for (int i = 0; i < TXG_CP_LOCKS; i++)
        if (cp.lock[i] == TXG_CP_HOLD ||
            (cp.lock[i] && CP_LO(cp.lock[i]) <= lo * 1000u && CP_HI(cp.lock[i]) >= (lo + len) * 1000u))
            return;                     /* refused there already */
    cp.rev++;
    for (int i = 0; i < TXG_CP_LOCKS; i++)      /* one the new one covers: the new one's, so UNLOCK is asked once */
        while (cp.lock[i] && CP_LO(cp.lock[i]) >= lo * 1000u && CP_HI(cp.lock[i]) <= (lo + len) * 1000u)
            cp_drop(cp.lock, TXG_CP_LOCKS, i);
    l[0] = lo << CP_LEN_BITS | len;
    for (int i = 0; i < TXG_CP_LOCKS; i++)
        l[i + 1] = cp.lock[i];
    if (l[TXG_CP_LOCKS])
        cp_make_room(l, TXG_CP_LOCKS + 1);
    for (int i = 0; i < TXG_CP_LOCKS; i++)
        cp.lock[i] = l[i];
}

void tx_guard_cp_deny(uint32_t hz, int mode)
{
    taskENTER_CRITICAL();
    cp_deny(hz, mode);
    taskEXIT_CRITICAL();
}

void tx_guard_cp_hold(void)
{
    taskENTER_CRITICAL();
    memset(cp.lock, 0, sizeof cp.lock);
    cp.lock[0] = TXG_CP_HOLD;
    cp.rev++;
    taskEXIT_CRITICAL();
}

static void cp_ch_drop(int i)
{
    for (; i < TXG_CP_CHANS - 1; i++)
        cp.ch[i] = cp.ch[i + 1];
    memset(&cp.ch[TXG_CP_CHANS - 1], 0, sizeof cp.ch[0]);
}

void tx_guard_cp_channel(const struct tx_guard_cp_ch *c)
{
    taskENTER_CRITICAL();
    for (int i = 0; i < TXG_CP_CHANS; i++)      /* the same frequency: the newest pick's */
        if (cp.ch[i].hz == c->hz)
            cp_ch_drop(i--);
        else if (!cp.ch[i].hz)
            break;
    /* the last one simplex below 28 MHz: no shift, tone or code there to
       remember, the frequency the operator's again */
    if (cp.ch[0].hz && cp.ch[0].hz < 28000000u && cp.ch[0].tx_hz == cp.ch[0].hz && !cp.ch[0].id)
        cp_ch_drop(0);
    /* full: the oldest's shift will not be known any more, so nothing is
       sent there at all, rather than on the band's */
    if (cp.ch[TXG_CP_CHANS - 1].hz)
        cp_deny(cp.ch[TXG_CP_CHANS - 1].hz, (int)cp.ch[TXG_CP_CHANS - 1].mode);
    for (int i = TXG_CP_CHANS - 1; i > 0; i--)
        cp.ch[i] = cp.ch[i - 1];
    cp.ch[0] = *c;
    cp.rev++;
    taskEXIT_CRITICAL();
}

static uint32_t cp_apart(uint32_t a, uint32_t b)
{
    return a > b ? a - b : b - a;
}

static int cp_at(uint32_t hz, struct tx_guard_cp_ch *c)
{
    uint32_t best = CP_ON_HZ + 1;

    if (!hz)
        return TXG_CP_OFF;
    for (int i = 0; i < TXG_CP_CHANS && cp.ch[i].hz; i++)
        if (cp_apart(hz, cp.ch[i].hz) < best) {
            best = cp_apart(hz, cp.ch[i].hz);
            *c = cp.ch[i];
        }
    if (best <= CP_ON_HZ)
        return TXG_CP_ON;
    if (cp.ch[0].hz && cp.ch[0].tx_hz && cp_apart(hz, cp.ch[0].tx_hz) <= CP_ON_HZ) {
        *c = cp.ch[0];
        return TXG_CP_INPUT;
    }
    return TXG_CP_OFF;
}

int tx_guard_cp_at(uint32_t hz, struct tx_guard_cp_ch *c)
{
    int r;

    taskENTER_CRITICAL();
    r = cp_at(hz, c);
    taskEXIT_CRITICAL();
    return r;
}

void tx_guard_cp_sends(uint32_t id)
{
    cp.id = id;
}

int tx_guard_cp_asks(void)
{
    struct tx_guard_cp_ch c;

    return tx_guard_cp_at(cp.dial, &c) != TXG_CP_OFF;
}

void tx_guard_cp_pick(uint32_t hz)
{
    taskENTER_CRITICAL();
    cp.next = hz;
    cp.asked = cp.failed = 0;
    cp.wait = 1;                        /* every key-up refused from here until carried out */
    taskEXIT_CRITICAL();
}

void tx_guard_cp_asked(unsigned seq)
{
    taskENTER_CRITICAL();
    if (cp.wait) {
        cp.seq = seq;
        cp.asked = 1;
    }
    taskEXIT_CRITICAL();
}

void tx_guard_set_dial(uint32_t shown)
{
    cp.dial = shown;                    /* one word, no RTOS call: BOOT.BIN links radio.c without one */
}

void tx_guard_cp_tuned(unsigned done)
{
    taskENTER_CRITICAL();
    if (cp.wait && cp.asked && (int)(done - cp.seq) >= 0) {
        cp.asked = 0;
        if (cp.dial == cp.next)
            cp.wait = 0;                /* there: the channel's own rules now */
        else
            cp.failed = 1;              /* refused, or a later request took the radio elsewhere: still every
                                           key-up refused, until what the pick set is put back (cp_tune.c) */
    }
    taskEXIT_CRITICAL();
}

int tx_guard_cp_failed(void)
{
    return cp.failed;
}

void tx_guard_cp_chans(struct tx_guard_cp_ch *ch)
{
    taskENTER_CRITICAL();
    memcpy(ch, cp.ch, sizeof cp.ch);
    taskEXIT_CRITICAL();
}

void tx_guard_cp_back(const struct tx_guard_cp_ch *ch)
{
    taskENTER_CRITICAL();
    if (cp.failed) {
        memcpy(cp.ch, ch, sizeof cp.ch);
        cp.rev++;
        cp.failed = cp.wait = 0;
    }
    taskEXIT_CRITICAL();
}

void tx_guard_cp_put(const struct tx_guard_cp_saved *s)
{
    taskENTER_CRITICAL();
    memset(cp.lock, 0, sizeof cp.lock);
    for (int i = 0, n = 0; i < TXG_CP_LOCKS; i++)
        if (s->lock[i])
            cp.lock[n++] = s->lock[i];
    memset(cp.ch, 0, sizeof cp.ch);
    for (int i = 0, n = 0; i < TXG_CP_CHANS; i++)
        if (s->ch[i].hz)
            cp.ch[n++] = s->ch[i];
    cp.rev++;
    taskEXIT_CRITICAL();
}

unsigned tx_guard_cp_get(struct tx_guard_cp_saved *s)
{
    unsigned rev;

    taskENTER_CRITICAL();
    memcpy(s->lock, cp.lock, sizeof s->lock);
    memcpy(s->ch, cp.ch, sizeof s->ch);
    rev = cp.rev;
    taskEXIT_CRITICAL();
    return rev;
}

unsigned tx_guard_cp_rev(void)
{
    return cp.rev;
}

int tx_guard_cp_any(void)
{
    return cp.lock[0] || cp.ch[0].hz || cp.wait;
}

/* @hz inside lock @w, for something @half Hz wide each side */
static int cp_in(uint32_t w, uint32_t hz, uint32_t half)
{
    uint32_t mid = (CP_HI(w) - CP_LO(w)) / 2, e = half > mid ? half - mid : 0;

    return w == TXG_CP_HOLD || (w && hz + e >= CP_LO(w) && hz <= CP_HI(w) + e);
}

static int cp_lock_at(uint32_t hz, uint32_t half)
{
    for (int i = 0; i < TXG_CP_LOCKS; i++)
        if (cp.lock[i] == TXG_CP_HOLD || (hz && cp_in(cp.lock[i], hz, half)))
            return i;
    return -1;
}

int tx_guard_cp_locked(uint32_t hz, int mode)
{
    int i;

    taskENTER_CRITICAL();
    i = cp_lock_at(hz, cp_half(mode, 0));
    taskEXIT_CRITICAL();
    return i >= 0;
}

/* what UNLOCK would let go: the lock the radio is on; else the channel it
 * is on, if its key-up was refused last; else the newest lock */
static int cp_target(uint32_t *lo, uint32_t *hi, int *i)
{
    struct tx_guard_cp_ch c;

    *i = cp_lock_at(cp.dial, 0);
    if (*i < 0 && cp.miss && cp_at(cp.dial, &c) != TXG_CP_OFF && c.hz == cp.miss) {
        for (*i = 0; cp.ch[*i].hz != c.hz;)
            ++*i;
        *lo = *hi = c.hz;
        return TXG_CP_U_CHANNEL;
    }
    if (*i < 0)
        *i = 0;
    if (!cp.lock[*i])
        return TXG_CP_U_NONE;
    if (cp.lock[*i] == TXG_CP_HOLD) {
        *lo = 0;
        *hi = 0xFFFFFFFFu;
        return TXG_CP_U_ALL;
    }
    *lo = CP_LO(cp.lock[*i]);
    *hi = CP_HI(cp.lock[*i]);
    return TXG_CP_U_LOCK;
}

int tx_guard_cp_unlocks(uint32_t *lo, uint32_t *hi)
{
    int r, i;

    *lo = *hi = 0;
    taskENTER_CRITICAL();
    r = cp_target(lo, hi, &i);
    taskEXIT_CRITICAL();
    return r;
}

int tx_guard_cp_unlock(uint32_t lo, uint32_t hi)
{
    uint32_t l = 0, h = 0;
    int r = -1, what, i;

    taskENTER_CRITICAL();
    what = cp_target(&l, &h, &i);
    if (!cp.wait && what != TXG_CP_U_NONE && l == lo && h == hi) {
        if (what == TXG_CP_U_CHANNEL)
            cp_ch_drop(i);
        else
            cp_drop(cp.lock, TXG_CP_LOCKS, i);
        cp.miss = 0;
        cp.rev++;
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

int tx_guard_cp_overlaps(uint32_t lo, uint32_t hi)
{
    int r = 0;

    taskENTER_CRITICAL();
    for (int i = 0; i < TXG_CP_LOCKS; i++)
        r |= cp.lock[i] && CP_LO(cp.lock[i]) <= hi && CP_HI(cp.lock[i]) >= lo;
    taskEXIT_CRITICAL();
    return r;
}

uint32_t tx_guard_cp_lock(void)
{
    uint32_t lo, hi, r = 0;
    int i;

    taskENTER_CRITICAL();
    i = cp_lock_at(cp.dial, 0);
    lo = cp.lock[i < 0 ? 0 : i];
    if (lo) {
        hi = CP_HI(lo);
        r = lo == TXG_CP_HOLD ? lo : CP_LO(lo) + (hi - CP_LO(lo)) / 2;
    }
    taskEXIT_CRITICAL();
    return r;
}

int tx_guard_cp_waiting(void)
{
    return cp.wait;
}

int tx_guard_cp_refuses(uint32_t tx_hz, int mode, int digital)
{
    uint32_t half = cp_half(mode, digital);
    struct tx_guard_cp_ch c;
    int r, on;

    taskENTER_CRITICAL();
    r = cp.wait || cp_lock_at(cp.dial, half) >= 0 || cp_lock_at(tx_hz, half) >= 0;
    if (!r && (on = cp_at(cp.dial, &c)) != TXG_CP_OFF) {
        /* on a channel: there and as it says, or not at all */
        uint32_t want = on == TXG_CP_INPUT ? cp.dial : cp.dial + (c.tx_hz - c.hz);

        r = tx_hz != want || ((mode == RADIO_FM || RADIO_MODE_DV(mode)) &&
                              (c.mode != (uint32_t)mode || c.id != cp.id));
        cp.miss = r ? c.hz : 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

/* FreeDV unlocked from the USB console (gen_tx_unlock). 0 at power-on (.bss) and tx_guard_init */
static volatile uint8_t fdv_open;

void tx_guard_set_fdv_open(int on)
{
    fdv_open = on != 0;
}

int tx_guard_fdv_locked(void)
{
    return !GEN_TX_BENCH_FDV && !fdv_open;
}

int tx_guard_test_fpga_allow(int yes)
{
    if (!yes) {
        test_fpga_ok = 0;
        return 0;
    }
    if (!test_fpga || st.keyed || st.ptt)
        return -1;
    test_fpga_ok = 1;
    return 0;
}

int tx_guard_tot_min(void)
{
    return tot_min;
}

void tx_guard_set_tot(int min)
{
    tot_min = min <= 0 ? TX_GUARD_TOT_DEFAULT : min > TX_GUARD_TOT_MAX ? TX_GUARD_TOT_MAX : min;
}

int tx_guard_elapse(uint32_t ms)
{
    uint32_t limit = (uint32_t)tot_min * 60000u, own = tx_guard_rules[rule_of(au.keyed_src)].key_s * 1000u;

    if (!st.keyed)
        return TXG_OK;
    if (own && own < limit)
        limit = own;                    /* the source's own key-down limit */
    st.keyed_ms = add_sat(st.keyed_ms, ms);
    if (sw.open && sweep_src(au.keyed_src))
        sw.air_ms = add_sat(sw.air_ms, ms);     /* the sweep's time on the air */
    if (st.keyed_ms < limit)
        return TXG_OK;
    if (!st.tot_latch) {
        st.tot_latch = 1;
        if (TXG_SRC_AUTOMATIC(au.keyed_src))
            au.stopped = 1;             /* gone wrong: no more until the operator */
        note_set("TX off:", tx_guard_why_text(TXG_TIME_OUT));
    }
    return TXG_TIME_OUT;
}

void tx_guard_beat(void)
{
    st.beats++;
}

int tx_guard_watch(void)
{
    unsigned b = st.beats;

    if (!st.keyed || b != st.seen) {
        st.seen = b;
        st.missed = 0;
        return 0;
    }
    if (++st.missed < TX_GUARD_WATCH_TICKS || st.fault)
        return 0;
    st.fault = 1;
    note_set("TX off:", tx_guard_why_text(TXG_FAULT));
    return 1;
}

/* tx_guard_may_key's refusals, each source's (tx_guard_refusals) */
static struct {
    volatile unsigned n[TXG_SRC_N];
    volatile uint8_t why[TXG_SRC_N];
} refused;

unsigned tx_guard_refusals(int src, int *why)
{
    unsigned n;

    if (src < 0 || src >= TXG_SRC_N) {
        *why = TXG_OK;
        return 0;
    }
    n = refused.n[src];
    __asm__ volatile("" ::: "memory");
    *why = n ? refused.why[src] : TXG_OK;
    return n;
}

int tx_guard_vox_mode(int mode, int digital)
{
    return !digital && (mode == RADIO_LSB || mode == RADIO_USB || mode == RADIO_AM || mode == RADIO_FM);
}

int tx_guard_may_key(int src, uint32_t hz, int mode, int digital)
{
    int why = !tx_enabled ? TXG_TX_OFF          /* the master switch first, for every source */
              : hold != TXG_HOLD_NONE ? TXG_REGION
              : test_fpga && !test_fpga_ok ? TXG_TEST_FPGA
              : tx_guard_rx_only_mode(mode) ? TXG_RX_ONLY       /* ISB: receive only */
              : digital && tx_guard_dsb_mode(mode) ? TXG_DSB_DATA   /* DSB: voice only */
              : rx_page ? TXG_RX_PAGE                           /* POCSAG, AIS, dPMR: receive only */
              : tx_guard_cp_refuses(hz, mode, digital) ? TXG_CP_RX_ONLY  /* a code plug channel (tx_guard.h) */
              : mode == RADIO_FDV && tx_guard_fdv_locked() ? TXG_LOCKED     /* FreeDV: bench lock */
              : src == TXG_SRC_VOX && !tx_guard_vox_mode(mode, digital) ? TXG_VOX_MODE  /* VOX: voice only */
              : (src == TXG_SRC_MIC || src == TXG_SRC_BT || src == TXG_SRC_KEY || src == TXG_SRC_VOX) && ptt_lock
                ? TXG_PTT_LOCK
              : tx_guard_latched();

    if (why == TXG_OK && TXG_SRC_AUTOMATIC(src))
        why = sweep_src(src) ? sweep_check(src) : auto_check(src, hz, mode);
    if (why == TXG_OK)
        why = tx_guard_freq(hz, mode, digital);
    if (why == TXG_OK && TXG_SRC_AUTOMATIC(src) && !four_m_open() && emission_in_4m(hz, mode, digital))
        why = TXG_BENCH_4M;             /* the bench path: the operator's own keying only */
    if (why == TXG_OK && bcl_on && bcl_busy && (mode == RADIO_FM || RADIO_MODE_DV(mode)))
        why = TXG_BUSY;                 /* Busy Lockout: last, so only a yes becomes a no */
    if (why != TXG_OK) {
        note_set("TX refused:", tx_guard_why_text(why));
        if (src >= 0 && src < TXG_SRC_N) {
            refused.why[src] = (uint8_t)why;
            __asm__ volatile("" ::: "memory");  /* the why before the count */
            refused.n[src]++;
        }
    } else {
        au.granted = src;               /* the next key-up's */
        if (src == TXG_SRC_SWEEP_ID)
            sw.id_done = 1;             /* once a sweep */
        else if (TXG_SRC_AUTOMATIC(src) && !sweep_src(src))
            auto_count(src);            /* the sweep's steps: counted as one sweep, at its begin */
    }
    return why;
}

int tx_guard_keyed_src(void)
{
    return st.keyed ? au.keyed_src : -1;
}

void tx_guard_keyed(int on)
{
    if (on) {
        au.keyed_src = au.granted;
        st.folded = 0;
        st.hi_fold = st.hi_trip = 0;
        st.fast_hi = 0;
        st.keyed_ms = 0;
    }
    st.keyed = on != 0;
    st.beats++;
}

void tx_guard_ptt(int held)
{
    if (held && !st.ptt)
        tx_guard_operator();            /* a press: a touch (held down is not a new one) */
    st.ptt = held != 0;
    if (!held && !st.keyed)
        st.tot_latch = 0;               /* as stock's: let go, and it may key again */
}

int tx_guard_clear(void)
{
    if (st.keyed || st.ptt)
        return -1;
    st.swr_latch = 0;
    st.fault = 0;
    st.tot_latch = 0;
    return 0;
}

int tx_guard_feature(const char *what)
{
    char t[40];

    format(t, sizeof t, "%s:", what);
    note_set(t, tx_guard_why_text(TXG_LOCKED));
    return TXG_LOCKED;
}

/* ---------------------------------------------------------- temperature */

int tx_guard_temp(int counts)
{
    int level = counts >= TX_GUARD_TEMP_STOP ? 3 : counts >= TX_GUARD_TEMP_DOWN ? 2
                : counts >= TX_GUARD_TEMP_CLEAR ? 1 : 0;

    if (counts >= TX_GUARD_TEMP_OPEN || counts <= TX_GUARD_TEMP_SHORT) {
        if (!st.temp_stop)
            note_set("TX inhibited:", "PA temperature sensor");
        st.temp_stop = 1;
        return -1;
    }
    switch (level) {
    case 0:
        st.temp_down = st.temp_stop = 0;
        break;
    case 1:                             /* as it was */
        break;
    case 2:
        st.temp_down = 1;
        break;
    default:
        if (!st.temp_stop)
            note_set("TX inhibited:", tx_guard_why_text(TXG_HOT));
        st.temp_down = st.temp_stop = 1;
        break;
    }
    return level;
}

int tx_guard_hot(void)
{
    return st.temp_stop;
}

/* ------------------------------------------------------------------ SWR */

int tx_guard_gamma_of(int swr_x10)
{
    return swr_x10 <= 10 ? 0 : 1023 * (swr_x10 - 10) / (swr_x10 + 10);
}

int tx_guard_folded(void)
{
    return st.folded;
}

int tx_guard_swr(int gamma, int forl)
{
    if (!st.keyed)
        return TXG_SWR_OK;
    if (gamma < 0) {                    /* no calibration: no trust */
        if (st.folded)
            return TXG_SWR_OK;
        st.folded = 1;
        note_set("TX power held at MIN:", "no SWR calibration");
        return TXG_SWR_FOLD;
    }
    if (forl <= TX_GUARD_FORL_MIN) {    /* too little to tell */
        st.hi_fold = st.hi_trip = 0;
        return TXG_SWR_OK;
    }
    st.hi_fold = gamma > tx_guard_gamma_of(TX_GUARD_FOLD_SWR10) ? st.hi_fold + 1 : 0;
    st.hi_trip = gamma > tx_guard_gamma_of(TX_GUARD_TRIP_SWR10) ? st.hi_trip + 1 : 0;
    if (st.hi_trip >= TX_GUARD_TRIP_PASSES && !st.swr_latch) {
        st.swr_latch = 1;
        st.swr_src = au.keyed_src;
        st.folded = 1;
        note_set("TX off:", tx_guard_why_text(TXG_HIGH_SWR));
        return TXG_SWR_TRIP;
    }
    if (st.hi_fold >= TX_GUARD_FOLD_PASSES && !st.folded) {
        st.folded = 1;
        note_set("TX power folded back:", "SWR above 3:1");
        return TXG_SWR_FOLD;
    }
    return TXG_SWR_OK;
}

int tx_guard_keyed_now(void)
{
    return st.keyed;
}

int tx_guard_swr_fast(int gamma, int forl)
{
    if (!st.keyed || gamma < 0 || forl <= TX_GUARD_FORL_MIN) {
        st.fast_hi = 0;
        return 0;
    }
    st.fast_hi = gamma > tx_guard_gamma_of(TX_GUARD_TRIP_SWR10) ? st.fast_hi + 1 : 0;
    if (st.fast_hi < TX_GUARD_FAST_SAMPLES || st.swr_latch)
        return 0;
    st.swr_latch = 1;
    st.swr_src = au.keyed_src;
    st.folded = 1;
    note_set("TX off:", tx_guard_why_text(TXG_HIGH_SWR));
    return 1;
}

/* ---------------------------------------------------------------- power */

static volatile int expert;             /* RAM only: off at every start */

int tx_guard_power(int pct)
{
    int c = tx_guard_ceiling();

    return pct < 0 ? 0 : pct > c ? c : pct;
}

uint8_t tx_guard_drive_of(const uint8_t *t, int pct)
{
    static const uint8_t at[7] = { 0, 1, 5, 10, 25, 50, 100 };
    int i;

    if (!t)
        return 0;
    if (pct <= 0)
        return t[0];
    if (pct >= 100)
        return t[6];
    for (i = 1; pct > at[i + 1]; i++)
        ;
    return (uint8_t)(t[i] + (t[i + 1] - t[i]) * (pct - at[i]) / (at[i + 1] - at[i]));
}

uint8_t tx_guard_drive_target(const uint8_t *t, int pct, int by_hand)
{
    uint8_t cap, d;

    if (!t)
        return 0;
    cap = tx_guard_drive_of(t, tx_guard_ceiling());   /* Max TX Power, under the build cap */
    if (st.folded || st.temp_down)
        d = t[0];                       /* MIN */
    else if (by_hand >= 0)
        d = (uint8_t)(by_hand > 0xFF ? 0xFF : by_hand);
    else
        d = tx_guard_drive_of(t, tx_guard_power(pct));
    return d > cap ? cap : d;
}

/* ---------------------------------------------------------- the sweep */

int tx_guard_sweep_begin(void)
{
    int why = !tx_enabled ? TXG_TX_OFF
              : sw.open || st.keyed ? TXG_LOCKED
              : auto_check(TXG_SRC_SWEEP, 0, 0);    /* no frequency: never the BBS exception */

    if (why != TXG_OK) {
        note_set("Sweep refused:", tx_guard_why_text(why));
        return why;
    }
    auto_count(TXG_SRC_SWEEP);          /* a sweep: one against its tries, hour and gap */
    sw.air_ms = 0;
    sw.id_done = 0;
    sw.open = 1;
    return TXG_OK;
}

void tx_guard_sweep_end(void)
{
    if (!sw.open)
        return;
    sw.open = 0;
    au.since_ms[TXG_SRC_SWEEP] = 0;     /* the rest between sweeps, from now */
}

int tx_guard_sweep_open(void)
{
    return sw.open;
}

uint32_t tx_guard_sweep_air_ms(void)
{
    return sw.air_ms;
}

int tx_guard_sweep_ceiling(void)
{
    int m = TX_GUARD_SWEEP_MAX_PCT < TX_GUARD_POWER_MAX_PCT ? TX_GUARD_SWEEP_MAX_PCT : TX_GUARD_POWER_MAX_PCT;

    return bench4m && m > TX_GUARD_4M_BENCH_PCT ? TX_GUARD_4M_BENCH_PCT : m;
}

int tx_guard_sweep_keyed(void)
{
    return st.keyed && sw.open && sweep_src(au.keyed_src);
}

uint8_t tx_guard_sweep_drive(const uint8_t *t)
{
    if (!t)
        return 0;
    if (!tx_guard_sweep_keyed() || st.folded || st.temp_down)
        return t[0];                    /* not the sweep's: MIN; folded back: MIN */
    return tx_guard_drive_of(t, tx_guard_sweep_ceiling());
}

int tx_guard_sweep_clear_swr(void)
{
    if (st.keyed || st.ptt || !sw.open)
        return -1;
    if (!st.swr_latch)
        return 0;
    if (!sweep_src(st.swr_src) || st.fault)
        return -1;                      /* anyone else's trip stays latched */
    st.swr_latch = 0;
    return 0;
}

uint8_t tx_guard_slew(uint8_t now, uint8_t target)
{
    if (target > now)
        return (uint8_t)(now + 1);
    return target;
}

uint8_t tx_guard_bias(uint8_t cal, int by_hand)
{
    int top = cal + TX_GUARD_BIAS_MARGIN;

    if (!cal || by_hand < 0)
        return cal;
    if (top > 0xFF)
        top = 0xFF;
    return (uint8_t)(by_hand > top ? top : by_hand);
}

static int word_is(const char *a, const char *b)       /* case ignored */
{
    for (; *a && *b; a++, b++) {
        char x = (char)(*a >= 'A' && *a <= 'Z' ? *a + 32 : *a);
        char y = (char)(*b >= 'A' && *b <= 'Z' ? *b + 32 : *b);

        if (x != y)
            return 0;
    }
    return *a == *b;
}

int tx_guard_console_ok(const char *word, int local)
{
    static const char *const usb_only[] = {
        "on", "unlock", "sub", "subcmd", "flash", "drive", "bias", "level", "power", "ref", "bench4m",
    };

    if (local || !word)
        return 1;
    for (unsigned i = 0; i < sizeof usb_only / sizeof usb_only[0]; i++)
        if (word_is(word, usb_only[i]))
            return 0;
    return 1;
}

int tx_guard_set_expert(int on, int local)
{
    if (on && !local)
        return -1;
    expert = on != 0;
    return 0;
}

int tx_guard_expert(void)
{
    return expert;
}

void tx_guard_init(void)
{
    expert = 0;
    st.keyed = st.ptt = st.swr_latch = st.folded = st.hi_fold = st.hi_trip = 0;
    st.fast_hi = 0;
    st.fault = st.missed = 0;
    st.keyed_ms = 0;
    st.tot_latch = 0;
    st.temp_down = st.temp_stop = 0;
    st.swr_src = TXG_SRC_MIC;
    sw.open = sw.id_done = 0;
    sw.air_ms = 0;
    tot_min = TX_GUARD_TOT_DEFAULT;
    st.seen = st.beats;
    ptt_lock = 0;                       /* off at every start (Bruce 2026-12-19) */
    bcl_on = bcl_busy = 0;              /* Busy Lockout: OFF until the settings say */
    bbs_auto = 0;                      /* the BBS's AUTO OFF at every start */
    hs_unattended = 0;                 /* the hotspot's too */
    au.touch_seen = au.touch;           /* power-on: a press of POWER, a touch */
    au.idle_ms = 0;
    au.stopped = 0;
    au.granted = au.keyed_src = TXG_SRC_MIC;    /* radio.c keys only after TXG_OK, which sets it */
    for (int k = 0; k < TXG_SRC_N; k++) {
        au.tries[k] = au.hour_n[k] = au.replied[k] = 0;
        au.since_ms[k] = 0xFFFFFFFFu;   /* none yet: no gap to wait */
        au.hour_ms[k] = 0;
    }
    for (int i = 0; i < TXG_EXC_N; i++) {
        au.sess[i] = 0;
        au.sess_ms[i] = 0;
    }
    auto_min = TX_GUARD_AUTO_MIN_DEFAULT;
    radio_jp = TX_GUARD_RADIO_JP;
    bench4m = 0;                        /* never saved: off at every start */
    radio_plan = TXG_REGION_US;
    chosen = -1;
    region_update();
    hold = TXG_HOLD_NONE;
    tx_enabled = 0;                     /* Transmit OFF; Max TX Power the default until the settings say otherwise */
    max_pct = TX_GUARD_MAX_POWER_DEFAULT;
    test_fpga = test_fpga_ok = 0;
    rx_only = 0;
    dsb = 0;
    rx_page = 0;
    memset((void *)&cp, 0, sizeof cp);
    fdv_open = 0;
    note.seq = note.shown = 0;
    note.text[0] = 0;
    memset((void *)&refused, 0, sizeof refused);
}
