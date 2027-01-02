/* sweep_tx: the antenna analyzer's SWR sweep (app/sweep_tx.c) on the PC,
 * with tx_guard's own decisions (drivers/tx_guard.c) and radio.c played
 * by the test from a fake bridge (an SWR for each frequency): the plan
 * inside the band plan's edges (US and Japan), the summary (minimum, 2:1
 * bandwidth, over 5:1), every refusal of a start in its order, a whole
 * sweep into a dummy load and into an antenna with steps over 5:1 (each
 * unkeyed at once, marked, and the sweep going on), the 5 % ceiling used
 * by the sweep's own keying and by nothing else, the CW ID with the
 * callsign at the end, and every way it stops: STOP, the page closing,
 * Transmit OFF, the lock, a refusal, the watchdog, no calibration, too
 * little power, sweeps an hour and the rest between. */
#include <stdio.h>
#include "host.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "gen_tx.h"
#include "cw_key.h"
#include "sweep_tx.h"
#include "cp_tune.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd = 1;

#include "../drivers/tx_guard.c"
#include "../app/station.c"

/* ---- gen_tx's lock and arming, as gen_tx.c does them for GEN_TX_SWEEP
 * (test_gen_tx checks gen_tx.c itself) */
static int unlocked, armed, gen_busy;

int gen_tx_locked(int kind)
{
    return kind != GEN_TX_SWEEP || !unlocked;
}

int gen_tx_arm(int kind)
{
    if (!tx_guard_enabled())
        return TXG_TX_OFF;
    if (gen_tx_locked(kind))
        return TXG_LOCKED;
    if (!tx_guard_touched_within(GEN_TX_PRESS_MS))
        return TXG_NO_OPERATOR;
    armed = 1;
    return TXG_OK;
}

void gen_tx_disarm(int kind)
{
    if (kind == GEN_TX_SWEEP)
        armed = 0;
}

int gen_tx_armed(int kind)
{
    return kind == GEN_TX_SWEEP && armed && !gen_tx_locked(kind);
}

const struct gen_tx_mode *gen_tx_now(void)
{
    return gen_busy ? (const struct gen_tx_mode *)&gen_busy : 0;
}

/* ---- the CW keyer: the ID's text, queued for TXG_SRC_SWEEP_ID */
static char id_text[64];
static int id_queued, id_sends, id_sent_hz;

int cw_key_send_id(const char *t, int wpm, int mode)
{
    if (!tx_guard_enabled())
        return TXG_TX_OFF;
    if (mode != RADIO_CW && mode != RADIO_CWR)
        return TXG_NO_MODE;
    if (wpm < CW_KEY_WPM_MIN || wpm > CW_KEY_WPM_MAX || id_queued)
        return TXG_LOCKED;
    snprintf(id_text, sizeof id_text, "%s", t);
    id_queued = 1;
    id_sends++;
    radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_SWEEP_ID);
    return TXG_OK;
}

/* ---- radio.c, played: the request, the band plan's and tx_guard's
 * checks as tx_poll makes them, the drive as tx_drive_of() sets it, the
 * bridge's readings, the SWR trip, the key-down limits */
static int want_src = TXG_SRC_AUTO;
static uint32_t req_hz;
static int req_mode = -1, tunes;

void radio_tx_ask(int seconds, int src)
{
    want_src = src;
    radio_want_tx = seconds;
}

void radio_request(uint32_t hz, int mode)
{
    req_hz = hz;
    req_mode = mode;
}

/* the fake bridge: an SWR x 10 for each frequency (0: no calibration) */
static int (*bridge)(uint32_t hz);
static int forl_full = 400;             /* FORL once the drive is up */
static int nocal;

int radio_tx_gamma(int band, int forl, int refl)
{
    (void)band;
    (void)forl;
    return nocal ? -1 : refl;           /* the test puts |G| in REFL */
}

int radio_tx_swr_x10(int gamma)
{
    if (gamma < 0)
        return -1;
    if (gamma >= 1000)
        return 999;
    return (10 * (1023 + gamma) + (1023 - gamma) / 2) / (1023 - gamma);
}

/* the power table (MIN 1 5 10 25 50 100 TUNE) */
static const uint8_t table[8] = { 0x10, 0x18, 0x30, 0x48, 0x70, 0xA0, 0xE0, 0xE8 };
static int rf_power = 100;              /* RF POWER as the operator left it */

static uint8_t drive_of(void)           /* radio.c tx_drive_of() */
{
    if (tx_guard_sweep_keyed())
        return tx_guard_sweep_drive(table);
    return tx_guard_drive_target(table, rf_power, -1);
}

static struct {
    int src, cw;
    uint32_t ms, ask_ms, hz;
    uint8_t drive;
    uint32_t valid_ms;                  /* FORL first over the floor */
} k;
static int keyups, keyups_src[TXG_SRC_N + 1], outside, cw_keyups;
static uint8_t max_drive[TXG_SRC_N + 1];
static uint32_t over5_on_ms;            /* the longest key-down of a step that tripped */
static uint32_t over5_late_ms;          /* ... from its first reading over the floor */
static int stop_writes;

static void off(void)
{
    radio_tx.on = 0;
    tx_guard_keyed(0);
    if (k.cw)
        id_queued = 0;                  /* the keyer done, or stopped */
    k.cw = 0;
}

/* a code plug channel the radio is on at @cp_at; cp_tune.c's calls for a
 * page that borrows the radio: from @from_ch (0 the operator's VFO) */
