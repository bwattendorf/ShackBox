/* Transmit safeguards: see tx_guard.h. No hardware here. */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "radio.h"
#include "rx800.h"
#include "tx_guard.h"
#include "mod_in.h"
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
    [TXG_NO_OPERATOR] = "start it on the radio: press its key",
    [TXG_HELD_START] = "held since start: let go",
    [TXG_BUDGET] = "hourly transmit budget used",
    [TXG_TOO_SOON] = "too soon after the last",
    [TXG_REGION] = "radio region not known",
    [TXG_TX_OFF] = "transmit is off (SET > Function)",
    [TXG_TEST_FPGA] = "test FPGA, not allowed yet",
    [TXG_RX_ONLY] = "mode is receive only (ISB)",
    [TXG_RX_PAGE] = "a receive-only page is open",
    [TXG_BATTERY] = "the battery is empty (no DC)",
    [TXG_BENCH_4M] = "4 m: not bench-checked yet",
    [TXG_DSB_DATA] = "DSB/ISB: voice only (data in SSB)",
    [TXG_TX_FREQ] = "no usable TX frequency (duplex/dTX/SPLIT)",
    [TXG_BUSY] = "busy channel",
    [TXG_VOX_MODE] = "VOX: voice modes only",
    [TXG_CP_RX_ONLY] = "code plug channel: receive only",
    [TXG_CP_WAIT] = "code plug channel being set or left",
    [TXG_CP_NOT] = "not as the code plug channel says",
    [TXG_CP_CC] = "the channel's color code is in use",
    [TXG_CP_TELL] = "cannot tell if the channel is free (SQL)",
    [TXG_CARD_WORK] = "an online update or a restart is at work",
    [TXG_TEMP_SENSOR] = "PA temperature sensor",
    [TXG_TEMP_STALE] = "PA temperature not read",
    [TXG_SUPPLY] = "supply voltage too low",
    [TXG_SUPPLY_HIGH] = "supply voltage too high",
    [TXG_SUPPLY_WAIT] = "supply voltage not read yet",
    [TXG_630M] = "630 m transmit is off (SET > Function)",
    [TXG_4M] = "4 m transmit is off (SET > Function)",
    [TXG_DMR_RPT] = "DMR: not through a repeater yet",
    [TXG_XVERT] = "transverter: not cleared to transmit",
    [TXG_XVERT_OUT] = "outside the transverter's limits",
    [TXG_SAT] = "SAT: the uplink is not on",
    [TXG_SAT_OUT] = "SAT: outside the uplink",
    [TXG_CLASS] = "not in your license class",
    [TXG_SEG_VOICE] = "voice is not allowed here: CW or data only",
    [TXG_SEG_IMAGE] = "pictures are not allowed here: CW or data only",
    [TXG_SEG_DATA] = "data is not allowed here: CW or voice only",
    [TXG_SEG_CW] = "only CW is allowed here",
    [TXG_BENCH_60M] = "60 m: not bench-checked yet",
    [TXG_60M_MODE] = "60 m: only SSB voice, CW and data",
    [TXG_60M_WIDE] = "60 m: 2.8 kHz at most: TBW MID or NAR",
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
 * stock plans 0 and 2; tx_guard.h has the reading and its sources */
