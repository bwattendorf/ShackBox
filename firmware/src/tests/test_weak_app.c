/* JT9.BIN's work (apps/weak/weak_run.c) on the receive audio the app
 * gets (apps/rxkit/rx_feed.c: 16 kHz into the ring, 12 kHz out through the
 * library's converter), with shackbox-modes' own receivers (its PC build),
 * the slots cut by a UTC clock running with the audio as the app's task
 * runs it (weak_run_step every 50 ms):
 *
 *   JT9: "CQ K1ABC FN20" from 1 s into a minute, 1500 Hz;
 *   with WEAK_OWN_CODES=1 only (test_weak_own; off by default: they are
 *   ShackBox's own codes, which decode no real on-air signal):
 *   MSK144: a 1.4 s ping of "CQ K1ABC FN42" 3 s into a 15 s slot;
 *   FST4W: K1ABC FN42 37 dBm from 1 s into an even minute, 1500 Hz.
 *
 * With the default flags the app offers JT9 alone: no MSK144 or FST4W in
 * its mode list, and setting either is refused.
 *
 * Each decoded once, in the slot it was sent in, at its time and
 * frequency; the slot the app started in the middle of is not decoded;
 * no UTC, no slots; JT9 refused while another receiver holds the shared
 * work area. The library's encoders make the test's audio only: the app's
 * transmit is tests/test_jt9_tx.c's. Here tx_guard.c (linked) never sees a
 * request, a key-up or a refusal. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gps.h"
#include "host.h"
#include "rx_clock.h"
#include "rx_feed.h"
#include "timeset.h"
#include "tx_guard.h"
#include "weak_run.h"

#ifndef WEAK_TEST_NAME
#define WEAK_TEST_NAME "test_weak_app"
#endif

#ifndef WEAK_NO_LIB
#include "shackbox_fst4w.h"
#include "shackbox_jt9.h"
#include "shackbox_msk144.h"
#include "shackbox_rxmode.h"

#define FS 16000
#define T0 1797999960u                  /* a Unix time on an even minute (x 120) */

static uint64_t rng = 11;
static double gauss(void)
{
    double a, b;

    rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
    a = ((double)(rng >> 11) + 0.5) / (double)(1ull << 53);
    rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
    b = ((double)(rng >> 11) + 0.5) / (double)(1ull << 53);
    return sqrt(-2.0 * log(a)) * cos(2.0 * M_PI * b);
}

static float band[130 * FS];            /* a slot's audio at 16 kHz, before the noise */

/* @n samples from @at of the band (zeros past it), noise @sigma, through
 * the app's path at UTC T0 + @at's time; decodes counted */
static int run(uint64_t start_ms, int from, int n, double sigma)
{
    int decoded = 0;

    for (int i = 0; i < n; i += 800) {
        for (int j = i; j < i + 800; j++) {
            double v = (from + j >= 0 && from + j < (int)(sizeof band / sizeof band[0]) ? band[from + j] : 0.0) +
                       sigma * gauss();

            rx_feed_sample((int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v));
        }
        decoded += weak_run_step(start_ms + (uint64_t)(i + 800) * 1000u / FS, rx_feed_written());
    }
    return decoded;
}

static int no_requests(void)
{
    int why, n = 0;

    for (int s = 0; s < TXG_SRC_N; s++)
        n += (int)tx_guard_refusals(s, &why);
    return n == 0 && tx_guard_keyed_src() == -1;
}

/* 12 kHz samples @x into the band from @at s, by linear steps to 16 kHz */
static void put12(const int16_t *x, int n, double at)
{
    int o = (int)(at * FS);

    for (int k = 0; o + k < (int)(sizeof band / sizeof band[0]); k++) {
        double p = k * 12000.0 / FS;
        int i = (int)p;

        if (i + 1 >= n)
            break;
        band[o + k] += (float)(x[i] + (p - i) * (x[i + 1] - x[i]));
    }
}

static struct weak_line l[8];