static uint32_t cp_at;
static struct tx_guard_cp_ch cp_ch;
static uint16_t from_ch;
static int homes;
static uint32_t home_hz;
static int home_mode;
void cp_tune_from(struct cp_tune_way *w)
{
    memset(w, 0, sizeof *w);
    w->c.ch = from_ch;
    w->hz = radio.hz;
    w->mode = radio.mode;
}
int cp_tune_home(const struct cp_tune_way *w, uint32_t hz, int mode)
{
    CHECK_EQ(w->c.ch, from_ch);
    homes++;
    home_hz = hz;
    home_mode = mode;
    return w->c.ch != 0;                  /* its way back to the channel, not radio_request's */
}

static void radio_poll_10ms(void)
{
    int want = radio_want_tx, src = want_src;

    host_rtos_ticks += 10;
    tx_guard_ptt(0);
    tx_guard_beat();
    tx_guard_clock(10);
    if (req_mode >= 0 && !radio_tx.on) {        /* the frequency waits while transmitting */
        radio.hz = req_hz;
        radio.mode = req_mode;
        tx_guard_set_dial(radio.hz);            /* radio.c set_at */
        tx_guard_cp_put(cp_at && radio.hz == cp_at ? &cp_ch : &(struct tx_guard_cp_ch){ 0 });
        req_mode = -1;
        tunes++;
    }
    if (want >= 0) {
        int cw = 0;

        radio_want_tx = -1;
        want_src = TXG_SRC_AUTO;
        if (want == 0)
            stop_writes++;
        if (id_queued) {                /* cw_key_take(): the text with its own request only */
            if (src == TXG_SRC_SWEEP_ID)
                cw = 1;
            else
                id_queued = 0;
        }
        if (want > 0 && !radio_tx.on) {
            int why = TXG_OK;

            if (src == TXG_SRC_SWEEP_ID && (!cw || (radio.mode != RADIO_CW && radio.mode != RADIO_CWR)))
                why = TXG_LOCKED;
            else if (src == TXG_SRC_SWEEP && radio.mode != RADIO_CW && radio.mode != RADIO_CWR)
                why = TXG_NO_MODE;
            else
                why = tx_guard_may_key(src, radio.hz, radio.mode, 0);
            if (why == TXG_OK) {
                tx_guard_keyed(1);
                radio_tx.on = 1;
                memset(&k, 0, sizeof k);
                k.src = src;
                k.cw = cw;
                k.hz = radio.hz;
                k.ask_ms = (uint32_t)want * 1000u;
                k.drive = table[0];     /* from MIN up, TX_GUARD_SLEW_UP steps a poll */
                keyups++;
                keyups_src[src >= 0 && src < TXG_SRC_N ? src : TXG_SRC_N]++;
                if (cw)
                    cw_keyups++;
                if (tx_guard_freq(radio.hz, radio.mode, 0) != TXG_OK)
                    outside++;
                if (cw)
                    id_sent_hz = (int)radio.hz;
            } else if (cw) {
                id_queued = 0;
            }
            return;
        }
        if (want == 0 && radio_tx.on) {
            off();
            return;
        }
    }
    if (!radio_tx.on)
        return;
    k.ms += 10;
    if (tx_guard_elapse(10) == TXG_TIME_OUT || tx_guard_latched() == TXG_FAULT || !tx_guard_enabled()) {
        off();
        return;
    }
    {
        int swr = bridge ? bridge(k.hz) : 10, g = tx_guard_gamma_of(swr);
        uint8_t target = drive_of();
        int forl;

        k.drive = tx_guard_slew(k.drive, target);
        if (k.drive > max_drive[k.src >= 0 && k.src < TXG_SRC_N ? k.src : TXG_SRC_N])
            max_drive[k.src >= 0 && k.src < TXG_SRC_N ? k.src : TXG_SRC_N] = k.drive;
        /* FORL follows the drive's square (power): full once at the target */
        if (target > table[0]) {
            int x = k.drive - table[0], r = target - table[0];

            forl = forl_full * x * x / (r * r);
        } else {
            forl = forl_full;
        }
        if (forl > TX_GUARD_FORL_MIN && !k.valid_ms)
            k.valid_ms = k.ms;
        radio_tx.now[0] = forl;
        radio_tx.now[1] = g;
        if (tx_guard_swr(nocal ? -1 : g, forl) == TXG_SWR_TRIP) {
            if (k.ms > over5_on_ms)
                over5_on_ms = k.ms;
            if (k.ms - k.valid_ms > over5_late_ms)
                over5_late_ms = k.ms - k.valid_ms;
            off();
            return;
        }
    }
    if (k.cw && k.ms >= 3000) {         /* the ID's text out: the keyer lets go */
        off();
        return;
    }
    if (k.ms >= k.ask_ms)
        off();
}

/* the radio loop: radio_poll() then the sweep, every 10 ms */
static void run(int ms)
{
    for (int t = 0; t < ms; t += 10) {
        radio_poll_10ms();
        sweep_poll();
    }
}

static void run_to_end(void)
{
    for (int t = 0; t < 120000 && sweep_state() != SWEEP_ENDED; t += 10) {
        radio_poll_10ms();
        sweep_poll();
    }
}

#include "../app/sweep_tx.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* ---- fake loads */
static int dummy(uint32_t hz)
{
    (void)hz;
    return 11;                          /* 1.1:1 everywhere */
}