const struct tx_guard_band tx_guard_bands_eu[] = {
    {   1810000,   1850000, "160 m" },
    {   3500000,   3800000, "80 m" },
    {   7000000,   7200000, "40 m" },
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

/* The narrowest: US AND UK AND EU AND Icom's narrowest stock plan, 4
 * (tests/test_tx_guard.c computes the intersection and checks this is it) */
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

/* Canada's: RBR-4 Issue 3, Schedule I, items 3 to 18 and 22;
 * tx_guard.h has the reading and what is left out. 60 m's entries as wide as
 * M60_W are channels, by their centre; inside them m60_why has more to say */
#define M60_W 2800u                     /* the rule's widest emission, Hz */
#define M60_CH(centre) { (centre) - M60_W / 2, (centre) + M60_W / 2, "60 m" }
const struct tx_guard_band tx_guard_bands_ca[] = {
    {   1800000,   2000000, "160 m" },
    {   3500000,   4000000, "80 m" },
    M60_CH(5332000),                        /* 60 m, locked: TX_GUARD_60M_CHECKED, m60_why */
    M60_CH(5348000),
    {   5351500,   5366500, "60 m" },
    M60_CH(5373000),
    M60_CH(5405000),
    {   7000000,   7300000, "40 m" },
    {  10100000,  10150000, "30 m" },
    {  14000000,  14350000, "20 m" },
    {  18068000,  18168000, "17 m" },
    {  21000000,  21450000, "15 m" },
    {  24890000,  24990000, "12 m" },
    {  28000000,  29700000, "10 m" },
    {  50000000,  54000000, "6 m" },
    { 144000000, 148000000, "2 m" },
    { 430000000, 450000000, "70 cm" },
};
const int tx_guard_n_bands_ca = (int)(sizeof tx_guard_bands_ca / sizeof tx_guard_bands_ca[0]);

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
    [TXG_REGION_EU] = "eu", [TXG_REGION_NARROW] = "narrow", [TXG_REGION_CA] = "ca",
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
    case TXG_REGION_CA:
        *n = tx_guard_n_bands_ca;
        return tx_guard_bands_ca;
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
    if (a == TXG_REGION_US && b != a)
        return 0;                       /* inside Canada's edges, and more besides (tx_guard.h) */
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

int tx_guard_region_why(int r, int local)
{
    if (!region_ok(r))
        return TXG_RGN_NAME;
    if (radio_jp && r != TXG_REGION_JP)
        return TXG_RGN_JP;
    if (r == region || tx_guard_plan_within(r, region))
        return TXG_RGN_OK;              /* narrowing: from anywhere */
    if (!local)
        return TXG_RGN_LINK;            /* widening: USB only, ... */
    return tx_enabled ? TXG_RGN_TX_ON : TXG_RGN_OK;    /* ... Transmit OFF */
}

int tx_guard_region_may(int r, int local)
{
    return tx_guard_region_why(r, local) == TXG_RGN_OK ? 0 : -1;
}

int tx_guard_set_region(int r, int local)
{
    if (tx_guard_region_may(r, local))
        return -1;
    chosen = r;
    region_update();
    return 0;
}

int tx_guard_region_offer(int r)
{
    if (radio_jp || tx_enabled || tx_guard_held() != TXG_HOLD_NONE)
        return -1;
    if (radio_plan != TXG_REGION_NARROW && !tx_guard_plan_within(r, radio_plan) &&
        !(radio_plan == TXG_REGION_US && r == TXG_REGION_CA))
        return -1;                      /* a known code: never past the radio's own plan, but for Canada's 60 m */
    return r == TXG_REGION_US || r == TXG_REGION_CA || r == TXG_REGION_UK || r == TXG_REGION_EU ? 0 : -1;
}

int tx_guard_choose_region(int r)
{
    if (tx_guard_region_offer(r))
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
    [TXG_REGION_CA] = TXG_SAVED_CA,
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
static volatile int batt_pct = TX_GUARD_BATT_MAX_PCT;           /* ... > Max TX Power (battery) */
static int as_battery(void);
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

static volatile int bench60m;           /* "tx bench60m on": its ceiling, percent; RAM only, off at every start */

int tx_guard_bench60m(int pct, int local)
{
    if (!pct) {
        bench60m = 0;
        return 0;
    }
    if (!local || tx_enabled || radio_jp || pct < 1 || pct > 100)
        return -1;                      /* as 4 m's */
    bench60m = pct;
    note_set("60 m bench:", "on: dummy load only");
    return 0;
}

int tx_guard_bench60m_on(void)
{
    return bench60m;
}

static volatile int m4;                 /* SET > Function > 4 m Transmit: the plan it is ON for, TXG_4M_SAVED_* */

void tx_guard_set_4m(int saved)
{
    m4 = saved == TXG_4M_SAVED_UK || saved == TXG_4M_SAVED_EU ? saved : 0;
}

int tx_guard_4m_code(void)
{
    return radio_jp ? 0 : region == TXG_REGION_UK ? TXG_4M_SAVED_UK : region == TXG_REGION_EU ? TXG_4M_SAVED_EU : 0;
}

int tx_guard_4m(void)
{
    int code = tx_guard_4m_code();

    return code && m4 == code;
}

/* 4 m open without the bench: checked on the bench, and turned on for the
 * plan in force */
static int four_m_open(void)
{
    return TX_GUARD_4M_CHECKED && tx_guard_4m();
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

/* ---------------------------------------------------- 630 m (tx_guard.h) */

#define M630_WSPR_W 1700
static volatile int m630;               /* SET > Function > 630 m Transmit */
static volatile int m630_keyed;         /* the last key-up granted is there: its power cap */

void tx_guard_set_630m(int on)
{
    m630 = on == 1;
}

int tx_guard_630m(void)
{
    return m630;
}

/* the emission of @mode at @hz: 1 wholly inside 630 m. Digital there is
 * WSPR's alone (key_why): four tones 1400 to 1600 Hz from the dial
 * (wspr_tx.h WSPR_TX_HZ_DEF), counted on both sides of it as HF's SSB is
 * (TX_GUARD_HF_SIDEBAND_CHECKED), so its usual dial, 474.2 kHz, is inside */
static int emission_in_630m(uint32_t hz, int mode, int digital)
{
    int32_t lo, hi;

    if (digital && (mode == RADIO_USB || mode == RADIO_LSB)) {
        lo = -M630_WSPR_W;
        hi = M630_WSPR_W;
    } else if (tx_guard_emission(mode, digital, hz, &lo, &hi)) {
        return 0;
    }
    return hz >= (uint32_t)-lo && hz <= TX_GUARD_630M_HI &&
           hz - (uint32_t)-lo >= TX_GUARD_630M_LO && hz + (uint32_t)hi <= TX_GUARD_630M_HI;
}

static volatile int bench630m;          /* "tx bench630m on": 630 m's cap, percent; RAM only, off at every start */

int tx_guard_bench630m(int pct, int local)
{
    if (!pct) {
        bench630m = 0;
        return 0;
    }
    if (!local || tx_enabled || radio_jp || pct < 1 || pct > 100)
        return -1;                      /* as 60 m's */
    bench630m = pct;
    return 0;
}

int tx_guard_bench630m_on(void)
{
    return bench630m;
}

/* 630 m's own cap: the only power measured there, or the bench check's */
static int m630_cap(void)
{
    int b = bench630m;

    return b ? b : TX_GUARD_630M_PCT;
}

int tx_guard_ceiling_at(uint32_t hz, int mode, int digital)
{
    int m = tx_guard_ceiling();

    int c = m630_cap();

    return emission_in_630m(hz, mode, digital) && m > c ? c : m;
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
    return saved == TXG_SAVED_ON;       /* never 1: older files' (tx_guard.h) */
}

int tx_guard_raw_ok(int local)
{
    /* never while keyed: a raw DAC or register write then (the drive DAC
       at 0xFF, say) stays for the whole transmission, round the Max TX
       Power cap that tx_poll only applies when its own drive changes */
    return local && tx_enabled && !tx_guard_keyed_now();
}

const char *tx_guard_raw_why(int local)
{
    if (tx_guard_raw_ok(local))
        return 0;
    return !local ? "the USB console only"
           : !tx_enabled ? "transmit is off (SET > Function > Transmit)"
                         : "not while transmitting";
}

static volatile int card_work;          /* an online update's job runs; 0 at power-on */

void tx_guard_card_work(int on)
{
    card_work = on != 0;
}

static volatile int leaving;            /* the program is ending (tx_leave.h); 0 at power-on */
static volatile int switching_off;      /* ... for good: a word of its own, as another task may write leaving meanwhile */

int tx_guard_card_working(void)
{
    return card_work || leaving || switching_off;
}

void tx_guard_leave(int on)
{
    if (on == TXG_LEAVE_FOR_GOOD)
        switching_off = 1;
    else
        leaving = on != 0;
}

int tx_guard_leaving(void)
{
    return leaving || switching_off;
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

int tx_guard_max_power_batt(void)
{
    return batt_pct;
}

int tx_guard_set_max_power_batt(int pct)
{
    if (pct < 1 || pct > TX_GUARD_BATT_MAX_PCT)
        return -1;
    batt_pct = pct;
    return 0;
}

/* ------------------------------------------------ TX Delay (tx_guard.h) */

static uint8_t delay_step[TXG_DLY_N];

int tx_guard_delay_ms_of(int step)
{
    return step >= 1 && step <= 5 ? 5 + 5 * step : 0;
}

int tx_guard_delay_group(uint32_t hz)
{
    return hz < 50000000u ? TXG_DLY_HF : hz < 60000000u ? TXG_DLY_50 : hz < 100000000u ? TXG_DLY_70
        : hz < 300000000u ? TXG_DLY_144 : TXG_DLY_430;
}

const char *tx_guard_delay_name(int group)
{
    static const char *const name[TXG_DLY_N] = { "HF", "50", "70", "144", "430" };

    return group >= 0 && group < TXG_DLY_N ? name[group] : "?";
}

void tx_guard_set_delay(int group, int step)
{
    if (group >= 0 && group < TXG_DLY_N)
        delay_step[group] = tx_guard_delay_ms_of(step) ? (uint8_t)step : 0;
}

int tx_guard_delay_step(int group)
{
    return group >= 0 && group < TXG_DLY_N ? delay_step[group] : 0;
}

int tx_guard_delay_ms(uint32_t hz)
{
    return tx_guard_delay_ms_of(tx_guard_delay_step(tx_guard_delay_group(hz)));
}

int tx_guard_max_power_batt_of(int saved)
{
    return saved >= 1 && saved <= TX_GUARD_BATT_MAX_PCT ? saved : TX_GUARD_BATT_MAX_PCT;
}

/* the transverter's: tx_guard.h tx_guard_xvert */
static struct {
    volatile int how;
    volatile uint32_t min, max;
    volatile int pct;
} xv;

void tx_guard_xvert(int how, uint32_t min, uint32_t max, int pct)
{
    if (how == TXG_XV_NONE) {
        xv.how = TXG_XV_NONE;
        return;
    }
    xv.how = TXG_XV_HOLD;                   /* nothing while the limits change */
    __asm__ volatile("" ::: "memory");
    if (how != TXG_XV_ON || pct < 1 || pct > 100 || min > max)
        return;
    xv.min = min;
    xv.max = max;
    xv.pct = pct;
    __asm__ volatile("" ::: "memory");
    xv.how = TXG_XV_ON;
}

void tx_guard_load_xvert(int saved)
{
    tx_guard_xvert(saved == TXG_XV_SAVED_ON ? TXG_XV_HOLD : TXG_XV_NONE, 0, 0, 0);
}

int tx_guard_xvert_how(void)
{
    return xv.how;
}

/* @pct under the transverter's */
static int xvert_cap(int pct)
{
    int p = xv.pct;

    return xv.how == TXG_XV_ON && pct > p ? p : pct;
}

/* the SAT page's uplink: tx_guard.h tx_guard_sat */
static struct {
    volatile int how;
    volatile uint32_t min, max;
    volatile int pct;
    volatile uint32_t left_ms;              /* ON until it is 0 (tx_guard_clock) */
} sat;

void tx_guard_sat(int how, uint32_t min, uint32_t max, int pct)
{
    int ok = how == TXG_SAT_ON && pct >= 1 && pct <= 100 && min <= max;

    if (ok && sat.how == TXG_SAT_ON && sat.min == min && sat.max == max && sat.pct == pct) {
        sat.left_ms = TX_GUARD_SAT_MS;      /* the same again: no moment of HOLD, it may be on the air */
        return;
    }
    sat.how = how == TXG_SAT_NONE ? TXG_SAT_NONE : TXG_SAT_HOLD;    /* nothing while the limits change */
    __asm__ volatile("" ::: "memory");
    if (!ok)
        return;
    sat.min = min;
    sat.max = max;
    sat.pct = pct;
    sat.left_ms = TX_GUARD_SAT_MS;
    __asm__ volatile("" ::: "memory");
    sat.how = TXG_SAT_ON;
}

int tx_guard_sat_how(void)
{
    return sat.how;
}

int tx_guard_sat_segment(uint32_t hz)
{
    return (hz >= 145800000u && hz <= 146000000u) || (hz >= 435000000u && hz <= 438000000u);
}

static void sat_clock(uint32_t ms)
{
    if (sat.how != TXG_SAT_ON)
        return;
    if (sat.left_ms > ms)
        sat.left_ms -= ms;
    else
        sat.how = TXG_SAT_HOLD;             /* the page's task stopped saying so */
}

/* @pct under the uplink's */
static int sat_cap(int pct)
{
    int p = sat.pct;

    return sat.how == TXG_SAT_ON && pct > p ? p : pct;
}

int tx_guard_ceiling(void)
{
    int m = max_pct;

    if (m < 1 || m > 100)
        m = 1;                              /* never wider for a bad word: 1 %, not the default (100 %) */
    if (as_battery()) {                     /* not on external DC: 5 W, or the operator's lower one */
        int b = batt_pct;

        if (b < 1 || b > TX_GUARD_BATT_MAX_PCT)
            b = 1;
        m = m < b ? m : b;
    }
    if (bench4m && m > TX_GUARD_4M_BENCH_PCT)
        m = TX_GUARD_4M_BENCH_PCT;          /* the 4 m bench check: 1 % on every band */
    {
        int b = bench60m;

        if (b && m > b)
            m = b;                          /* the 60 m one: as it was started with */
    }
    m = sat_cap(xvert_cap(m));                       /* a transverter takes no more */
    return m < TX_GUARD_POWER_MAX_PCT ? m : TX_GUARD_POWER_MAX_PCT;
}

static volatile int hotspot_pct = TX_GUARD_HOTSPOT_PCT; /* DV GW > SETUP > LINKS > TX POWER */

int tx_guard_hotspot_power(void)
{
    return hotspot_pct;
}

int tx_guard_set_hotspot_power(int pct)
{
    if (pct < 1 || pct > 100)
        return -1;
    hotspot_pct = pct;
    return 0;
}

/* an antenna tuner's tune (tx_guard_tune_begin): open for one key-up, at @pct at most */
static volatile struct {
    int open, pct;
} tn;

int tx_guard_ceiling_now(void)
{
    int m = tx_guard_ceiling(), h = tx_guard_hotspot_power_of(hotspot_pct);

    int c = m630_cap();

    if (m630_keyed && m > c)
        m = c;                          /* on 630 m: the only power measured there */
    if (tx_guard_tune_keyed() && m > tn.pct)
        m = tn.pct;                     /* a tuner's carrier: its own, lower */
    return tx_guard_keyed_src() == TXG_SRC_HOTSPOT && m > h ? h : m;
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
static volatile int ssb_wide;           /* wide SSB's high edge, Hz; 0 not wide: tx_guard_set_ssb_wide, below */
static volatile int ssb_60m;            /* SSB's TX bandwidth is one 60 m takes: tx_guard_set_ssb_edges, below */

int tx_guard_emission(int mode, int digital, uint32_t hz, int32_t *lo, int32_t *hi)
{
    int both = !TX_GUARD_HF_SIDEBAND_CHECKED && hz < HF_TOP;
    int w = SSB_W, wide = ssb_wide;

    if (digital && !RADIO_MODE_DV(mode) && mode != RADIO_WFM && mode != RADIO_FM)
        mode = mode == RADIO_LSB ? RADIO_LSB : RADIO_USB;
    if (dsb && (mode == RADIO_LSB || mode == RADIO_USB))
        both = 1;                       /* DSB: both sidebands, every band */
    if (wide && !digital && !dsb && (mode == RADIO_LSB || mode == RADIO_USB))
        w = wide + 500;                 /* the microphone only (dsp/tx.c) */
    switch (mode) {
    case RADIO_FDV:
    case RADIO_USB:
        *lo = both ? -w : 0;
        *hi = w;
        return 0;
    case RADIO_LSB:
        *lo = -w;
        *hi = both ? w : 0;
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

/* ------------------------------------------------- 60 m in Canada's plan */

/* tx_guard.h (TX_GUARD_60M_CHECKED) has the rule and what is counted */
#define M60_SSB_LO 170                  /* the voice path's -26 dB points, MID's and NAR's: inside these */
#define M60_SSB_HI 2830
#define M60_DATA_HI 2800                /* the digital modes' tones, from the dial */
#define M60_TBW_LO 300                  /* MID's edges: the widest TBW whose -26 dB points are */
#define M60_TBW_HI 2700
#define M60_WSPR_W 1700                 /* WSPR's tones, 1400..1600 Hz, as on 630 m */

static int at_60m(uint32_t hz)
{
    return hz >= 5250000u && hz <= 5450000u;
}

int tx_guard_plan_60m(uint32_t hz)
{
    return at_60m(hz) && region == TXG_REGION_CA && !radio_jp;
}

/* Canada's 60 m rule judges a transmission at @hz: its plan, or the bench */
static int m60_rules(uint32_t hz)
{
    return at_60m(hz) && !radio_jp && (region == TXG_REGION_CA || bench60m);
}

/* may @src send in @mode at @hz, as far as the rule goes? TXG_OK, or why not */
static int m60_law(int src, uint32_t hz, int mode, int digital)
{
    int cw = !digital && (mode == RADIO_CW || mode == RADIO_CWR);
    int lsb = mode == RADIO_LSB, near = digital ? 0 : M60_SSB_LO, far = M60_SSB_HI;

    if (cw)
        near = far = CW_W;
    else if ((!lsb && mode != RADIO_USB) || dsb)
        return TXG_60M_MODE;
    else if (digital)
        far = src == TXG_SRC_WSPR ? M60_WSPR_W : M60_DATA_HI;
    else if (!ssb_60m)
        return TXG_60M_WIDE;
    for (int i = 0; i < tx_guard_n_bands_ca; i++) {
        uint32_t lo = tx_guard_bands_ca[i].lo, hi = tx_guard_bands_ca[i].hi, c = lo + M60_W / 2;

        if (!at_60m(lo))
            continue;
        if (hi - lo > M60_W) {          /* the segment: the dial in it too, the carrier's place */
            if (hz >= lo + (uint32_t)(cw || lsb ? far : 0) && hz <= hi - (uint32_t)(cw || !lsb ? far : 0))
                return TXG_OK;
        } else if (cw) {
            if ((hz > c ? hz - c : c - hz) <= TX_GUARD_60M_CW_OFF)
                return TXG_OK;
        } else if (lsb ? hz - (uint32_t)far >= lo && hz - (uint32_t)near <= hi
                       : hz + (uint32_t)near >= lo && hz + (uint32_t)far <= hi) {
            return TXG_OK;
        }
    }
    return TXG_OUT_OF_BAND;
}

static int m60_why(int src, uint32_t hz, int mode, int digital)
{
    int why = m60_law(src, hz, mode, digital);

    /* locked: that first, but where the rule has no place for it at all */
    return why == TXG_OUT_OF_BAND || TX_GUARD_60M_CHECKED || bench60m ? why : TXG_BENCH_60M;
}

int tx_guard_same_band(uint32_t a, uint32_t b)
{
    int i = tx_guard_band_of(a, a);

    return (i >= 0 && i == tx_guard_band_of(b, b)) || (tx_guard_plan_60m(a) && tx_guard_plan_60m(b));
}

/* The US licence classes (tx_guard.h). Everything from 50 MHz up is every
 * class's. K_*: what may be sent there. */
#define C_T 1u
#define C_G 2u
#define C_A 4u
#define C_E 8u
#define K_CW   1u
#define K_DATA 2u
#define K_SSB  4u
#define K_REST 8u
#define K_ALL  15u
static const struct class_span {
    uint32_t lo, hi;
    uint8_t cls, kind;
} class_spans[] = {
    {   472000,   479000, C_G | C_A | C_E, K_ALL },
    {  1800000,  2000000, C_G | C_A | C_E, K_ALL },
    {  3500000,  4000000, C_E, K_ALL },
    {  3525000,  3600000, C_G | C_A, K_ALL },
    {  3525000,  3600000, C_T, K_CW },
    {  3700000,  4000000, C_A, K_ALL },
    {  3800000,  4000000, C_G, K_ALL },
    {  7000000,  7300000, C_E, K_ALL },
    {  7025000,  7300000, C_A, K_ALL },
    {  7025000,  7125000, C_G, K_ALL },
    {  7025000,  7125000, C_T, K_CW },
    {  7175000,  7300000, C_G, K_ALL },
    { 10100000, 10150000, C_G | C_A | C_E, K_ALL },
    { 14000000, 14350000, C_E, K_ALL },
    { 14025000, 14150000, C_G | C_A, K_ALL },
    { 14175000, 14350000, C_A, K_ALL },
    { 14225000, 14350000, C_G, K_ALL },
    { 18068000, 18168000, C_G | C_A | C_E, K_ALL },
    { 21000000, 21450000, C_E, K_ALL },
    { 21025000, 21200000, C_G | C_A, K_ALL },
    { 21025000, 21200000, C_T, K_CW },
    { 21225000, 21450000, C_A, K_ALL },
    { 21275000, 21450000, C_G, K_ALL },
    { 24890000, 24990000, C_G | C_A | C_E, K_ALL },
    { 28000000, 29700000, C_G | C_A | C_E, K_ALL },
    { 28000000, 28500000, C_T, K_CW },
    { 28000000, 28300000, C_T, K_DATA },
    { 28300000, 28500000, C_T, K_SSB },
    { 50000000, 0xFFFFFFFFu, C_T | C_G | C_A | C_E, K_ALL },
};
static volatile int us_class;           /* TXG_CLASS_* */

void tx_guard_set_class(int c)
{
    us_class = c > TXG_CLASS_NONE && c < TXG_CLASS_N ? c : TXG_CLASS_NONE;
}

int tx_guard_class(void)
{
    return us_class;
}

static int data_by_sound(int src, int mode, int digital);   /* below, with what each source sends */

/* may the class set send what @src sends in @mode, whole emission @lo..@hi? */
static int class_ok(uint32_t lo, uint32_t hi, int src, int mode, int digital)
{
    int c = us_class;
    unsigned k;

    if (c == TXG_CLASS_NONE || region != TXG_REGION_US || radio_jp || xv.how == TXG_XV_ON)
        return 1;
    k = digital || mode == RADIO_RTTY || data_by_sound(src, mode, digital) ? K_DATA
        : mode == RADIO_CW || mode == RADIO_CWR ? K_CW
        : (mode == RADIO_LSB || mode == RADIO_USB) && !dsb ? K_SSB : K_REST;
    for (unsigned i = 0; i < sizeof class_spans / sizeof class_spans[0]; i++)
        if (class_spans[i].cls & 1u << (c - 1) && class_spans[i].kind & k &&
            lo >= class_spans[i].lo && hi <= class_spans[i].hi)
            return 1;
    return 0;
}

int tx_guard_freq(uint32_t hz, int mode, int digital)
{
    return tx_guard_freq_src(-1, hz, mode, digital);
}

int tx_guard_freq_src(int src, uint32_t hz, int mode, int digital)
{
    int32_t lo, hi;

    if (tx_guard_emission(mode, digital, hz, &lo, &hi))
        return TXG_NO_MODE;
    /* the edges as unsigned Hz, without wrapping */
    if (hz < (uint32_t)-lo || hz > 0xFFFFFFFFu - (uint32_t)hi)
        return TXG_OUT_OF_BAND;
    if (xv.how == TXG_XV_HOLD)
        return TXG_XVERT;
    if (xv.how == TXG_XV_ON && (hz - (uint32_t)-lo < xv.min || hz + (uint32_t)hi > xv.max))
        return TXG_XVERT_OUT;
    if (sat.how == TXG_SAT_HOLD)
        return TXG_SAT;
    if (sat.how == TXG_SAT_ON && (hz - (uint32_t)-lo < sat.min || hz + (uint32_t)hi > sat.max))
        return TXG_SAT_OUT;
    /* Nothing transmits from 470 MHz up (the 800 MHz receive-only option)
     * or in the US cellular segments, whatever a band plan says
     * (rx800_tx_refused, tested in test_rx800). No plan here reaches above
     * 450 MHz, so the plans below already refuse it; this keeps it so if
     * one ever does. The whole emission, both edges. */
    if (rx800_tx_refused(hz - (uint32_t)-lo, hz + (uint32_t)hi))
        return TXG_OUT_OF_BAND;
    /* 60 m: Canada's rule, its own widths and emissions; locked, or the bench path */
    if (m60_rules(hz))
        return m60_why(src, hz, mode, digital);
    /* 4 m: the bench path (any plan but a J radio's), or once bench-checked
       the operator's setting, in the UK's and Europe's plans; these say why */
    if (tx_guard_in_4m(hz - (uint32_t)-lo, hz + (uint32_t)hi)) {
        if (four_m_open() || (bench4m && !radio_jp))
            return TXG_OK;
        return !tx_guard_4m_code() ? TXG_OUT_OF_BAND : TX_GUARD_4M_CHECKED ? TXG_4M : TXG_BENCH_4M;
    }
    /* 630 m: the operator's setting, in the US plan */
    if (emission_in_630m(hz, mode, digital) && region == TXG_REGION_US && !radio_jp)
        return !m630 ? TXG_630M : class_ok(hz - (uint32_t)-lo, hz + (uint32_t)hi, src, mode, digital) ? TXG_OK : TXG_CLASS;
    if (tx_guard_band_of(hz - (uint32_t)-lo, hz + (uint32_t)hi) < 0)
        return TXG_OUT_OF_BAND;
    return class_ok(hz - (uint32_t)-lo, hz + (uint32_t)hi, src, mode, digital) ? TXG_OK : TXG_CLASS;
}

/* ------------- the US plan's segments by emission (tx_guard.h, issue #266) */

/* what a segment allows, and what a key-up sends */
#define E_CW    1u                      /* CW: wherever the operator may transmit (97.305(a)), never refused here */
#define E_VOICE 2u                      /* phone */
#define E_IMAGE 4u
#define E_DATA  8u                      /* RTTY and data */
#define E_ANY   (E_CW | E_VOICE | E_IMAGE | E_DATA)     /* not known: not judged */
#define E_PI    (E_VOICE | E_IMAGE)     /* the rule names the two together on every band here */

/* 47 CFR 97.305(c), its rows for 160 m to 70 cm, with the band edges of
 * 97.301 (ITU Region 2) where a row says "entire band" (80 m is
 * 3.500-3.600 MHz, 75 m 3.600-4.000). Read on ecfr.gov 2027-01-01: the
 * eCFR's text up to date as of 2026-12-30; 97.305 last amended 2026-01-14
 * (91 FR 1431). A programmer's reading, not legal advice.
 * Rows side by side that allow the same are one row here, so an emission
 * across their common edge stays allowed (7.100 MHz for data; 28.5, 29.0
 * and 51.0 MHz). may 0: CW alone, the parts of 6 m and 2 m that 97.305(c)
 * does not list. Not here, so not judged: 630 m (tx_guard_set_630m; WSPR
 * alone of the automatic sources), 60 m (not in the US plan at all).
 * The licence classes are tx_guard_freq's (class_spans): a General's phone
 * on 20 m is what both tables allow, 14.225-14.350 MHz. */
static const struct us_seg {
    uint32_t lo, hi;                    /* Hz, both inside */
    uint8_t may;                        /* E_* */
} us_segs[] = {
    {   1800000,   2000000, E_PI | E_DATA },    /* 160 m, entire band: (c)(2)(iii), (iv) */
    {   3500000,   3600000, E_DATA },           /* 80 m: (c)(3)(i) */
    {   3600000,   4000000, E_PI },             /* 75 m: (c)(3)(ii) */
    {   7000000,   7125000, E_DATA },           /* 40 m: (c)(3)(iv) 7.000-7.100, (vi) 7.100-7.125 */
#if TX_GUARD_40M_PHONE_7075
    {   7075000,   7100000, E_PI },             /* (c)(3)(v), 97.307(f)(11): Alaska, Hawaii ... only (tx_guard.h) */
#endif
    {   7125000,   7300000, E_PI },             /* (c)(3)(vii) */
    {  10100000,  10150000, E_DATA },           /* 30 m, entire band: (c)(3)(viii). No phone */
    {  14000000,  14150000, E_DATA },           /* 20 m: (c)(3)(ix) */
    {  14150000,  14350000, E_PI },             /* (c)(3)(x) */
    {  18068000,  18110000, E_DATA },           /* 17 m: (c)(3)(xi) */
    {  18110000,  18168000, E_PI },             /* (c)(3)(xii) */
    {  21000000,  21200000, E_DATA },           /* 15 m: (c)(3)(xiii) */
    {  21200000,  21450000, E_PI },             /* (c)(3)(xiv) */
    {  24890000,  24930000, E_DATA },           /* 12 m: (c)(3)(xv) */
    {  24930000,  24990000, E_PI },             /* (c)(3)(xvi) */
    {  28000000,  28300000, E_DATA },           /* 10 m: (c)(3)(xvii) */
    {  28300000,  29700000, E_PI },             /* (c)(3)(xviii)-(xx): 28.3-28.5, 28.5-29.0, 29.0-29.7 */
    {  50000000,  50100000, 0 },                /* 6 m under 50.1: not listed, CW alone */
    {  50100000,  54000000, E_PI | E_DATA },    /* (c)(4)(i), (ii): 50.1-51.0, 51.0-54.0 */
    { 144000000, 144100000, 0 },                /* 2 m under 144.1: not listed, CW alone */
    { 144100000, 148000000, E_PI | E_DATA },    /* (c)(4)(iii) */
    { 420000000, 450000000, E_PI | E_DATA },    /* 70 cm, entire band: (c)(5)(i) (the plan starts at 430: Line A) */
};

/* What each source sends when it is not CW or RTTY by the mode (seg_sends;
 * tx_guard.h has the list and why). Every source has its line
 * (tests/test_tx_seg.c): a new one is to be thought about, 0 is not known. */
static const uint8_t src_sends[TXG_SRC_N] = {
    [TXG_SRC_MIC] = E_VOICE,            /* but MOD Input at USB: seg_sends */
    [TXG_SRC_BT] = E_VOICE,
    [TXG_SRC_ASKED] = E_ANY,            /* the USB console's "tx on": the bench's */
    [TXG_SRC_KEY] = E_CW,               /* BK-IN: in CW and CW-R only (radio.c radio_key_poll) */
    [TXG_SRC_VOX] = E_VOICE,
    [TXG_SRC_AUTO] = E_ANY,             /* its kind not said */
    [TXG_SRC_FT8] = E_DATA,
    [TXG_SRC_WSPR] = E_DATA,
    [TXG_SRC_BEACON] = E_DATA,
    [TXG_SRC_DIGI] = E_DATA,
    [TXG_SRC_BBS] = E_DATA,
    [TXG_SRC_CW] = E_CW,                /* in CW and CW-R only (radio.c tx_poll), as the three below */
    [TXG_SRC_WEB] = E_VOICE,            /* the radio's own microphone (app/web_ptt.h) */
    [TXG_SRC_RTTY] = E_DATA,
    [TXG_SRC_PSK] = E_DATA,
    [TXG_SRC_HELL] = E_DATA | E_IMAGE,  /* facsimile, and 500 Hz or less: data too (97.3(c)(2)(iii)) */
    [TXG_SRC_SWEEP] = E_CW,
    [TXG_SRC_SWEEP_ID] = E_CW,
    [TXG_SRC_TBEACON] = E_DATA,
    [TXG_SRC_FT4] = E_DATA,
    [TXG_SRC_SSTV] = E_IMAGE,
    [TXG_SRC_JT65] = E_DATA,
    [TXG_SRC_OLIVIA] = E_DATA,
    [TXG_SRC_DVMEM] = E_VOICE,
    [TXG_SRC_DVREPLY] = E_VOICE,
    [TXG_SRC_FELD] = E_DATA | E_IMAGE,
    [TXG_SRC_DTMF] = E_VOICE,           /* tones that go with speech (97.3(c)(5)) */
    [TXG_SRC_VMEM] = E_VOICE,
    [TXG_SRC_ARDOP] = E_DATA,
    [TXG_SRC_USBAUDIO] = E_ANY,         /* the PC's sound: speech, or a data program */
    [TXG_SRC_XARA] = E_DATA,
    [TXG_SRC_HOTSPOT] = E_VOICE,        /* a network's voice call */
    [TXG_SRC_JS8] = E_DATA,
    [TXG_SRC_DVPIC] = E_VOICE | E_IMAGE,        /* a picture, and voice with it if the PTT is held (radio.c): phone and
                                           image, 97.307(f)(2). Not data: the voice passes no check of its own */
    [TXG_SRC_TUNE] = E_CW,
    [TXG_SRC_JT9] = E_DATA,
};

/* SET > Function > MOD Input (drivers/mod_in.h). A program that has
 * tx_guard.c without it (most host tests) has no such setting: there the
 * hand microphone's PTT sends the microphone. */
extern __typeof__(mod_in_ptt_src) mod_in_ptt_src __attribute__((weak));

/* E_*: what a key-up by @src in @mode sends; E_ANY when that cannot be
 * known here */
static unsigned seg_sends(int src, int mode, int digital)
{
    if (mode == RADIO_CW || mode == RADIO_CWR)
        return E_CW;                    /* a keyed carrier, whoever keys */
    if (mode == RADIO_RTTY)
        return E_DATA;                  /* RTTY's mark, whoever keys (dsp/tx.c) */
    if (src < 0 || src >= TXG_SRC_N || !src_sends[src])
        return E_ANY;
    if (digital && (src == TXG_SRC_MIC || src == TXG_SRC_BT || src == TXG_SRC_VOX || src == TXG_SRC_WEB))
        return E_ANY;                   /* a PTT while the digital modes' modulator has the transmitter: not its sound */
    if (src == TXG_SRC_MIC && mod_in_ptt_src && mod_in_ptt_src(mode) != RADIO_TX_AUDIO_MIC)
        return E_ANY;                   /* MOD Input at USB: the PC's sound, speech or a data program */
    return src_sends[src];
}

/* 1: @src's own sound on the voice path, in SSB, is data (issue #281): the
 * class check judges it as FT8's, not as voice. The four that send by
 * GEN_TX_AUDIO (tools/test_tx_paths.py holds the list to it), and only
 * while src_sends says data and no voice. Any other source, DSB, another
 * mode: 0, judged by the mode as before */
static int data_by_sound(int src, int mode, int digital)
{
    unsigned k;

    if (digital || dsb || (mode != RADIO_LSB && mode != RADIO_USB))
        return 0;
    if (src != TXG_SRC_PSK && src != TXG_SRC_FELD && src != TXG_SRC_ARDOP && src != TXG_SRC_XARA)
        return 0;
    k = seg_sends(src, mode, digital);
    return k & E_DATA && !(k & E_VOICE);
}

#ifdef TX_GUARD_SEG_TEST
static int seg_asleep;                  /* tests/test_tx_seg.c alone: 1, the rule as it was before #266, to compare with */
#else
#define seg_asleep 0
#endif

int tx_guard_seg_why(int src, uint32_t hz, int mode, int digital)
{
    unsigned k = seg_sends(src, mode, digital);
    int32_t lo, hi;
    uint32_t elo, ehi;
    int met = 0, cw = 0;

    if (m60_rules(hz))                  /* Canada's rule at 60 m: no pictures, no Hell, no RTTY (tx_guard.h) */
        return k & E_CW || (!(k & E_IMAGE) && src != TXG_SRC_RTTY) ? TXG_OK : TXG_60M_MODE;
    if (seg_asleep || region != TXG_REGION_US || radio_jp || xv.how == TXG_XV_ON)
        return TXG_OK;                  /* 97.305 is US law; a transverter: the band on the air is not known here */
    if (k & E_CW)
        return TXG_OK;                  /* CW, or not known */
    if (tx_guard_emission(mode, digital, hz, &lo, &hi) || hz < (uint32_t)-lo || hz > 0xFFFFFFFFu - (uint32_t)hi)
        return TXG_OK;                  /* no such emission: tx_guard_freq's to refuse */
    if (emission_in_630m(hz, mode, digital))
        return TXG_OK;                  /* 630 m: as it was */
    elo = hz - (uint32_t)-lo;
    ehi = hz + (uint32_t)hi;
    for (unsigned i = 0; i < sizeof us_segs / sizeof us_segs[0]; i++) {
        if (elo >= us_segs[i].hi || ehi <= us_segs[i].lo)
            continue;                   /* not in this one at all */
        if (us_segs[i].may & k && elo >= us_segs[i].lo && ehi <= us_segs[i].hi)
            return TXG_OK;              /* wholly inside one that allows it */
        met = 1;
        cw |= !us_segs[i].may;
    }
    if (!met)
        return TXG_OK;                  /* not a band this table holds: the band plan alone */
    return cw ? TXG_SEG_CW : (k & (E_IMAGE | E_DATA)) == E_IMAGE ? TXG_SEG_IMAGE : k & E_VOICE ? TXG_SEG_VOICE : TXG_SEG_DATA;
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
    int ptt_told, key_told;             /* told since the start */
    int key_open;                       /* tx_guard_key(0)s in a row since */
    int ptt_stuck, key_stuck;           /* held when first told, not let go since (tx_guard_ptt) */
    int swr_latch;                      /* SWR over 5:1 stopped one */
    int folded;                         /* this transmission held at MIN */
    int hi_fold, hi_trip;               /* passes in a row over 3:1, over 5:1 */
    int fast_hi;                        /* the interrupt's samples in a row over 5:1 */
    int fast_full;                      /* ... over 5:1, or REFL at the end of its scale */
    int fault;                          /* forced off by tx_guard_watch */
    unsigned beats, seen;               /* the heartbeat, and the last one the watch saw */
    int missed;                         /* watch calls in a row without a beat */
    uint32_t keyed_ms;                  /* this transmission so far (a PTT's: from ptt_ms) */
    uint32_t ptt_ms;                    /* the PTT's own since the last rest of TX_GUARD_TOT_REST_MS */
    int talk;                           /* voice with a picture: the PTT held (tx_guard_talk) */
    uint32_t talk_to;                   /* keyed_ms the picture may reach for it; 0 none in this one */
    int tot_latch;                      /* the time-out timer stopped one */
    uint32_t off_ms, rest_ms;           /* since the last one's end; ... with the PTT let go all the while */
    int clocked;                        /* tx_guard_clock has run: these are to be believed */
    int temp_down, temp_stop;           /* stock's power-down and inhibit flags */
    int swr_src;                        /* whose keying the SWR latch stopped */
} st;
/* the PA's temperature as fed (tx_guard_temp_feed): the radio task's, read
 * by any. All 0 at power-on */
static volatile struct {
    int armed;                          /* fed at least once */
    uint32_t word;                      /* the last reading's */
    int have, real, used;               /* one came; the sensor's; the one in force */
    int forced1;                        /* "tx temp": its counts + 1, 0 none */
    int bad;                            /* the sensor open or shorted: refused */
    int odd, good;                      /* readings of a bad sensor (up to TX_GUARD_TEMP_BAD); good ones in a row since */
    int cool;                           /* readings under 371 in a row */
    int judged;                         /* a good one came since the start */
    int late, fresh;                    /* 0, 1 MIN, 2 refused; new ones in a row since */
    uint32_t age;
} pa;
/* the supply as fed (tx_guard_supply_feed), the same. A name ending in 1
 * holds its value + 1, 0 none */
static volatile struct {
    int armed;
    uint32_t word, age, pwr_age;
    int vdl, level1;                    /* the last VDL + 1; the filtered one + 1 */
    int low, none;                      /* readings at or under the lowest threshold in this transmission; TXG_SUPPLY */
    int miss;                           /* ... under what external DC gives */
    int high, good, forced1;            /* readings too high (up to TX_GUARD_HIGH_N); good ones in a row since; "tx volt" + 1 */
    int seen, wait;                     /* a real reading came since the start; the high ones are "no sample yet" */
    int th[4], cal;
    unsigned polls;
    int told, power1;
    int dc, was_dc, kept;               /* external DC; at the key-up; lost in this transmission */
} ps;
static volatile int tot_min = TX_GUARD_TOT_DEFAULT;
/* off at power-on (Bruce 2026-12-19: PTT Lock OFF by default; Transmit OFF
 * remains the master switch, and Max TX Power still holds the drive) */
static volatile int ptt_lock = 0;


/* the automatic-transmit watchdog: the radio task's alone, but for
 * @touch and @replied, written by any task (one word or byte each, so no
 * lock) */
static volatile struct {
    unsigned touch, touch_seen;         /* tx_guard_operator's count, the last taken */
    int hand;                           /* a touch since the start; 0 at power-on (tx_guard.h) */
    uint32_t idle_ms;                   /* since the last touch taken */
    int granted;                        /* the source of the last TXG_OK (tx_guard_keyed takes it) */
    int keyed_src;                      /* the transmission's now */
    uint8_t any, keyed_any;             /* what it sends was not known when it was granted (seg_sends E_ANY), by @granted and @keyed_src */
    uint8_t tries[TXG_SRC_N];           /* key-ups in a row with no reply: a count, no limit */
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
    [TXG_EXC_ARDOP] = { "ARDOP", TXG_SRC_ARDOP, TX_GUARD_ARDOP_SESSION_PER_HOUR,
                        TX_GUARD_ARDOP_TOUCH_MS, TX_GUARD_ARDOP_SESSION_IDLE_MS },
    [TXG_EXC_PCTX]  = { "PC TX via CAT", TXG_SRC_USBAUDIO, TX_GUARD_PCTX_SESSION_PER_HOUR,
                        TX_GUARD_PCTX_TOUCH_MS, TX_GUARD_PCTX_SESSION_IDLE_MS },
    [TXG_EXC_XARA]  = { "XARA", TXG_SRC_XARA, TX_GUARD_XARA_SESSION_PER_HOUR,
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
 *                      key_s /hour gap_s */
const struct tx_guard_rule tx_guard_rules[TXG_SRC_N] = {
    [TXG_SRC_MIC]    = {   0,  0,   0 },    /* the TOT alone */
    [TXG_SRC_BT]     = {   0,  0,   0 },
    [TXG_SRC_ASKED]  = {  31,  0,   0 },    /* radio.c asks 30 at most */
    [TXG_SRC_KEY]    = {   0,  0,   0 },    /* BK-IN, the paddle: the operator's, the TOT alone */
    [TXG_SRC_VOX]    = {   0,  0,   0 },    /* VOX: the operator's speech, the TOT alone (as the mic PTT) */
    [TXG_SRC_AUTO]  = {  16, 12,  60 },    /* not said: the strictest */
    [TXG_SRC_FT8]    = {  16, 130, 14 },    /* 12.64 s of symbols; radio.c 14 s + 0.8 s tail (Bruce, 2026-12-27);
                                                 every other slot is 120 an hour */
    [TXG_SRC_WSPR]   = { 120,  6, 230 },    /* 110.6 s; a slot free between, 20 % at most */
    [TXG_SRC_BEACON] = {   5, 30,  60 },    /* a long APRS frame at 1200 bd, with TXDELAY */
    [TXG_SRC_DIGI]   = {   5, 30,   0 },    /* the budget alone */
    [TXG_SRC_BBS]    = {  10, 30,   3 },
    [TXG_SRC_CW]     = {  60, 240,  0 },    /* SEND: a press each, so a contest's hour and no gap (Bruce, 2027-01-02) */
    [TXG_SRC_WEB]    = {  31, 60,   0 },    /* web PTT: web_ptt.c asks 30 at most; a person, so no gap */
    [TXG_SRC_RTTY]   = {  31, 240,  3 },    /* a line of 63 at most; radio.c asks 30 at most; an OK each, a
                                                 contest's hour (Bruce, 2027-01-02) */
    [TXG_SRC_PSK]    = {  31, 30,   3 },    /* a line of 48 at most (PSK31 ~25 s); radio.c asks 30 at most */
    [TXG_SRC_HELL]   = {  31, 30,   3 },    /* a line of 48 at most (~19 s at 2.5 a second); radio.c asks 30 */
    /* the antenna sweep: a step 1 s at most (sweep_tx.c lets go by 0.6 s);
       the hour and the gap count SWEEPS (tx_guard_sweep_begin),
       the gap from the last one's end: 6 an hour, a minute's rest */
    [TXG_SRC_SWEEP]  = {   1,  6,  60 },
    /* its ID: an 11-character call at 20 WPM is about 9 s; once a sweep */
    [TXG_SRC_SWEEP_ID] = { 20,  6,   0 },
    [TXG_SRC_TBEACON] = {  5, 12, 290 },    /* the timed beacon: every 5 min at most, 12 an hour */
    [TXG_SRC_FT4]    = {   8, 250,  7 },    /* 5.04 s of symbols; asks 7 s; every other 7.5 s cycle: 240 an hour */
    [TXG_SRC_SSTV]   = { 120,  8,   3 },    /* Martin M1 115.2 s at most; asks 118; a press each, 8 an hour */
    [TXG_SRC_JT65]   = {  51, 30, 115 },    /* 46.8 s of symbols; asks 50; every other minute at most */
    [TXG_SRC_OLIVIA] = {  41, 30,   3 },    /* a line in 8/250 about 33 s; asks 40; as FSK Hell's lines */
    [TXG_SRC_DVMEM]  = {  22, 20,   5 },    /* a 20 s memory at most + the header and end; a press each */
    [TXG_SRC_DVREPLY] = {  4, 10,  30 },    /* a header and ~1 s; armed only with the operator there */
    [TXG_SRC_FELD]   = {  31, 30,   3 },    /* a line of 48 at most (~20 s at 2.5 a second); radio.c asks 30 */
    [TXG_SRC_DTMF]   = {  27, 30,   3 },    /* 24 digits at 500 ms and 500 ms, lead and tail: 24.4 s; asks 26 */
    [TXG_SRC_VMEM]   = {  23, 60,   3 },    /* a clip of 20 s at most, lead and tail; asks 22 */
    [TXG_SRC_ARDOP]  = {   9, 60,   1 },    /* a frame: a 2 s leader and ~4 s at most; asks 8. 60/h as every automatic source,
                                                   240 in the operator's ARQ session (tx_guard_ardop_session) */
    [TXG_SRC_USBAUDIO] = { 31, 60, 1 },  /* the PC's sound: one touch, one; asks 30 at most.
                                               240/h in the operator's CAT session (tx_guard_pctx_session) */
    [TXG_SRC_XARA]   = {   9, 60,   1 },    /* a frame; asks 8. As ARDOP's: 60/h, 240 in the operator's
                                                   XARA session (tx_guard_xara_session) */
    [TXG_SRC_JS8]    = {  27, 60,   3 },    /* a frame: Slow's 25.3 s the longest, asks 27; 4 frames a touch at most */
    [TXG_SRC_HOTSPOT] = { 120, 60, 0 },    /* a relayed call, 2 min at most; a reply is a call heard on RF; 60 an hour */
    [TXG_SRC_DVPIC]  = { 120, 60,   0 },    /* a picture, 115 s at most (dv_send.h); a touch each, so no gap */
    [TXG_SRC_TUNE]   = {  20, 20,  10 },    /* a tuner's carrier; the page lets go by 19 s */
    [TXG_SRC_JT9]    = {  53, 30, 115 },    /* 48.96 s of symbols; asks 52; every other minute at most, a press each */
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

void tx_guard_operator(void)
{
    au.touch++;
    au.hand = 1;
}

int tx_guard_hand(void)
{
    return au.hand;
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
    for (int k = 0; k < TXG_SRC_N; k++)
        au.tries[k] = 0;
}

void tx_guard_clock(uint32_t ms)
{
    take_touch();
    sat_clock(ms);
    if (!st.keyed) {                    /* the rest between two (TX_GUARD_TOT_REST_MS) */
        st.off_ms = add_sat(st.off_ms, ms);
        if (!st.ptt)
            st.rest_ms = add_sat(st.rest_ms, ms);
        st.clocked = 1;
        if (st.tot_latch && !st.ptt && st.rest_ms >= TX_GUARD_TOT_REST_MS)
            st.tot_latch = 0;           /* let go, and for long enough */
    }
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
    return au.hand ? au.idle_ms : 0xFFFFFFFFu;
}

int tx_guard_ask_max(int src)
{
    return src == TXG_SRC_WSPR || src == TXG_SRC_SSTV || src == TXG_SRC_JT65 || src == TXG_SRC_JT9 || src == TXG_SRC_OLIVIA ||
           src == TXG_SRC_HOTSPOT || src == TXG_SRC_DVPIC ? tx_guard_rules[src].key_s : TX_GUARD_ASK_MAX_S;
}

int tx_guard_ask_s(int src, int sec)
{
    int max = tx_guard_ask_max(src);

    return sec < max ? sec : max;
}

int tx_guard_touched_within(uint32_t ms)
{
    return au.hand && (au.touch != au.touch_seen || au.idle_ms <= ms);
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

/* the key-ups an hour of rule @k for @src keying on @hz in @mode: the
 * BBS's under AUTO where its exception holds, else tx_guard_per_hour */
static int hour_max(int k, int src, uint32_t hz, int mode)
{
    return bbs_auto_excepted(src, hz, mode) ? TX_GUARD_BBS_AUTO_PER_HOUR : tx_guard_per_hour(k);
}

/* TXG_OK, or why the automatic source @src may not key now on @hz in @mode */
static int auto_check(int src, uint32_t hz, int mode)
{
    int k = rule_of(src);
    const struct tx_guard_rule *r = &tx_guard_rules[k];

    take_touch();
    if (r->per_hour && au.hour_n[k] >= hour_max(k, src, hz, mode))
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
    if (pa.bad)
        return TXG_TEMP_SENSOR;
    if (st.temp_stop)
        return TXG_HOT;
    if (pa.armed && pa.late == 2)
        return TXG_TEMP_STALE;
    if (ps.armed && ps.none)
        return TXG_SUPPLY;
    if (ps.armed && ps.high >= TX_GUARD_HIGH_N)
        return ps.wait ? TXG_SUPPLY_WAIT : TXG_SUPPLY_HIGH;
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
static volatile uint8_t release_fpga;   /* it runs on the release's design: nothing to allow */

void tx_guard_test_fpga(int running)
{
    test_fpga_ok = 0;                   /* asked again every time */
    release_fpga = 0;
    test_fpga = running != 0;
}

static int fpga_pin(const char pin[65], const uint8_t sha256[32])
{
    static const char digits[] = "0123456789abcdef";

    for (int i = 0; i < 32; i++)
        if (pin[2 * i] != digits[sha256[i] >> 4] || pin[2 * i + 1] != digits[sha256[i] & 15])
            return 0;
    return 1;
}

int tx_guard_release_fpga_size(uint32_t size)
{
    return size == TXG_RELEASE_FPGA_SIZE || size == TXG_U7_FPGA_SIZE || size == TXG_PREV_FPGA_SIZE;
}

int tx_guard_is_release_fpga(uint32_t size, const uint8_t sha256[32])
{
    static const char pin[] = TXG_RELEASE_FPGA_SHA256, u7[] = TXG_U7_FPGA_SHA256, prev[] = TXG_PREV_FPGA_SHA256;

    _Static_assert(sizeof pin == 65 && sizeof prev == 65, "a SHA-256 is 64 hex digits");
    if (!sha256)
        return 0;
    return (size == TXG_RELEASE_FPGA_SIZE && fpga_pin(pin, sha256)) ||
           (size == TXG_U7_FPGA_SIZE && fpga_pin(u7, sha256)) ||
           (size == TXG_PREV_FPGA_SIZE && fpga_pin(prev, sha256));
}

int tx_guard_release_fpga(uint32_t size, const uint8_t sha256[32])
{
    if (!test_fpga || !tx_guard_is_release_fpga(size, sha256))
        return 0;
    release_fpga = 1;
    test_fpga = test_fpga_ok = 0;       /* as on stock's from here */
    return 1;
}

int tx_guard_test_fpga_state(void)
{
    return !test_fpga ? release_fpga ? TXG_FPGA_RELEASE : TXG_FPGA_STOCK : test_fpga_ok ? TXG_FPGA_ALLOWED : TXG_FPGA_REFUSED;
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

/* wide SSB (tx_guard.h). The value is above tx_guard_emission */
void tx_guard_set_ssb_edges(int lo, int hi)
{
    int fits = lo >= M60_TBW_LO && hi <= M60_TBW_HI && hi > lo;

    if (!st.keyed || !fits)
        ssb_60m = fits;                 /* while keyed: too wide only */
}

void tx_guard_set_ssb_wide(int hz)
{
    if (hz != 4000 && hz != 5000)
        hz = 0;
    if (hz < ssb_wide && st.keyed)
        return;                         /* the SHARC keeps its width to the end */
    ssb_wide = hz;
}

int tx_guard_ssb_wide(void)
{
    return ssb_wide;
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

/* a code plug channel (tx_guard.h): the one the radio is on, the one being
 * set. All 0 at power-on (.bss) and tx_guard_init: the operator's VFO */
static struct {
    volatile uint32_t dial;             /* the radio's frequency as shown (radio.c set_at) */
    struct tx_guard_cp_ch on, next;     /* on.hz 0: the VFO. Written in a critical section */
    volatile unsigned seq;              /* the pick's request's radio_want_seq (asked) */
    volatile uint8_t wait, asked, failed;
    volatile uint8_t named;             /* RADIO_* + 1 asked by name on the pick's frequency since (tx_guard_cp_named) */
    volatile uint8_t gone;              /* the VFO's settings are back, the radio not away yet (tx_guard_cp_leave) */
    volatile uint8_t around;            /* SIMPLEX chosen by hand (duplex.c) */
    volatile uint8_t his;               /* the VFO's settings are in on @on (tx_guard_cp_leave): SIMPLEX there is the VFO's */
    volatile uint8_t air, air_cc;       /* TXG_AIR_*: the frequency, the channel's color code on it */
    volatile uint32_t id;               /* what a key-up would send now, FM or DV (tx_guard_cp_sends) */
} cp;

void tx_guard_cp_sends(uint32_t id)
{
    cp.id = id;
}

void tx_guard_cp_around(int on)
{
    cp.around = on != 0;
}

void tx_guard_set_air(int carrier, int cc)
{
    cp.air = (uint8_t)carrier;
    cp.air_cc = (uint8_t)cc;
}

void tx_guard_cp_pick(void)
{
    taskENTER_CRITICAL();
    cp.next.hz = 0;
    cp.asked = cp.failed = 0;
    cp.wait = 1;                        /* every key-up refused from here until carried out */
    taskEXIT_CRITICAL();
}

void tx_guard_cp_channel(const struct tx_guard_cp_ch *c)
{
    taskENTER_CRITICAL();
    cp.next = *c;
    taskEXIT_CRITICAL();
}

void tx_guard_cp_asked(unsigned seq)
{
    taskENTER_CRITICAL();
    if (cp.wait) {
        cp.seq = seq;
        cp.asked = 1;
        cp.named = 0;
    }
    taskEXIT_CRITICAL();
}

void tx_guard_set_dial(uint32_t shown)
{
    cp.dial = shown;                    /* one word, no RTOS call: BOOT.BIN links radio.c without one */
}

/* in a critical section: the pick's request is @done, or one asked since */
static int cp_pick_by(unsigned done)
{
    return cp.wait && cp.asked && (int)(done - cp.seq) >= 0;
}

int tx_guard_cp_named(uint32_t hz, int mode, unsigned done)
{
    int r;

    taskENTER_CRITICAL();
    r = cp_pick_by(done) && cp.next.hz == hz && cp.next.mode != mode;
    if (r)
        cp.named = (uint8_t)(mode + 1);
    taskEXIT_CRITICAL();
    return r;
}

void tx_guard_cp_tuned(unsigned done, int mode)
{
    taskENTER_CRITICAL();
    if (cp.gone) {
        if (cp.on.hz != cp.dial)
            cp.on.hz = 0;               /* its settings were back before: the VFO */
        cp.gone = 0;
    }
    if (cp_pick_by(done)) {
        cp.asked = 0;
        if (cp.next.hz && cp.dial == cp.next.hz && (mode == cp.next.mode || mode + 1 == cp.named || cp.next.home)) {
            cp.on = cp.next;            /* there: the channel's own rules now */
            if (mode != cp.next.mode && mode + 1 != cp.named)
                cp.on.rx_only = 1;      /* its mode refused, and nowhere to go back to */
            cp.wait = cp.his = 0;
        } else {
            cp.failed = 1;              /* refused, or a later request took the radio elsewhere: still every
                                           key-up refused, until what the pick set is put back (cp_tune.c) */
        }
    }
    taskEXIT_CRITICAL();
}

int tx_guard_cp_failed(void)
{
    return cp.failed;
}

void tx_guard_cp_back(void)
{
    taskENTER_CRITICAL();
    if (cp.failed) {
        if (cp.on.hz != cp.dial)
            cp.on.hz = 0;
        cp.failed = cp.wait = 0;
    }
    taskEXIT_CRITICAL();
}

void tx_guard_cp_drop(void)
{
    taskENTER_CRITICAL();
    if (!cp.asked && !cp.failed)
        cp.wait = 0;
    taskEXIT_CRITICAL();
}

void tx_guard_cp_fail(void)
{
    taskENTER_CRITICAL();
    if (cp.wait) {
        cp.asked = 0;
        cp.failed = 1;
    }
    taskEXIT_CRITICAL();
}

void tx_guard_cp_put(const struct tx_guard_cp_ch *c)
{
    taskENTER_CRITICAL();
    cp.on = *c;
    cp.his = 0;
    taskEXIT_CRITICAL();
}

void tx_guard_cp_leave(void)
{
    taskENTER_CRITICAL();
    if (cp.on.hz)
        cp.gone = cp.his = 1;
    taskEXIT_CRITICAL();
}

int tx_guard_cp_away(void)
{
    return !cp.wait && !cp.gone && cp.on.hz && cp.dial && cp.dial != cp.on.hz;
}

void tx_guard_cp_left(void)
{
    taskENTER_CRITICAL();
    if (cp.on.hz != cp.dial)            /* a pick begun meanwhile too: still every key-up refused, but nothing goes
                                           back to this channel's rules */
        cp.on.hz = 0;
    taskEXIT_CRITICAL();
}

int tx_guard_cp_back_mode(uint32_t hz, int mode)
{
    int r = mode;

    taskENTER_CRITICAL();
    if (cp.wait && cp.asked && cp.next.hz == hz)
        r = cp.next.mode;               /* a pick of @hz not carried out yet: it is still that channel */
    else if (cp.on.hz && cp.on.hz != hz && cp.on.back)
        r = cp.on.back - 1;
    taskEXIT_CRITICAL();
    return r;
}

void tx_guard_cp_hand(int mode, uint32_t id, int cc)
{
    taskENTER_CRITICAL();
    if (cp.on.hz && cp.on.hz == cp.dial && !cp.wait && !cp.gone && !cp.his) {  /* his: what is sent is the VFO's */
        cp.on.mode = (uint8_t)mode;
        cp.on.id = id;                  /* receive only stays so, and the rule */
        cp.on.cc = cc >= 0 && cc <= 15 ? (uint8_t)cc : (uint8_t)TXG_CP_CC_NONE;    /* listened for: the one sent */
    }
    taskEXIT_CRITICAL();
}

int tx_guard_cp_at(uint32_t hz, struct tx_guard_cp_ch *c)
{
    int r;

    taskENTER_CRITICAL();
    r = hz && cp.on.hz == hz;
    if (r)
        *c = cp.on;
    taskEXIT_CRITICAL();
    return r;
}

int tx_guard_cp_on(struct tx_guard_cp_ch *c)
{
    return !cp.wait && !cp.gone && tx_guard_cp_at(cp.dial, c);
}

int tx_guard_cp_vfo(void)
{
    return !cp.wait && !cp.gone && !cp.on.hz;
}

int tx_guard_cp_settled(void)
{
    return !cp.wait && !cp.gone && (!cp.on.hz || (cp.dial == cp.on.hz && !cp.his));
}

int tx_guard_cp_waiting(void)
{
    return cp.wait;
}

/* tx_guard_cp_why for a key-up that would send @id (tx_guard_cp_sends) */
static int cp_why(uint32_t tx_hz, int mode, uint32_t id)
{
    int r = TXG_OK;

    taskENTER_CRITICAL();
    if (cp.wait || cp.gone || (cp.on.hz && cp.dial != cp.on.hz))
        r = TXG_CP_WAIT;
    else if (!cp.on.hz)
        r = TXG_OK;                     /* the operator's own VFO */
    else if (cp.on.rx_only || !cp.on.tx_hz)
        r = TXG_CP_RX_ONLY;
    else if ((tx_hz != cp.on.tx_hz && !(cp.around && !cp.his && tx_hz == cp.on.hz)) || mode != cp.on.mode ||
             ((mode == RADIO_FM || RADIO_MODE_DV(mode)) && (id != cp.on.id || !id || id == TXG_CP_ID_NONE)))
        r = TXG_CP_NOT;
    taskEXIT_CRITICAL();
    return r;
}

int tx_guard_cp_why(uint32_t tx_hz, int mode, int digital)
{
    (void)digital;                      /* data in FM: tx_guard_cp_sends has it (tone_tx_id) */
    return cp_why(tx_hz, mode, cp.id);
}

/* DMR in our own timeslot only, for the key-up about to be asked
 * (tx_guard.h tx_guard_dmr_slot) */
static volatile int dmr_slot;

void tx_guard_dmr_slot(int on)
{
    dmr_slot = on != 0;
}

static int own_slot(int src, int mode)
{
    return dmr_slot && mode == RADIO_DMR && (src == TXG_SRC_MIC || src == TXG_SRC_BT);
}

/* the transmit rule of the channel the radio is on: TXG_OK or why not */
static int cp_rule(int mode)
{
    struct tx_guard_cp_ch c;
    int cc;

    if (!tx_guard_cp_at(cp.dial, &c) || c.rule == TXG_CP_ALWAYS)
        return TXG_OK;
    cc = c.rule == TXG_CP_CC_FREE && mode == RADIO_DMR;
    switch (cc ? cp.air_cc : cp.air) {
    case TXG_AIR_FREE: return TXG_OK;
    case TXG_AIR_BUSY: return cc ? TXG_CP_CC : TXG_BUSY;
    default: return TXG_CP_TELL;
    }
}

/* FreeDV open: its switch at power-on and tx_guard_init (gen_tx.h), then the console's gen_tx_unlock */
static volatile uint8_t fdv_open = GEN_TX_BENCH_FDV;

static volatile uint8_t hotspot_fm;

void tx_guard_set_hotspot_fm(int on)
{
    hotspot_fm = on == 1;
}

int tx_guard_hotspot_fm(void)
{
    return hotspot_fm == 1;
}

void tx_guard_set_fdv_open(int on)
{
    fdv_open = on != 0;
}

int tx_guard_fdv_locked(void)
{
    return !fdv_open;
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

int tx_guard_tot_of(int saved)
{
    return saved >= 1 && saved <= TX_GUARD_TOT_MAX ? saved : TX_GUARD_TOT_DEFAULT;
}

/* a PTT held in the hand */
static int ptt_src(int src)
{
    return src == TXG_SRC_MIC || src == TXG_SRC_BT;
}

/* the longest this transmission may be, as things are */
static uint32_t key_limit(void)
{
    uint32_t limit = (uint32_t)tot_min * 60000u, own = tx_guard_rules[rule_of(au.keyed_src)].key_s * 1000u;
    uint32_t to = st.talk ? TX_GUARD_PIC_TALK_S * 1000u : st.talk_to;

    if (au.keyed_src == TXG_SRC_DVPIC && to > own)      /* voice with a picture (tx_guard_talk) */
        own = to < TX_GUARD_PIC_TALK_S * 1000u ? to : TX_GUARD_PIC_TALK_S * 1000u;
    return own && own < limit ? own : limit;    /* the source's own key-down limit */
}

void tx_guard_talk(int on)
{
    st.talk = on && st.keyed && au.keyed_src == TXG_SRC_DVPIC && st.ptt && !st.ptt_stuck && !ptt_lock;
}

int tx_guard_talking(void)
{
    return st.keyed && st.talk && st.ptt;
}

uint32_t tx_guard_left_ms(void)
{
    uint32_t limit = key_limit(), at = st.keyed_ms;

    return st.keyed && at < limit ? limit - at : 0;
}

int tx_guard_elapse(uint32_t ms)
{
    uint32_t limit;

    if (!st.keyed)
        return TXG_OK;
    st.keyed_ms = add_sat(st.keyed_ms, ms);
    if (st.talk) {
        st.talk_to = add_sat(st.keyed_ms, TX_GUARD_PIC_TAIL_MS);
        st.ptt_ms = add_sat(st.ptt_ms, ms);
    }
    limit = key_limit();
    if (ptt_src(au.keyed_src))
        st.ptt_ms = st.keyed_ms;
    if (sw.open && sweep_src(au.keyed_src))
        sw.air_ms = add_sat(sw.air_ms, ms);     /* the sweep's time on the air */
    if (st.keyed_ms < limit)
        return TXG_OK;
    if (!st.tot_latch) {
        st.tot_latch = 1;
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

/* @src's own line held since the start, never let go */
static int held_since_start(int src)
{
    return ((src == TXG_SRC_MIC || src == TXG_SRC_BT) && st.ptt_stuck) || (src == TXG_SRC_KEY && st.key_stuck);
}

/* What tx_guard asks of every key-up by @src that would send @id: TXG_OK,
 * or the first refusal. It only looks (no note, no count, nothing granted
 * or taken): tx_guard_may_key asks it, and the screen's TX mark for the
 * hand mic (tx_guard_ptt_why), so a rule added here is in both.
 * *@state: 1 if all but the place (the frequency, the channel there) says
 * yes; an automatic source's own checks (tx_guard_may_key) come there */
static int key_why(int src, uint32_t hz, int mode, int digital, uint32_t id, int *state)
{
    int chan = cp_why(hz, mode, id);            /* a code plug channel's, asked once */
    int why = !tx_enabled ? TXG_TX_OFF          /* the master switch first, for every source */
              : hold != TXG_HOLD_NONE ? TXG_REGION
              : card_work || leaving || switching_off ? TXG_CARD_WORK    /* an online update at work, or the program ending */
              : test_fpga && !test_fpga_ok ? TXG_TEST_FPGA
              : tx_guard_rx_only_mode(mode) ? TXG_RX_ONLY       /* ISB while locked: receive only */
              : digital && tx_guard_dsb_mode(mode) ? TXG_DSB_DATA   /* DSB: voice only */
              : rx_page ? TXG_RX_PAGE                           /* POCSAG, AIS, dPMR: receive only */
              : chan != TXG_OK ? chan                             /* a code plug channel (tx_guard.h) */
              : mode == RADIO_FDV && tx_guard_fdv_locked() ? TXG_LOCKED     /* FreeDV: bench lock */
              : src == TXG_SRC_VOX && !tx_guard_vox_mode(mode, digital) ? TXG_VOX_MODE  /* VOX: voice only */
              : (src == TXG_SRC_MIC || src == TXG_SRC_BT || src == TXG_SRC_KEY || src == TXG_SRC_VOX) && ptt_lock
                ? TXG_PTT_LOCK
              : tx_guard_latched();

    if (why == TXG_OK && held_since_start(src))
        why = TXG_HELD_START;           /* a fresh press is needed */
    *state = why == TXG_OK;
    if (why == TXG_OK)
        why = tx_guard_freq_src(src, hz, mode, digital);
    if (why == TXG_OK)
        why = tx_guard_seg_why(src, hz, mode, digital);     /* the US plan: what is sent, where 97.305(c) allows it */
    if (why == TXG_OK && TXG_SRC_AUTOMATIC(src) && !four_m_open() && emission_in_4m(hz, mode, digital))
        why = TXG_BENCH_4M;             /* the bench path: the operator's own keying only */
    if (why == TXG_OK && TXG_SRC_AUTOMATIC(src) && !TX_GUARD_60M_CHECKED && m60_rules(hz))
        why = TXG_BENCH_60M;            /* ... and 60 m's */
    if (why == TXG_OK && src != TXG_SRC_WSPR && (digital || TXG_SRC_AUTOMATIC(src)) && emission_in_630m(hz, mode, digital))
        why = TXG_630M;                 /* the operator's own keying, and WSPR's press */
    if (why == TXG_OK && mode == RADIO_DMR && !own_slot(src, mode) && cp.dial
        && (hz > cp.dial ? hz - cp.dial : cp.dial - hz) >= TX_GUARD_DMR_SHIFT)
        why = TXG_DMR_RPT;              /* a repeater's input: the other slot's call would be covered */
    if (why == TXG_OK && own_slot(src, mode))
        return why;                     /* its slot is free: modes/dmr_rpt.c read that from the repeater itself */
    if (why == TXG_OK && bcl_on && bcl_busy && (mode == RADIO_FM || RADIO_MODE_DV(mode)))
        why = TXG_BUSY;                 /* Busy Lockout: last, so only a yes becomes a no */
    if (why == TXG_OK)
        why = cp_rule(mode);            /* the code plug channel's transmit rule: the same */
    return why;
}

int tx_guard_ptt_why(uint32_t hz, int mode, int digital, uint32_t id)
{
    int state;

    return key_why(TXG_SRC_MIC, hz, mode, digital, id, &state);
}

/* @src has TXG_OK: the next key-up's, and whether the segments' rule knew
 * what it sends (tx_guard_keyed_seg) */
static void grant(int src, int mode, int digital)
{
    au.granted = src;
    au.any = seg_sends(src, mode, digital) == E_ANY;
}

int tx_guard_may_key(int src, uint32_t hz, int mode, int digital)
{
    int state, why = key_why(src, hz, mode, digital, cp.id, &state);

    if (state && TXG_SRC_AUTOMATIC(src)) {      /* its own checks: before the place's answer */
        int own = sweep_src(src) ? sweep_check(src)
                  : src == TXG_SRC_TUNE && !tn.open ? TXG_LOCKED : auto_check(src, hz, mode);

        if (own != TXG_OK)
            why = own;
    }
    if (why != TXG_OK) {
        note_set("TX refused:", tx_guard_why_text(why));
        if (src >= 0 && src < TXG_SRC_N) {
            refused.why[src] = (uint8_t)why;
            __asm__ volatile("" ::: "memory");  /* the why before the count */
            refused.n[src]++;
        }
    } else {
        grant(src, mode, digital);      /* the next key-up's */
        if (!st.keyed)
            m630_keyed = emission_in_630m(hz, mode, digital);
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

int tx_guard_keyed_seg(uint32_t hz, int mode, int digital)
{
    if (!st.keyed || au.keyed_any)
        return TXG_OK;
    return tx_guard_seg_why(au.keyed_src, hz, mode, digital);
}

static volatile uint32_t keyups_n;

uint32_t tx_guard_keyups(void)
{
    return keyups_n;
}

void tx_guard_keyed(int on)
{
    if (on) {
        au.keyed_src = au.granted;
        au.keyed_any = au.any;
        st.folded = 0;
        st.hi_fold = st.hi_trip = 0;
        st.fast_hi = st.fast_full = 0;
        /* a PTT keyed again before a second's rest: its timer goes on (one
           that flaps never starts it again), whoever keyed between, and
           without their time. The others from 0: the pauses of Morse and
           of speech are no fault of the key and VOX */
        if (!st.clocked || st.off_ms >= TX_GUARD_TOT_REST_MS)
            st.ptt_ms = 0;
        st.keyed_ms = ptt_src(au.keyed_src) ? st.ptt_ms : 0;
        st.talk = 0;
        st.talk_to = 0;
        ps.kept = ps.low = 0;           /* the source looked at again for each transmission */
        ps.was_dc = ps.dc;
        ps.miss = ps.dc ? 0 : TX_GUARD_DC_MISS;     /* not on DC now: the battery's from the start */
        __asm__ volatile("" ::: "memory");      /* its source before the count */
        keyups_n++;
    }
    if (!on && st.keyed) {
        st.off_ms = st.rest_ms = 0;     /* the rest starts now */
        if (au.keyed_src == TXG_SRC_TUNE)
            tn.open = 0;                /* one key-up a tune */
    }
    st.keyed = on != 0;
    st.beats++;
}

void tx_guard_ptt(int held)
{
    if (!st.ptt_told) {
        st.ptt_told = 1;
        st.ptt_stuck = held != 0;       /* held since before the first look: nobody pressed it */
    }
    if (held && !st.ptt && !st.ptt_stuck)
        tx_guard_operator();            /* a press: a touch (held down is not a new one) */
    if (!held)
        st.ptt_stuck = 0;
    st.ptt = held != 0;
    if (held)
        st.rest_ms = 0;
    if (!held && !st.keyed && (!st.clocked || st.rest_ms >= TX_GUARD_TOT_REST_MS))
        st.tot_latch = 0;               /* as stock's: let go, and it may key again; here for a second,
                                           so a PTT that flaps does not (tx_guard_clock counts it) */
}

void tx_guard_key(int held)
{
    if (!st.key_told) {
        st.key_told = 1;
        st.key_stuck = 1;               /* until seen open: its first reading may be a noisy line's */
        st.key_open = 0;
    }
    if (held)
        st.key_open = 0;
    else if (st.key_stuck && ++st.key_open >= TXG_KEY_OPEN_POLLS)
        st.key_stuck = 0;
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

static int temp_bad(int counts)
{
    return counts >= TX_GUARD_TEMP_OPEN || counts <= TX_GUARD_TEMP_SHORT;
}

/* stock's two flags from a good reading; @cool: under 371 ends them */
static int temp_level(int counts, int cool)
{
    int level = counts >= TX_GUARD_TEMP_STOP ? 3 : counts >= TX_GUARD_TEMP_DOWN ? 2
                : counts >= TX_GUARD_TEMP_CLEAR ? 1 : 0;

    switch (level) {
    case 0:
        if (cool)
            st.temp_down = st.temp_stop = 0;
        break;
    case 1:                             /* as it was */
        break;
    case 2:
        if (!st.temp_down)
            note_set("TX power held at MIN:", tx_guard_why_text(TXG_HOT));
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

int tx_guard_temp(int counts)
{
    if (temp_bad(counts)) {
        if (!pa.bad)
            note_set("TX inhibited:", tx_guard_why_text(TXG_TEMP_SENSOR));
        pa.bad = 1;
        return -1;
    }
    pa.bad = 0;
    return temp_level(counts, 1);
}

int tx_guard_hot(void)
{
    return st.temp_stop || pa.bad;
}

/* a new reading in force, @c, counted: tx_guard.h's threes */
static void temp_count(int c)
{
    if (temp_bad(c)) {
        pa.odd = !pa.judged || pa.odd >= TX_GUARD_TEMP_BAD ? TX_GUARD_TEMP_BAD : pa.odd + 1;
        pa.good = pa.cool = 0;
        return;
    }
    if (pa.odd && ++pa.good >= TX_GUARD_TEMP_BAD)
        pa.odd = pa.good = 0;
    if (c < TX_GUARD_TEMP_CLEAR && pa.cool < TX_GUARD_TEMP_COOL)
        pa.cool++;
}

void tx_guard_temp_feed(uint32_t ms, uint32_t word, uint32_t age)
{
    int c = (int)(word & 0x3FF), was = pa.late;
    int fresh = word >> 16 && word != pa.word && (pa.have || c != 0x3FF);       /* a new one */

    pa.armed = 1;
    if (fresh) {
        pa.real = c;
        pa.age = age;                   /* it may have come long before this look */
        if (!pa.have)
            pa.late = 0;                /* the first since the start: it is there */
        else if (pa.late && ++pa.fresh >= TX_GUARD_TEMP_FRESH)
            pa.late = 0;
        pa.have = 1;
    } else {
        pa.age = add_sat(pa.age, ms);
    }
    if (!pa.have || pa.age >= TX_GUARD_TEMP_LOST_MS)
        pa.late = 2;
    else if (pa.age >= TX_GUARD_TEMP_OLD_MS && !pa.late)
        pa.late = 1;
    if (!pa.have || pa.age >= TX_GUARD_TEMP_OLD_MS)
        pa.fresh = 0;
    pa.word = word;
    if (pa.late > was && pa.have && (pa.late == 2 || st.keyed))
        note_set(pa.late == 2 ? "TX inhibited:" : "TX power held at MIN:", tx_guard_why_text(TXG_TEMP_STALE));
    if (!pa.have)
        return;
    c = pa.real;                        /* the hotter of the two; a bad sensor is never hidden */
    if (pa.forced1 && c > TX_GUARD_TEMP_SHORT && c < TX_GUARD_TEMP_OPEN && pa.forced1 - 1 > c)
        c = pa.forced1 - 1;
    pa.used = c;
    if (c >= TX_GUARD_TEMP_CLEAR)       /* "tx temp" too, between two reports */
        pa.cool = 0;
    if (fresh)
        temp_count(c);
    if (temp_bad(c)) {                  /* the drive at MIN from the first (held_at_min) */
        if (pa.odd >= TX_GUARD_TEMP_BAD)
            tx_guard_temp(c);
        return;
    }
    if (!pa.odd)
        pa.bad = 0;                     /* the sensor reads again: the heat is what it says */
    if (!pa.judged) {
        pa.judged = 1;
        if (c >= TX_GUARD_TEMP_CLEAR)   /* warm at the start: it may have been too hot before */
            temp_level(TX_GUARD_TEMP_DOWN, 0);
    }
    temp_level(c, pa.cool >= TX_GUARD_TEMP_COOL);
}

int tx_guard_temp_force(int counts, int local)
{
    if (!local || counts < -1 || counts > 1023)
        return -1;
    pa.forced1 = counts + 1;
    return 0;
}

void tx_guard_thermal(struct tx_guard_thermal *t)
{
    t->counts = pa.have ? pa.used : -1;
    t->real = pa.have ? pa.real : -1;
    t->forced = pa.forced1 - 1;
    t->down = st.temp_down;
    t->stop = tx_guard_hot();
    t->bad = pa.bad;
    t->late = pa.armed ? pa.late : 2;
    t->age_ms = pa.age;
}

const char *tx_guard_thermal_text(void)
{
    return !pa.armed || !pa.have ? "not read since the start: no transmit"
           : pa.bad ? "the sensor open or shorted: no transmit"
           : st.temp_stop ? "TOO HOT: no transmit until under 371"
           : pa.late == 2 ? "no new reading: no transmit"
           : pa.late ? "no new reading: the drive at MIN"
           : pa.odd ? "a reading no good sensor gives: the drive at MIN"
           : st.temp_down ? "hot: the drive at MIN until under 371" : "ok";
}

/* -------------------------------------------------------- the supply */

/* told that the radio is not on external DC, or not told that it is */
static int as_battery(void)
{
    return ps.armed && (!ps.dc || (ps.kept && st.keyed));
}

int tx_guard_vdl_of(int tenths)
{
    return tenths <= 4 ? 0 : (tenths - 4) * 1709 / 100 * 1023 / 3300;   /* stock's own steps */
}

int tx_guard_vdl_mv(int counts)
{
    return counts < 0 ? -1 : (int)((int64_t)counts * 3300 * 10000 / 1023 / 1709) + 400;
}

int tx_guard_supply_cal(const uint8_t *b)
{
    ps.cal = 0;
    __asm__ volatile("" ::: "memory");
    for (int i = 0; i < 4; i++)
        ps.th[i] = b ? tx_guard_vdl_of(b[i]) : 0;
    if (!b)
        return 0;
    for (int i = 0; i < 4; i++)
        if (b[i] < 50 || b[i] > 150)
            return 0;
    if (!(b[3] < b[2] && b[2] <= b[1] && b[1] < b[0]))
        return 0;
    __asm__ volatile("" ::: "memory");
    ps.cal = 1;
    return 1;
}

/* a new reading of the supply: too high? (tx_guard.h) */
static void supply_high(int r)
{
    if (ps.forced1 - 1 > r)
        r = ps.forced1 - 1;             /* the higher of the two */
    if (r != 0x3FF)
        ps.seen = 1;
    if (r >= TX_GUARD_VDL_HIGH)
        ps.wait = !ps.seen;             /* only the words for it: refused either way */
    if (r >= TX_GUARD_VDL_HIGH) {
        ps.good = 0;
        if (ps.high < TX_GUARD_HIGH_N && ++ps.high == TX_GUARD_HIGH_N && st.keyed)
            note_set("TX off:", tx_guard_why_text(ps.wait ? TXG_SUPPLY_WAIT : TXG_SUPPLY_HIGH));
    } else if (ps.high >= TX_GUARD_HIGH_N && r >= TX_GUARD_VDL_HIGH_BACK) {
        ps.good = 0;                    /* not low enough again */
    } else if (ps.high && ++ps.good >= TX_GUARD_HIGH_N) {
        ps.high = ps.good = 0;
    }
}

int tx_guard_supply_force(int counts, int local)
{
    if (!local || counts < -1 || counts > 1023)
        return -1;
    ps.forced1 = counts + 1;
    return 0;
}

void tx_guard_supply_feed(uint32_t ms, uint32_t word, uint32_t age, int power, unsigned polls, uint32_t power_age)
{
    int r = (int)(word & 0x3FF);

    if (word >> 16 && word != ps.word) {        /* a new VDL */
        ps.age = age;
        ps.vdl = r + 1;
        supply_high(r);
        if (r >= TX_GUARD_VDL_FULL)
            ps.level1 = 0;              /* no sample, or past the scale: not known */
        else if (!ps.level1 || r < ps.level1 - 1)
            ps.level1 = r + 1;          /* falling: at once */
        else if (r > ps.level1 - 1 + TX_GUARD_VDL_STEP)
            ps.level1 = r + 1 - TX_GUARD_VDL_STEP;
        if (ps.cal && ps.level1) {      /* not known: as it was */
            int low = ps.level1 - 1 <= ps.th[3];

            if (!st.keyed) {
                ps.none = low;
            } else if (low && ++ps.low >= TX_GUARD_SUPPLY_LOW && !ps.none) {
                /* the third of this transmission, running or not: a supply
                   that gives way whenever the drive comes up is empty */
                note_set("TX off:", tx_guard_why_text(TXG_SUPPLY));
                ps.none = 1;
            }
        }
        if (st.keyed && ps.miss < TX_GUARD_DC_MISS && (r >= TX_GUARD_VDL_FULL || r <= ps.th[1]))
            ps.miss++;
    } else {
        ps.age = add_sat(ps.age, ms);
    }
    if (ps.age >= TX_GUARD_VDL_OLD_MS)
        ps.level1 = 0;                  /* not known any more */
    ps.word = word;
    if (polls != ps.polls) {
        ps.polls = polls;
        ps.told = 1;
        ps.pwr_age = power_age;
    } else {
        ps.pwr_age = add_sat(ps.pwr_age, ms);
    }
    if (power >= 0)
        ps.power1 = power + 1;
    if (!ps.told || ps.pwr_age >= TX_GUARD_PWR_OLD_MS)
        ps.power1 = 0;                  /* the charger has not answered: not known */
    ps.dc = ps.power1 - 1 == TXG_PWR_DC && ps.cal && ps.level1 && ps.level1 - 1 > ps.th[1];
    /* the battery's until this one ends. One VDL alone that external DC does
       not give lowers the drive too, but only while it is the last */
    if (st.keyed && !ps.dc && !ps.kept &&
        (ps.miss >= TX_GUARD_DC_MISS || ps.power1 - 1 != TXG_PWR_DC || !ps.cal || ps.age >= TX_GUARD_VDL_OLD_MS)) {
        ps.kept = 1;
        if (max_pct > TX_GUARD_BATT_MAX_PCT && ps.was_dc)
            note_set("TX power lowered:", "no external DC: 5 W at most");
    }
    ps.armed = 1;
}

uint8_t tx_guard_supply_drive(const uint8_t *t, uint8_t d)
{
    int v = ps.level1 - 1, p25, p50, p100, lo, c;
    const volatile int *th = ps.th;

    if (!ps.armed || !t)
        return d;
    p25 = t[4], p50 = t[5], p100 = t[6];
    if (!ps.cal || v < 0)
        c = p50;                        /* not known: 5 W at most */
    else if (v <= th[3])
        c = 0;
    else if (v < th[2])
        c = p25 + (p50 - p25) * (v - th[3]) / (th[2] - th[3]);
    else if (v <= th[1])
        c = p50;
    else if (v >= th[0] || !p100)
        c = d;
    else {
        lo = (p50 + p100) / 2 * d / p100;
        c = lo + (d - lo) * (v - th[1]) / (th[0] - th[1]);
        if (c < p50)
            c = p50;
    }
    return (uint8_t)(c < d ? c : d);
}

void tx_guard_supply(struct tx_guard_supply *s)
{
    s->power = ps.power1 - 1;
    s->dc = ps.armed && !as_battery();
    s->kept = st.keyed && ps.kept && ps.dc;
    s->vdl = ps.vdl - 1;
    s->vdl_mv = tx_guard_vdl_mv(s->vdl);
    s->level = ps.level1 - 1;
    s->cal = ps.cal;
    for (int i = 0; i < 4; i++)
        s->th[i] = ps.th[i];
    s->none = ps.armed && ps.none;
    s->high = ps.armed ? ps.high : 0;
    s->wait = s->high && ps.wait;
    s->forced = ps.forced1 - 1;
}

const char *tx_guard_ceiling_text(void)
{
    int c = tx_guard_ceiling(), v = ps.level1 - 1;

    if (bench4m && c == TX_GUARD_4M_BENCH_PCT)
        return "the 4 m bench check";
    if (bench60m && c == bench60m && c < max_pct)
        return "the 60 m bench check";
    if (as_battery() && c < max_pct && c <= batt_pct && c < TX_GUARD_POWER_MAX_PCT)
        return ps.dc ? "external DC was lost in this transmission"
               : ps.power1 - 1 == TXG_PWR_BATTERY ? "on the battery"
               : ps.power1 - 1 == TXG_PWR_USB ? "USB power counts as the battery"
               : ps.power1 - 1 != TXG_PWR_DC ? "power source not known: as on the battery"
               : !ps.cal ? "the radio's supply thresholds were not read: as on the battery"
               : v < 0 ? "the supply's voltage is not known: as on the battery"
                       : "the DC supply's voltage is low: as on the battery";
    return c < max_pct ? "the build's cap" : "Max TX Power";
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
    if (tx_guard_tune_keyed()) {        /* a tune starts on a bad SWR (tx_guard.h) */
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

int tx_guard_refl_full(int refl)
{
    return refl >= TX_GUARD_REFL_FULL;
}

int tx_guard_swr_fast(int gamma, int forl)
{
    return tx_guard_swr_fast_at(gamma, forl, 0);
}

int tx_guard_swr_fast_at(int gamma, int forl, int full)
{
    int over;

    if (!st.keyed || gamma < 0 || forl <= TX_GUARD_FORL_MIN) {
        st.fast_hi = st.fast_full = 0;
        return 0;
    }
    over = !tx_guard_tune_keyed() && gamma > tx_guard_gamma_of(TX_GUARD_TRIP_SWR10);
    st.fast_hi = over ? st.fast_hi + 1 : 0;
    st.fast_full = over || full ? st.fast_full + 1 : 0;
    if ((st.fast_hi < TX_GUARD_FAST_SAMPLES && st.fast_full < TX_GUARD_FAST_FULL) || st.swr_latch)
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

/* the drive at MIN whatever is asked: folded back (SWR), hot, or how hot
 * not known any more */
static int held_at_min(void)
{
    return st.folded || st.temp_down || (pa.armed && (pa.late || pa.odd)) || (ps.armed && ps.high);
}

uint8_t tx_guard_drive_target(const uint8_t *t, int pct, int by_hand)
{
    uint8_t cap, d;

    if (!t)
        return 0;
    cap = tx_guard_drive_of(t, tx_guard_ceiling_now());   /* Max TX Power, under the build cap; the hotspot's own */
    if (held_at_min())
        d = t[0];                       /* MIN */
    else if (by_hand >= 0)
        d = (uint8_t)(by_hand > 0xFF ? 0xFF : by_hand);
    else
        d = tx_guard_drive_of(t, tx_guard_power(pct));
    return tx_guard_supply_drive(t, d > cap ? cap : d);    /* and what the supply's voltage allows */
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
    auto_count(TXG_SRC_SWEEP);          /* a sweep: one against its hour and gap */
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

    m = sat_cap(xvert_cap(m));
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
    if (!tx_guard_sweep_keyed() || held_at_min())
        return tx_guard_supply_drive(t, t[0]);  /* not the sweep's: MIN; folded back: MIN */
    return tx_guard_supply_drive(t, tx_guard_drive_of(t, tx_guard_sweep_ceiling()));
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

/* ------------------------------------------------- a tuner's carrier */

int tx_guard_tune_begin(int pct)
{
    int why = !tx_enabled ? TXG_TX_OFF
              : tn.open || sw.open || st.keyed || pct < 1 || pct > TX_GUARD_TUNE_MAX_PCT ? TXG_LOCKED : TXG_OK;

    if (why != TXG_OK) {
        note_set("Tune refused:", tx_guard_why_text(why));
        return why;
    }
    tn.pct = pct;
    __asm__ volatile("" ::: "memory");  /* its power before it opens */
    tn.open = 1;
    return TXG_OK;
}

void tx_guard_tune_end(void)
{
    if (!tx_guard_tune_keyed())
        tn.open = 0;                    /* keyed: its key-up's end closes it */
}

int tx_guard_tune_keyed(void)
{
    return st.keyed && tn.open && au.keyed_src == TXG_SRC_TUNE;
}

int tx_guard_gamma_refl(int gamma, int refl)
{
    return gamma >= 0 && tx_guard_refl_full(refl) ? 1023 : gamma;
}

uint8_t tx_guard_climb(uint8_t now, uint8_t target, int slow)
{
    int step = slow ? 1 : TX_GUARD_SLEW_UP;

    if (target > now && target - now > step)
        return (uint8_t)(now + step);
    return target;
}

uint8_t tx_guard_slew(uint8_t now, uint8_t target)
{
    return tx_guard_climb(now, target, 0);
}

uint8_t tx_guard_protect(struct tx_guard_protect *p, uint8_t now, uint8_t target, int gamma, int refl_mw, int ma,
                         int forl)
{
    int d = now, high = 0, low = 1, hard = 0;

    if (gamma >= 0 && refl_mw >= 0) {
        high = refl_mw > TXG_PROTECT_REFL_MW, low = refl_mw < TXG_PROTECT_BACK_MW;
        hard = refl_mw > TXG_PROTECT_HARD_MW;
    } else if (gamma >= 0) {
        high = gamma >= TXG_PROTECT_FOLD_G, low = gamma < TXG_PROTECT_BACK_G;
    }
    p->why = hard || high ? TXG_PROTECT_SWR : ma >= TXG_PROTECT_FOLD_MA ? TXG_PROTECT_CURRENT : TXG_PROTECT_OK;
    if (hard)
        d /= 2;                         /* far over: halved */
    else if (p->why != TXG_PROTECT_OK)
        d -= d / 8 > 0 ? d / 8 : 1;     /* fold back */
    else if (low && d < target)
        d = tx_guard_climb(now, target, p->lowered || forl <= TX_GUARD_FORL_MIN);
    if (d > target)
        d = target;                     /* RF POWER turned down meanwhile */
    if (d < 0)
        d = 0;
    if (d < now)
        p->lowered = 1;
    return (uint8_t)d;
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
        "bench60m", "bench630m", "temp", "volt",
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
    st.fast_hi = st.fast_full = 0;
    st.fault = st.missed = 0;
    st.keyed_ms = st.ptt_ms = 0;
    st.talk = 0;
    st.talk_to = 0;
    st.tot_latch = 0;
    st.ptt_told = st.key_told = st.ptt_stuck = st.key_stuck = st.key_open = 0;
    st.temp_down = st.temp_stop = 0;
    st.off_ms = st.rest_ms = TX_GUARD_TOT_REST_MS;     /* nothing before it */
    st.clocked = 0;
    memset((void *)&pa, 0, sizeof pa);  /* no reading, nothing forced */
    memset((void *)&ps, 0, sizeof ps);
    batt_pct = TX_GUARD_BATT_MAX_PCT;
    st.swr_src = TXG_SRC_MIC;
    sw.open = sw.id_done = 0;
    tn.open = tn.pct = 0;
    sw.air_ms = 0;
    tot_min = TX_GUARD_TOT_DEFAULT;
    st.seen = st.beats;
    ptt_lock = 0;                       /* off at every start (Bruce 2026-12-19) */
    bcl_on = bcl_busy = 0;              /* Busy Lockout: OFF until the settings say */
    bbs_auto = 0;                      /* the BBS's AUTO OFF at every start */
    hs_unattended = 0;                 /* the hotspot's too */
    au.hand = 0;                        /* power-on is no touch (tx_guard.h) */
    au.touch_seen = au.touch;
    au.idle_ms = 0;
    au.granted = au.keyed_src = TXG_SRC_MIC;    /* radio.c keys only after TXG_OK, which sets it */
    au.any = au.keyed_any = 0;
    for (int k = 0; k < TXG_SRC_N; k++) {
        au.tries[k] = au.hour_n[k] = au.replied[k] = 0;
        au.since_ms[k] = 0xFFFFFFFFu;   /* none yet: no gap to wait */
        au.hour_ms[k] = 0;
    }
    for (int i = 0; i < TXG_EXC_N; i++) {
        au.sess[i] = 0;
        au.sess_ms[i] = 0;
    }
    radio_jp = TX_GUARD_RADIO_JP;
    bench4m = 0;                        /* never saved: off at every start */
    bench60m = 0;
    bench630m = 0;
    sat.how = TXG_SAT_NONE;
    us_class = TXG_CLASS_NONE;          /* until the settings say it (tx_guard_set_class) */
    xv.how = TXG_XV_NONE;               /* until the settings say it was on (tx_guard_load_xvert) */
    m4 = 0;                             /* until the settings say ON */
    m630 = m630_keyed = 0;              /* until the settings say ON */
    radio_plan = TXG_REGION_US;
    chosen = -1;
    region_update();
    hold = TXG_HOLD_NONE;
    card_work = 0;
    leaving = 0;
    switching_off = 0;
    tx_enabled = 0;                     /* Transmit OFF; Max TX Power the default until the settings say otherwise */
    max_pct = TX_GUARD_MAX_POWER_DEFAULT;
    hotspot_pct = TX_GUARD_HOTSPOT_PCT;
    test_fpga = test_fpga_ok = 0;
    release_fpga = 0;
    rx_only = 0;
    dsb = 0;
    ssb_wide = 0;
    ssb_60m = 0;
    rx_page = 0;
    memset((void *)&cp, 0, sizeof cp);
    fdv_open = GEN_TX_BENCH_FDV;
    hotspot_fm = 0;
    note.seq = note.shown = 0;
    note.text[0] = 0;
    memset((void *)&refused, 0, sizeof refused);
}