#if WEAK_OWN_CODES
static void msk144(void)
{
    static int16_t ping[40000];
    int n, got;

    memset(band, 0, sizeof band);
    n = sbx_msk144_tx("CQ K1ABC FN42", 20, 8000, ping, (int)(sizeof ping / sizeof ping[0]));
    CHECK(n > 0);
    put12(ping, n, 15.0 + 3.0);         /* 3 s into the second slot */
    CHECK_EQ(weak_run_set_mode(WEAK_MSK144), 0);
    weak_run_clear();
    /* the app started 6 s into a slot: that one not decoded, the next is */
    got = run((uint64_t)T0 * 1000u + 6000u, 6 * FS, 9 * FS + 15 * FS + FS / 2, 300.0);
    n = weak_run_lines(l, 8);
    printf(WEAK_TEST_NAME ": MSK144 %d slot(s) decoded, %d message(s)%s%s\n", got, n, n ? ": " : "", n ? l[0].text : "");
    CHECK_EQ(got, 1);
    CHECK_EQ(n, 1);
    if (n >= 1) {
        CHECK_STR(l[0].text, "CQ K1ABC FN42");
        CHECK_EQ(l[0].mode, WEAK_MSK144);
        CHECK_EQ(l[0].slot_utc, T0 + 15u);
        CHECK(l[0].dt_ds >= 28 && l[0].dt_ds <= 32);    /* 3 s into the slot */
        CHECK(l[0].freq_dhz >= 14900 && l[0].freq_dhz <= 15100);
        CHECK(l[0].frames >= 1);
    }
}

#endif

static void jt9(void)
{
    static int16_t b48[3 * 960];
    int k = 0, n, got, lo = 0, hi = 0;
    double acc = 0;

    memset(band, 0, sizeof band);
    CHECK_EQ(sbx_jt9_audio_start("CQ K1ABC FN20", 48000, 15000, 3000), 0);
    while ((n = sbx_jt9_audio_next(b48, (int)(sizeof b48 / sizeof b48[0]))) > 0)
        for (int i = 0; i < n; i++) {   /* 48 kHz to 16: three averaged */
            acc += b48[i];
            if (++k % 3 == 0) {
                int at = FS + k / 3 - 1;

                if (at < (int)(sizeof band / sizeof band[0]))
                    band[at] = (float)(acc / 3.0);
                acc = 0;
            }
        }
    CHECK_EQ(weak_run_set_mode(WEAK_JT9), 0);
    CHECK_EQ(sbx_rxmode_owner(), SBX_RXMODE_JT9);
    weak_run_clear();
    /* from 0.5 s before the minute to its second 54: decoded by then, so
       that an answer can go in the next minute; its end brings no more */
    got = run((uint64_t)T0 * 1000u - 500u, -FS / 2, 54 * FS + FS / 2, 300.0);
    CHECK_EQ(got, 1);
    CHECK_EQ(weak_run_lines(l, 8), 1);
    got += run((uint64_t)T0 * 1000u + 54000u, 54 * FS, 7 * FS, 300.0);
    CHECK_EQ(sbx_jt9_range(&lo, &hi), 0);
    n = weak_run_lines(l, 8);
    printf(WEAK_TEST_NAME ": JT9 %d slot(s) decoded, %d message(s)%s%s; range %d..%d Hz\n", got, n, n ? ": " : "",
           n ? l[0].text : "", lo, hi);
    CHECK_EQ(got, 1);
    CHECK_EQ(n, 1);
    CHECK(lo <= 1000 && hi >= 1600);
    if (n >= 1) {
        CHECK_STR(l[0].text, "CQ K1ABC FN20");
        CHECK_EQ(l[0].mode, WEAK_JT9);
        CHECK_EQ(l[0].slot_utc, T0);
        CHECK(l[0].dt_ds >= -2 && l[0].dt_ds <= 2);
        CHECK(l[0].freq_dhz >= 14950 && l[0].freq_dhz <= 15050);
    }
}

#if WEAK_OWN_CODES
static void fst4w(void)
{
    uint8_t tones[SBX_FST4W_SYMBOLS];
    double ph = 0, sym_s = 8192.0 / 12000.0;    /* 0.6827 s, 1.4648 Hz apart */
    int n, got;

    memset(band, 0, sizeof band);
    CHECK_EQ(sbx_fst4w_tones("K1ABC", "FN42", 37, tones), 0);
    for (int i = 0; i < (int)(SBX_FST4W_SYMBOLS * sym_s * FS); i++) {
        int s = (int)(i / (sym_s * FS));

        ph += 2 * M_PI * (1500.0 + tones[s < SBX_FST4W_SYMBOLS ? s : SBX_FST4W_SYMBOLS - 1] / sym_s) / FS;
        band[FS + i] = (float)(2000.0 * sin(ph));
    }
    CHECK_EQ(weak_run_set_mode(WEAK_FST4W), 0);
    CHECK_EQ(sbx_rxmode_owner(), SBX_RXMODE_NONE);  /* JT9's area let go */
    weak_run_clear();
    got = run((uint64_t)T0 * 1000u - 500u, -FS / 2, 121 * FS, 300.0);
    n = weak_run_lines(l, 8);
    printf(WEAK_TEST_NAME ": FST4W %d slot(s) decoded, %d message(s)%s%s\n", got, n, n ? ": " : "", n ? l[0].text : "");
    CHECK_EQ(got, 1);
    CHECK_EQ(n, 1);
    if (n >= 1) {
        CHECK_STR(l[0].text, "K1ABC FN42 37");
        CHECK_EQ(l[0].mode, WEAK_FST4W);
        CHECK_EQ(l[0].slot_utc, T0);
        CHECK(l[0].dt_ds >= -3 && l[0].dt_ds <= 3);
        CHECK(l[0].freq_dhz >= 14950 && l[0].freq_dhz <= 15050);
    }
}