/* a dipole for 20 m resonant at 14.150 MHz: 1.2:1 there, rising 1:1 per
 * 25 kHz each side, over 5:1 past about 95 kHz off */
static int dipole(uint32_t hz)
{
    int32_t off = (int32_t)hz - (int32_t)MHZ(14.150);

    if (off < 0)
        off = -off;
    return 12 + (int)(off / 2500);
}

static int open_line(uint32_t hz)
{
    (void)hz;
    return 990;                         /* nearly total reflection */
}

/* a fresh start: Transmit ON, the sweep unlocked, the radio on 20 m CW,
 * a touch just now */
static void fresh(void)
{
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_set_ptt_lock(0);
    memset(&radio, 0, sizeof radio);
    memset(&radio_tx, 0, sizeof radio_tx);
    radio.rx = 1;
    radio.hz = MHZ(14.150);
    radio.mode = RADIO_USB;
    radio.band = 9;
    radio_want_tx = -1;
    want_src = TXG_SRC_AUTO;
    req_mode = -1;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    dsp_from_sd = 1;
    unlocked = 1;
    armed = gen_busy = 0;
    id_queued = id_sends = id_sent_hz = 0;
    id_text[0] = 0;
    bridge = dummy;
    forl_full = 400;
    nocal = 0;
    rf_power = 100;
    keyups = outside = cw_keyups = tunes = stop_writes = 0;
    memset(keyups_src, 0, sizeof keyups_src);
    memset(max_drive, 0, sizeof max_drive);
    over5_on_ms = over5_late_ms = 0;
    memset(&k, 0, sizeof k);
    state = SWEEP_IDLE;
    ended = SWEEP_END_NONE;
    stop_req = 0;
    n_pts = n_done = 0;
    tx_guard_operator();
}

/* ------------------------------------------------------------ the plan */

static void check_plan(uint32_t dial, uint32_t lo, uint32_t hi)
{
    struct sweep_point p[SWEEP_POINTS_MAX];
    int n = -1;

    CHECK_EQ(sweep_plan(dial, p, &n), TXG_OK);
    CHECK_EQ(n, SWEEP_POINTS);
    CHECK_EQ(p[0].hz, lo + SWEEP_EDGE_HZ);
    CHECK(p[n - 1].hz <= hi - SWEEP_EDGE_HZ);
    CHECK(p[n - 1].hz > hi - SWEEP_EDGE_HZ - 10);
    for (int i = 0; i < n; i++) {
        CHECK(p[i].hz >= lo && p[i].hz <= hi);
        CHECK_EQ(tx_guard_freq(p[i].hz, RADIO_CW, 0), TXG_OK);
        CHECK_EQ(p[i].mark, SWEEP_MARK_NONE);
        if (i)
            CHECK(p[i].hz > p[i - 1].hz);
    }
}

static void plan(void)
{
    struct sweep_point p[SWEEP_POINTS_MAX];
    int n;

    fresh();
    /* the US plan's edges, written out from 97.301 (not the table) */
    check_plan(MHZ(14.150), MHZ(14.0), MHZ(14.35));
    check_plan(MHZ(14.0), MHZ(14.0), MHZ(14.35));       /* the very edges count as in */
    check_plan(MHZ(14.35), MHZ(14.0), MHZ(14.35));
    check_plan(MHZ(7.1), MHZ(7.0), MHZ(7.3));
    check_plan(MHZ(28.5), MHZ(28.0), MHZ(29.7));
    check_plan(MHZ(146.52), MHZ(144.0), MHZ(148.0));
    check_plan(MHZ(10.12), MHZ(10.1), MHZ(10.15));
    /* outside every allocation: nothing to sweep */
    n = 9;
    CHECK_EQ(sweep_plan(MHZ(13.999999), p, &n), TXG_OUT_OF_BAND);
    CHECK_EQ(n, 0);
    CHECK_EQ(sweep_plan(MHZ(14.350001), p, &n), TXG_OUT_OF_BAND);
    CHECK_EQ(sweep_plan(MHZ(5.3515), p, &n), TXG_OUT_OF_BAND);      /* 60 m: refused */
    CHECK_EQ(sweep_plan(MHZ(100.0), p, &n), TXG_OUT_OF_BAND);
    CHECK_EQ(sweep_plan(MHZ(222.0), p, &n), TXG_OUT_OF_BAND);
    CHECK_EQ(sweep_plan(0, p, &n), TXG_OUT_OF_BAND);
    /* Japan's plan: narrower, and only its segments */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 1), 0);
    check_plan(MHZ(7.1), MHZ(7.0), MHZ(7.2));
    CHECK_EQ(sweep_plan(MHZ(7.25), p, &n), TXG_OUT_OF_BAND);
    tx_guard_init();
    /* every other plan by its own table, its bands not being the US ones in
     * number or edges (Canada's 60 m, #299; the UK's and EU's were swept by
     * the US table) */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 1), 0);
    check_plan(MHZ(7.1), MHZ(7.0), MHZ(7.3));
    check_plan(MHZ(14.2), MHZ(14.0), MHZ(14.35));
    check_plan(MHZ(445.0), MHZ(430.0), MHZ(450.0));
    for (uint32_t hz = 5250000; hz <= 5450000; hz += 100)           /* 60 m: an automatic source, locked */
        CHECK(sweep_plan(hz, p, &n) != TXG_OK && n == 0);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_UK, 1), 0);
    check_plan(MHZ(7.1), MHZ(7.0), MHZ(7.2));
    check_plan(MHZ(145.0), MHZ(144.0), MHZ(146.0));
    check_plan(MHZ(435.0), MHZ(432.0), MHZ(440.0));
    CHECK_EQ(tx_guard_set_region(TXG_REGION_EU, 1), 0);
    check_plan(MHZ(1.83), MHZ(1.81), MHZ(1.85));
    check_plan(MHZ(3.6), MHZ(3.5), MHZ(3.8));
    tx_guard_init();
}