#endif

/* noise alone in a JT9 minute: nothing */
static void noise_alone(void)
{
    memset(band, 0, sizeof band);
    CHECK_EQ(weak_run_set_mode(WEAK_JT9), 0);
    weak_run_clear();
    CHECK_EQ(run((uint64_t)T0 * 1000u - 500u, 0, 61 * FS, 500.0), 1);
    CHECK_EQ(weak_run_lines(l, 8), 0);
}

static void no_clock_no_slots(void)
{
    struct weak_status s;

    CHECK_EQ(weak_run_set_mode(WEAK_JT9), 0);
    for (int i = 0; i < 20 * FS; i += 800) {
        for (int j = 0; j < 800; j++)
            rx_feed_sample(0);
        CHECK_EQ(weak_run_step(0, rx_feed_written()), 0);
    }
    weak_run_status(&s);
    CHECK_EQ(s.in_slot, 0);
    CHECK_EQ(rx_feed_read_at(), rx_feed_written());     /* the audio dropped, not kept */
}

static void jt9_area_held(void)
{
    struct weak_status s;

    weak_run_stop();                    /* JT9's area let go */
    CHECK_EQ(sbx_rxmode_owner(), SBX_RXMODE_NONE);
    CHECK_EQ(sbx_rxmode_claim(SBX_RXMODE_FT8), 0);
    CHECK_EQ(weak_run_set_mode(WEAK_JT9), -1);
    weak_run_status(&s);
    CHECK_EQ(s.busy, -1);
    CHECK_EQ(sbx_rxmode_release(SBX_RXMODE_FT8), 0);
    CHECK_EQ(weak_run_set_mode(WEAK_JT9), 0);
    weak_run_stop();
    CHECK_EQ(sbx_rxmode_owner(), SBX_RXMODE_NONE);
}

static void slots(void)
{
    uint32_t into;

    CHECK_EQ(weak_run_slot_of(WEAK_MSK144, (uint64_t)(T0 + 37) * 1000u + 250u, &into), T0 + 30u);
    CHECK_EQ(into, 7250u);
    CHECK_EQ(weak_run_slot_of(WEAK_JT9, (uint64_t)(T0 + 61) * 1000u, &into), T0 + 60u);
    CHECK_EQ(weak_run_slot_of(WEAK_FST4W, (uint64_t)(T0 + 179) * 1000u, &into), T0 + 120u);   /* even minutes */
    CHECK_EQ(into, 59000u);
    CHECK_STR(weak_run_name(WEAK_FST4W), "FST4W");
    CHECK_EQ(weak_run_set_mode(WEAK_MODES), -1);
    CHECK_EQ(weak_run_set_mode(-1), -1);
}

/* the modes offered (the MODE key's list, from JT9 round to JT9): JT9
 * alone with the default flags; with WEAK_OWN_CODES=1 MSK144 and FST4W too */
static void modes_offered(void)
{
    struct weak_status s;
    int m = WEAK_JT9, n = 0, saw[WEAK_MODES] = { 0 };

    weak_run_status(&s);
    CHECK_EQ(s.mode, WEAK_JT9);         /* the mode at the start */
    do {
        if (m >= 0 && m < WEAK_MODES)
            saw[m]++;
        m = weak_run_next_mode(m);
    } while (m != WEAK_JT9 && ++n < 10);
    CHECK_EQ(saw[WEAK_JT9], 1);
#if WEAK_OWN_CODES
    CHECK_EQ(n, 2);
    CHECK_EQ(saw[WEAK_MSK144], 1);
    CHECK_EQ(saw[WEAK_FST4W], 1);
#else
    CHECK_EQ(n, 0);                     /* JT9 is the whole list */
    CHECK_EQ(saw[WEAK_MSK144], 0);
    CHECK_EQ(saw[WEAK_FST4W], 0);
    CHECK_EQ(weak_run_set_mode(WEAK_MSK144), -1);   /* refused, not just unlisted */
    CHECK_EQ(weak_run_set_mode(WEAK_FST4W), -1);
    weak_run_status(&s);
    CHECK_EQ(s.mode, WEAK_JT9);
#endif
}
#endif