/* ------------------------------------------------------------ the summary */

static void pt(struct sweep_point *p, uint32_t hz, int mark, int swr)
{
    p->hz = hz;
    p->mark = (uint8_t)mark;
    p->swr_x10 = (int16_t)swr;
}

static void summary(void)
{
    struct sweep_point p[8];
    struct sweep_summary s;

    /* over 5 at the ends, a dip of 1.2 in the middle, 2:1 from step 2 to 5 */
    pt(&p[0], 100, SWEEP_MARK_OVER5, 0);
    pt(&p[1], 200, SWEEP_MARK_OK, 31);
    pt(&p[2], 300, SWEEP_MARK_OK, 20);
    pt(&p[3], 400, SWEEP_MARK_OK, 12);
    pt(&p[4], 500, SWEEP_MARK_OK, 15);
    pt(&p[5], 600, SWEEP_MARK_OK, 19);
    pt(&p[6], 700, SWEEP_MARK_OK, 26);
    pt(&p[7], 800, SWEEP_MARK_OVER5, 0);
    CHECK_EQ(sweep_summarize(p, 8, &s), 0);
    CHECK_EQ(s.min_i, 3);
    CHECK_EQ(s.min_swr_x10, 12);
    CHECK_EQ(s.min_hz, 400);
    CHECK_EQ(s.bw2_lo, 300);
    CHECK_EQ(s.bw2_hi, 600);
    CHECK_EQ(s.bw2_lo_clip, 0);
    CHECK_EQ(s.bw2_hi_clip, 0);
    CHECK_EQ(s.over5, 2);
    CHECK_EQ(s.low, 0);
    /* a step too weak to read ends the run; the run to an end is clipped */
    pt(&p[2], 300, SWEEP_MARK_LOW, 0);
    pt(&p[6], 700, SWEEP_MARK_OK, 18);
    pt(&p[7], 800, SWEEP_MARK_OK, 17);
    CHECK_EQ(sweep_summarize(p, 8, &s), 0);
    CHECK_EQ(s.bw2_lo, 400);
    CHECK_EQ(s.bw2_hi, 800);
    CHECK_EQ(s.bw2_lo_clip, 0);
    CHECK_EQ(s.bw2_hi_clip, 1);
    CHECK_EQ(s.over5, 1);
    CHECK_EQ(s.low, 1);
    /* the lowest over 2:1: no bandwidth */
    for (int i = 0; i < 8; i++)
        pt(&p[i], 100u * (unsigned)(i + 1), SWEEP_MARK_OK, 25 + i);
    CHECK_EQ(sweep_summarize(p, 8, &s), 0);
    CHECK_EQ(s.min_i, 0);
    CHECK_EQ(s.bw2_lo, 0);
    CHECK_EQ(s.bw2_hi, 0);
    /* nothing steady: no summary */
    for (int i = 0; i < 8; i++)
        pt(&p[i], 100u * (unsigned)(i + 1), i & 1 ? SWEEP_MARK_OVER5 : SWEEP_MARK_UNSTEADY, 0);
    CHECK_EQ(sweep_summarize(p, 8, &s), -1);
    CHECK_EQ(s.min_i, -1);
    CHECK_EQ(s.over5, 4);
    CHECK_EQ(s.low, 4);
}

/* ------------------------------------------------------------ starting */

static void refusals(void)
{
    CHECK(SWEEP_REFUSED_MS >= 700);     /* over the longest key-up, retuned for SPLIT or dTX: about 580 ms */
    CHECK_EQ(SWEEP_REFUSED_MS, GEN_TX_REFUSED_MS);
    /* Transmit OFF first, whatever else is wrong */
    fresh();
    tx_guard_set_enabled(0);
    unlocked = 0;
    radio.hz = MHZ(100.0);
    CHECK_EQ(sweep_start(""), TXG_TX_OFF);
    /* locked (the bench switch), before the touch and the call */
    fresh();
    unlocked = 0;
    CHECK_EQ(sweep_start("N0CALL"), TXG_LOCKED);
    /* no touch on the panel just now */
    fresh();
    tx_guard_clock(GEN_TX_PRESS_MS + 10);
    CHECK_EQ(sweep_start("N0CALL"), TXG_NO_OPERATOR);
    tx_guard_operator();
    /* no callsign: no sweep (the ID needs it) */
    CHECK_EQ(sweep_start(""), SWEEP_NO_CALL);
    CHECK_EQ(sweep_start(0), SWEEP_NO_CALL);
    CHECK_EQ(sweep_start("NOCALL"), SWEEP_NO_CALL);     /* no digit: not a call */
    CHECK_EQ(armed, 0);                 /* disarmed again */
    /* outside the amateur bands */
    radio.hz = MHZ(13.9);
    CHECK_EQ(sweep_start("N0CALL"), TXG_OUT_OF_BAND);
    radio.hz = MHZ(5.3515);
    CHECK_EQ(sweep_start("N0CALL"), TXG_OUT_OF_BAND);
    CHECK_EQ(armed, 0);
    /* the radio not ready, or busy */
    radio.hz = MHZ(14.15);
    radio.rx = 0;
    CHECK_EQ(sweep_start("N0CALL"), TXG_LOCKED);
    radio.rx = 1;
    dsp_from_sd = 0;
    CHECK_EQ(sweep_start("N0CALL"), TXG_LOCKED);
    dsp_from_sd = 1;
    radio_tx.on = 1;
    CHECK_EQ(sweep_start("N0CALL"), TXG_LOCKED);
    radio_tx.on = 0;
    gen_busy = 1;
    CHECK_EQ(sweep_start("N0CALL"), TXG_LOCKED);
    gen_busy = 0;
    /* none of these asked for anything */
    run(1000);
    CHECK_EQ(keyups, 0);
    CHECK_EQ(tunes, 0);
    CHECK_EQ(sweep_state(), SWEEP_IDLE);
    /* asked: once only */
    CHECK_EQ(sweep_start("n0call"), TXG_OK);
    CHECK_EQ(sweep_state(), SWEEP_STARTING);
    CHECK_EQ(sweep_start("N0CALL"), TXG_LOCKED);
    CHECK_STR(call, "N0CALL");
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_DONE);
}

/* ------------------------------------------------------------ whole sweeps */

static void dummy_load(void)
{
    struct sweep_summary s;

    fresh();
    radio.mode = RADIO_USB;
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_DONE);
    CHECK_EQ(sweep_count(), SWEEP_POINTS);
    CHECK_EQ(sweep_done(), SWEEP_POINTS);
    for (int i = 0; i < SWEEP_POINTS; i++) {
        CHECK_EQ(sweep_point(i)->mark, SWEEP_MARK_OK);
        CHECK_EQ(sweep_point(i)->swr_x10, 11);
    }
    CHECK(sweep_point(SWEEP_POINTS) == 0);
    /* a key-up a step, then the ID; never outside the band */
    CHECK_EQ(keyups_src[TXG_SRC_SWEEP], SWEEP_POINTS);
    CHECK_EQ(keyups_src[TXG_SRC_SWEEP_ID], 1);
    CHECK_EQ(keyups, SWEEP_POINTS + 1);
    CHECK_EQ(outside, 0);
    /* the CW ID: the callsign, once, at the end, on the step with the
     * lowest SWR (all the same here: the first) */
    CHECK_EQ(id_sends, 1);
    CHECK_EQ(cw_keyups, 1);
    CHECK_STR(id_text, "N0CALL");
    CHECK_EQ((uint32_t)id_sent_hz, sweep_point(0)->hz);
    /* at the sweep's power: the 5 % point (not RF POWER's 100 %, not Max
     * TX Power's 1 %), for the steps and for the ID */
    CHECK_EQ(tx_guard_sweep_ceiling(), 5);
    CHECK_EQ(max_drive[TXG_SRC_SWEEP], tx_guard_drive_of(table, 5));
    CHECK_EQ(max_drive[TXG_SRC_SWEEP_ID], tx_guard_drive_of(table, 5));
    /* the radio as it was (at radio.c's next poll), the sweep closed in
     * tx_guard, disarmed */
    run(20);
    CHECK_EQ(radio.hz, MHZ(14.150));
    CHECK_EQ(radio.mode, RADIO_USB);
    CHECK(!tx_guard_sweep_open());
    CHECK_EQ(armed, 0);
    CHECK(!radio_tx.on);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(sweep_summarize(pts, n_pts, &s), 0);
    CHECK_EQ(s.min_swr_x10, 11);
    CHECK_EQ(s.bw2_lo_clip, 1);
    CHECK_EQ(s.bw2_hi_clip, 1);
    CHECK_EQ(s.over5, 0);
    /* a step's key-down: the shortest that gives a steady reading (none
     * ran to its most), inside tx_guard's 1 s */
    CHECK(tx_guard_sweep_air_ms() < (uint32_t)SWEEP_POINTS * SWEEP_STEP_MAX_MS);
    CHECK(SWEEP_STEP_MAX_MS < tx_guard_rules[TXG_SRC_SWEEP].key_s * 1000);
}