/* the app's clock (apps/rxkit/rx_clock.c): ShackBox's whole seconds from
 * the hand-over, then the GPS's RMC to the ms, held when the GPS loses it */
struct gps_state gps;

/* the PC's time while the GPS has none (rtos/ontime.h): used, run on and
 * told apart once it is too old, and the GPS's as soon as it is there */
static void pc_clock(void)
{
    struct rx_clock c;
    uint64_t utc;
    int64_t pc = (int64_t)timeset_unix_of(2026, 12, 24, 12, 0, 0) * 1000 + 250;

    memset(&gps, 0, sizeof gps);
    rx_clock_start(&c, 0, 0);
    CHECK_EQ(rx_clock_ms(&c, &gps, 5000, &utc), RX_T_NONE);
    CHECK_EQ(rx_clock_pc(&c, pc, 5000, &utc), RX_T_PC);
    CHECK(utc == (uint64_t)pc);
    CHECK_EQ(rx_clock_ms(&c, &gps, 7000, &utc), RX_T_PC_OLD);       /* not given this time */
    CHECK(utc == (uint64_t)pc + 2000u);
    CHECK_EQ(rx_clock_pc(&c, pc + 3001, 8000, &utc), RX_T_PC);
    gps.on = gps.time_ok = 1;
    gps.year = 2026, gps.month = 12, gps.day = 24, gps.hh = 12, gps.mm = 0, gps.ss = 9;
    gps.rmc_ms = 9000;
    CHECK_EQ(rx_clock_ms(&c, &gps, 9100, &utc), RX_T_GPS);
    memset(&gps, 0, sizeof gps);
}

static void app_clock(void)
{
    struct rx_clock c;
    uint64_t utc;
    uint32_t noon = timeset_unix_of(2026, 12, 24, 12, 0, 0);

    rx_clock_start(&c, 0, 0);
    CHECK_EQ(rx_clock_ms(&c, &gps, 5000, &utc), RX_T_NONE);
    CHECK(utc == 0);
    rx_clock_start(&c, noon, 1000);                 /* ShackBox's, at the task's 1 s */
    CHECK_EQ(rx_clock_ms(&c, &gps, 3500, &utc), RX_T_SHACKBOX);
    CHECK(utc == (uint64_t)noon * 1000u + 2500u);
    /* the GPS's RMC for 12:00:05 came at 7300 ms: 12:00:05.700 at 8000 */
    gps.on = gps.time_ok = 1;
    gps.year = 2026, gps.month = 12, gps.day = 24, gps.hh = 12, gps.mm = 0, gps.ss = 5;
    gps.rmc_ms = 7300;
    CHECK_EQ(rx_clock_ms(&c, &gps, 8000, &utc), RX_T_GPS);
    CHECK(utc == (uint64_t)(noon + 5u) * 1000u + 700u);
    CHECK_EQ(rx_clock_into(utc, 15), 5700u);
    /* the GPS off: its last time runs on */
    gps.on = 0;
    CHECK_EQ(rx_clock_ms(&c, &gps, 20000, &utc), RX_T_HELD);
    CHECK(utc == (uint64_t)(noon + 5u) * 1000u + 12700u);
}

int main(void)
{
    pc_clock();
    app_clock();
#ifdef WEAK_NO_LIB
    printf(WEAK_TEST_NAME ": not run: no shackbox-modes PC build with JT9 (SBX_MODES_HOST_LIB)\n");
#else
    CHECK_EQ(rx_feed_start(weak_run_audio), 0);
    modes_offered();
    slots();
    no_clock_no_slots();
    jt9_area_held();
    jt9();
#if WEAK_OWN_CODES
    msk144();
    fst4w();
#endif
    noise_alone();
    weak_run_stop();
    CHECK(no_requests());
#endif
    return check_done(WEAK_TEST_NAME);
}