static void antenna(void)
{
    struct sweep_summary s;
    int over = 0;

    fresh();
    bridge = dipole;
    CHECK_EQ(sweep_start("K1ABC"), TXG_OK);
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_DONE);
    CHECK_EQ(sweep_done(), SWEEP_POINTS);
    for (int i = 0; i < SWEEP_POINTS; i++) {
        const struct sweep_point *p = sweep_point(i);
        int want = dipole(p->hz);

        if (want > SWEEP_SWR_TRIP10 + 1) {     /* over 5:1: marked, no reading */
            CHECK_EQ(p->mark, SWEEP_MARK_OVER5);
            CHECK_EQ(p->swr_x10, 0);
        } else if (want < SWEEP_SWR_TRIP10) {
            CHECK_EQ(p->mark, SWEEP_MARK_OK);
            CHECK(p->swr_x10 >= want - 1 && p->swr_x10 <= want + 1);
        }
        if (p->mark == SWEEP_MARK_OVER5)
            over++;
    }
    CHECK(over >= 10);                  /* both ends of 20 m are far off */
    /* every step keyed, those over 5:1 too; the sweep went on after each */
    CHECK_EQ(keyups_src[TXG_SRC_SWEEP], SWEEP_POINTS);
    /* unkeyed at once: tx_guard's trip, its two passes from the first
     * reading over the floor (the ramp's start, under SWEEP_SETTLE_MS) */
    CHECK(over5_on_ms > 0 && over5_on_ms < SWEEP_STEP_MAX_MS);
    CHECK(over5_late_ms <= 10 * (TX_GUARD_TRIP_PASSES - 1));
    /* the sweep's trips are not left latched */
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK_EQ(id_sends, 1);
    CHECK_STR(id_text, "K1ABC");
    CHECK_EQ(sweep_summarize(pts, n_pts, &s), 0);
    CHECK_EQ((uint32_t)id_sent_hz, s.min_hz);  /* where the antenna takes it best */
    CHECK(s.min_hz >= MHZ(14.14) && s.min_hz <= MHZ(14.16));
    CHECK(s.min_swr_x10 <= 13);
    CHECK(s.bw2_lo > MHZ(14.10) && s.bw2_lo < s.min_hz);
    CHECK(s.bw2_hi > s.min_hz && s.bw2_hi < MHZ(14.20));
    CHECK_EQ(s.over5, over);
    CHECK(!s.bw2_lo_clip && !s.bw2_hi_clip);

    /* an open line: every step over 5:1, the sweep still to its end; no
     * ID tried (it would only trip), and no trip left latched */
    fresh();
    bridge = open_line;
    CHECK_EQ(sweep_start("K1ABC"), TXG_OK);
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_NO_ID);
    for (int i = 0; i < SWEEP_POINTS; i++)
        CHECK_EQ(sweep_point(i)->mark, SWEEP_MARK_OVER5);
    CHECK_EQ(keyups_src[TXG_SRC_SWEEP], SWEEP_POINTS);
    CHECK_EQ(id_sends, 0);
    CHECK_EQ(sweep_summarize(pts, n_pts, &s), -1);
    CHECK_EQ(s.over5, SWEEP_POINTS);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK(!tx_guard_sweep_open());

    /* the ID itself over 5:1 (the antenna changed since its step): cut
     * at once by the trip, the sweep says so, its trip not left latched */
    fresh();
    bridge = dipole;
    CHECK_EQ(sweep_start("K1ABC"), TXG_OK);
    for (int t = 0; t < 120000 && sweep_state() != SWEEP_ID; t += 10) {
        radio_poll_10ms();
        sweep_poll();
    }
    CHECK_EQ(sweep_state(), SWEEP_ID);
    bridge = open_line;
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_ID);
    CHECK_EQ(cw_keyups, 1);
    CHECK_EQ(tx_guard_latched(), TXG_OK);
    CHECK(!tx_guard_sweep_open());
}

/* ------------------------------------------------------------ the 5 % ceiling */

static void power_isolated(void)
{
    static const int others[] = {
        TXG_SRC_MIC, TXG_SRC_BT, TXG_SRC_ASKED, TXG_SRC_AUTO, TXG_SRC_FT8, TXG_SRC_WSPR, TXG_SRC_BEACON,
        TXG_SRC_DIGI, TXG_SRC_BBS, TXG_SRC_CW, TXG_SRC_WEB, TXG_SRC_RTTY, TXG_SRC_PSK, TXG_SRC_HELL, TXG_SRC_JT9,
    };
    uint8_t one = tx_guard_drive_of(table, 1);

    fresh();
    CHECK_EQ(tx_guard_ceiling(), 100);  /* the default (Bruce, 2026-12-24) */
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(tx_guard_ceiling(), 1);
    /* a sweep open in tx_guard: every other source keyed meanwhile is
     * still held to the operator's Max TX Power (1 %) */
    CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
    for (unsigned i = 0; i < sizeof others / sizeof others[0]; i++) {
        int s = others[i];
        uint32_t hz = s == TXG_SRC_CW ? MHZ(14.03) : MHZ(146.52);
        int mode = s == TXG_SRC_CW ? RADIO_CW : RADIO_FM;

        tx_guard_operator();
        tx_guard_clock(1000000);
        tx_guard_operator();
        CHECK_EQ(tx_guard_may_key(s, hz, mode, 0), TXG_OK);
        tx_guard_keyed(1);
        CHECK(!tx_guard_sweep_keyed());
        CHECK_EQ(drive_of(), one);
        CHECK_EQ(tx_guard_sweep_drive(table), table[0]);    /* asked anyway: MIN */
        CHECK_EQ(tx_guard_drive_target(table, 100, -1), one);
        CHECK_EQ(tx_guard_drive_target(table, 100, 0xFF), one);     /* by hand too */
        tx_guard_keyed(0);
    }
    /* the sweep's own: 5 % */
    tx_guard_operator();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK(tx_guard_sweep_keyed());
    CHECK_EQ(drive_of(), tx_guard_drive_of(table, 5));
    /* RF POWER turned down does not matter; folded back (SWR): MIN */
    rf_power = 0;
    CHECK_EQ(drive_of(), tx_guard_drive_of(table, 5));
    for (int i = 0; i < TX_GUARD_FOLD_PASSES; i++)
        tx_guard_swr(tx_guard_gamma_of(40), 400);
    CHECK_EQ(drive_of(), table[0]);
    tx_guard_keyed(0);
    /* the sweep closed: its sources refused, nothing gets 5 % */
    tx_guard_sweep_end();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP_ID, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);
    tx_guard_keyed(1);                  /* keyed anyhow (the last grant was the sweep's) */
    CHECK(!tx_guard_sweep_keyed());
    CHECK_EQ(tx_guard_sweep_drive(table), table[0]);
    tx_guard_keyed(0);
    /* Max TX Power raised by the operator does not raise the sweep, and
     * the sweep never raises anything: each its own */
    CHECK_EQ(tx_guard_set_max_power(100), 0);
    CHECK_EQ(tx_guard_sweep_ceiling(), 5);
    CHECK_EQ(tx_guard_ceiling(), TX_GUARD_POWER_MAX_PCT);
    CHECK(tx_guard_sweep_ceiling() <= TX_GUARD_POWER_MAX_PCT);
    CHECK(TX_GUARD_SWEEP_MAX_PCT == 5);
}

/* ------------------------------------------------------------ stops */

/* run until the sweep is keyed on step @i */
static void run_to_step(int i)
{
    for (int t = 0; t < 60000; t += 10) {
        radio_poll_10ms();
        sweep_poll();
        if (radio_tx.on && k.src == TXG_SRC_SWEEP && w.i == i)
            return;
    }
}

/* after a stop: nothing more keyed, the radio back, the sweep closed */
static void after_stop(int end, int keyups_then)
{
    run_to_end();
    CHECK_EQ(sweep_end(), end);
    CHECK_EQ(sweep_state(), SWEEP_ENDED);
    CHECK(!radio_tx.on);
    run(5000);
    CHECK_EQ(keyups, keyups_then);
    CHECK(!tx_guard_sweep_open());
    CHECK_EQ(armed, 0);
    CHECK_EQ(radio.hz, MHZ(14.150));
    CHECK_EQ(id_sends, 0);              /* no ID after a stop: nothing more on the air */
}

static void stops(void)
{
    int n;

    /* STOP while a step is keyed: off at the next poll */
    fresh();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_step(5);
    CHECK(radio_tx.on);
    n = keyups;
    sweep_stop();
    run(20);                            /* the sweep's poll lets go, radio.c's takes it */
    CHECK(!radio_tx.on);
    after_stop(SWEEP_END_STOPPED, n);
    CHECK_EQ(sweep_done(), 5);
    CHECK_EQ(sweep_point(5)->mark, SWEEP_MARK_NONE);

    /* the page closing (swr_ui_closed: sweep_stop) between steps */
    fresh();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_step(3);
    run(400);
    n = keyups;
    sweep_stop();
    after_stop(SWEEP_END_STOPPED, n);

    /* stopped before the radio loop took it */
    fresh();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    sweep_stop();
    run(100);
    CHECK_EQ(sweep_end(), SWEEP_END_STOPPED);
    CHECK_EQ(keyups, 0);
    CHECK_EQ(tunes, 0);
    CHECK(!tx_guard_sweep_open());

    /* Transmit OFF while keyed */
    fresh();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_step(2);
    n = keyups;
    tx_guard_set_enabled(0);
    run(20);
    CHECK(!radio_tx.on);
    after_stop(SWEEP_END_TX_OFF, n);

    /* locked from the console (gen_tx lock: disarmed) */
    fresh();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_step(2);
    n = keyups;
    unlocked = 0;
    armed = 0;
    run(20);
    CHECK(!radio_tx.on);
    after_stop(SWEEP_END_LOCKED, n);

    /* a refusal: the region hold set meanwhile, the next step refused */
    fresh();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_step(2);
    n = keyups;
    tx_guard_hold(TXG_HOLD_WAIT);
    after_stop(SWEEP_END_REFUSED, n);
    CHECK_EQ(sweep_guard_why(), TXG_LOCKED);    /* tx_guard's note says the hold */

    /* a step outside: the plan changed under it (Japan's narrower 40 m),
     * refused before it is asked */
    fresh();
    radio.hz = MHZ(7.15);
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_step(1);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 1), 0);
    n = keyups;
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_REFUSED);
    CHECK_EQ(sweep_guard_why(), TXG_OUT_OF_BAND);
    CHECK_EQ(outside, 0);               /* every step keyed inside Japan's 40 m */
    CHECK(keyups > n);
    CHECK(!tx_guard_sweep_open());

    /* the watchdog: no heartbeat while keyed, forced off, latched */
    fresh();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_step(4);
    n = keyups;
    for (int i = 0; i < 2 * TX_GUARD_WATCH_TICKS && !tx_guard_watch(); i++)
        ;
    CHECK_EQ(tx_guard_latched(), TXG_FAULT);
    run(20);
    CHECK(!radio_tx.on);
    after_stop(SWEEP_END_FAULT, n);
    CHECK_EQ(tx_guard_latched(), TXG_FAULT);    /* still latched: the sweep clears nothing but its own SWR trips */

    /* another transmission between steps */
    fresh();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_step(1);
    run(200);
    gen_busy = 1;
    n = keyups;
    after_stop(SWEEP_END_BUSY, n);
    gen_busy = 0;

    /* no SWR calibration on the band: one step, then stopped */
    fresh();
    nocal = 1;
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_NO_CAL);
    CHECK_EQ(keyups, 1);

    /* too little power to read: SWEEP_LOW_RUN steps, then stopped */
    fresh();
    forl_full = TX_GUARD_FORL_MIN;
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_LOW);
    CHECK_EQ(keyups, SWEEP_LOW_RUN);
    for (int i = 0; i < SWEEP_LOW_RUN; i++)
        CHECK_EQ(sweep_point(i)->mark, SWEEP_MARK_LOW);
    CHECK(over5_on_ms == 0);
}

/* ------------------------------------------------------------ tx_guard's limits */

static void limits(void)
{
    uint32_t t;

    /* the rest between sweeps, from the last one's end */
    fresh();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_DONE);
    tx_guard_operator();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run(20);
    CHECK_EQ(sweep_end(), SWEEP_END_REFUSED);
    CHECK_EQ(sweep_guard_why(), TXG_TOO_SOON);
    CHECK_EQ(armed, 0);
    tx_guard_clock(tx_guard_rules[TXG_SRC_SWEEP].gap_s * 1000u);
    tx_guard_operator();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run_to_end();
    CHECK_EQ(sweep_end(), SWEEP_END_DONE);
    /* sweeps an hour */
    fresh();
    for (int i = 0; i < tx_guard_rules[TXG_SRC_SWEEP].per_hour; i++) {
        tx_guard_operator();
        CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
        run_to_end();
        CHECK_EQ(sweep_end(), SWEEP_END_DONE);
        tx_guard_clock(tx_guard_rules[TXG_SRC_SWEEP].gap_s * 1000u);
    }
    tx_guard_operator();
    CHECK_EQ(sweep_start("N0CALL"), TXG_OK);
    run(20);
    CHECK_EQ(sweep_end(), SWEEP_END_REFUSED);
    CHECK_EQ(sweep_guard_why(), TXG_BUDGET);
    /* a step's key-down: 1 s at most (tx_guard), whatever was asked */
    fresh();
    CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    for (t = 0; t < 5000 && tx_guard_elapse(10) == TXG_OK; t += 10)
        ;
    CHECK_EQ(t + 10, tx_guard_rules[TXG_SRC_SWEEP].key_s * 1000u);
    tx_guard_keyed(0);
    tx_guard_sweep_end();
    /* the sweep's time on the air: once used, its steps refused */
    fresh();
    CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
    for (t = 0; t < TX_GUARD_SWEEP_AIR_MS; t += 500) {
        CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_OK);
        tx_guard_keyed(1);
        for (int j = 0; j < 50; j++)
            tx_guard_elapse(10);
        tx_guard_keyed(0);
    }
    CHECK_EQ(tx_guard_sweep_air_ms(), TX_GUARD_SWEEP_AIR_MS);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP, MHZ(14.15), RADIO_CW, 0), TXG_BUDGET);
    /* the ID still once (it must go out), then no more */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP_ID, MHZ(14.15), RADIO_CW, 0), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP_ID, MHZ(14.15), RADIO_CW, 0), TXG_LOCKED);
    tx_guard_sweep_end();
}

/* a code plug channel's frequency inside the band, the radio still on it
 * when the sweep is there (its settings not put back): that step is never
 * keyed, whatever the channel says, the rest of the sweep is, and the ID
 * goes out elsewhere */
static void test_code_plug(void)
{
    struct sweep_point p[SWEEP_POINTS_MAX];
    int n;

    for (int k = 0; k < 2; k++) {       /* receive only; its shift another way than a sweep keys */
        int skipped = 0;

        fresh();
        bridge = dummy;
        CHECK_EQ(sweep_plan(radio.hz, p, &n), TXG_OK);
        cp_at = p[3 + k].hz;
        cp_ch = (struct tx_guard_cp_ch){ .hz = cp_at, .tx_hz = cp_at + 10000, .mode = RADIO_CW, .rx_only = !k };
        CHECK_EQ(sweep_start("Q1TEST"), TXG_OK);
        run_to_end();
        cp_at = 0;
        CHECK_EQ(sweep_end(), SWEEP_END_DONE);
        CHECK_EQ(sweep_done(), n);
        for (int i = 0; i < n; i++)
            if (sweep_point(i)->mark == SWEEP_MARK_NONE)
                skipped++;
            else
                CHECK_EQ(sweep_point(i)->mark, SWEEP_MARK_OK);
        CHECK_EQ(sweep_point(3 + k)->mark, SWEEP_MARK_NONE);
        CHECK_EQ(skipped, 1);
        CHECK_EQ(keyups_src[TXG_SRC_SWEEP], n - 1);
        CHECK_EQ(cw_keyups, 1);
    }
    /* started on a channel: back on it by cp_tune.c, not as a plain frequency */
    fresh();
    bridge = dummy;
    {
        uint32_t was = radio.hz;
        int mode = radio.mode;

        from_ch = 7;
        homes = 0;
        CHECK_EQ(sweep_start("Q1TEST"), TXG_OK);
        run_to_end();
        CHECK_EQ(sweep_end(), SWEEP_END_DONE);
        CHECK_EQ(homes, 1);
        CHECK_EQ(home_hz, was);
        CHECK_EQ(home_mode, mode);
        CHECK(req_hz != was);
        from_ch = 0;
    }
    /* a channel being set: nothing keyed, no ID */
    fresh();
    tx_guard_cp_pick();
    CHECK_EQ(sweep_start("Q1TEST"), TXG_OK);
    run_to_end();
    CHECK_EQ(keyups, 0);
    CHECK_EQ(sweep_end(), SWEEP_END_NO_ID);
    tx_guard_cp_drop();
}

int main(void)
{
    plan();
    summary();
    refusals();
    dummy_load();
    antenna();
    power_isolated();
    stops();
    limits();
    test_code_plug();
    return check_done("test_sweep_tx");
}
