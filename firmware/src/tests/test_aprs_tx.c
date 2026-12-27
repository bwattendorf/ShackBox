/* aprs_tx: the APRS beacon (app/aprs_tx.c) on the shared path
 * (app/gen_tx.c) on the PC: our call from the FT8 setting, the refusals
 * (Transmit OFF first, the bench lock, no touch, no call, no GPS
 * position, not FM, the band plan with FM's width, the radio not ready),
 * one press = one beacon (asked once, TXG_SRC_BEACON, FM only; disarmed
 * after, nothing again by itself), and how it ends. With the host build of
 * shackbox-modes (SBX_MODES_HOST_LIB) its own modulator, the frame sent
 * taken back through the library's own AFSK receiver (the frequency as the
 * discriminator), its deviation and length; without, a stand-in
 * (APRS_FAKE_LIB) for the rest. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "gps.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_aprs.h"
#include "lang.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd = 1;
struct gps_state gps;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}
static int asks, asked_s, asked_src = -1;

void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    radio_want_tx = seconds;
}

int radio_tx_audio_source(int src) { (void)src; return -1; }       /* compiled off */
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; (void)n; return -1; }
int play_ahead_ms(void) { return 0; }
static struct settings set;
void settings_get(struct settings *s) { *s = set; }
void settings_set(const struct settings *s) { set = *s; }

/* @n in @s */
static int has(const char *s, const char *n)
{
    for (; *s; s++) {
        int k = 0;

        while (n[k] && s[k] == n[k])
            k++;
        if (!n[k])
            return 1;
    }
    return 0;
}

#ifdef APRS_FAKE_LIB
static long fk_left;
static int fk_queued;
static char fk_call[16], fk_path[32], fk_table, fk_code, fk_comment[64];
int sbx_aprs_set_call(const char *call)
{
    snprintf(fk_call, sizeof fk_call, "%s", call ? call : "");
    return call && call[0] ? 0 : -1;
}
int sbx_aprs_set_path(const char *path)
{
    snprintf(fk_path, sizeof fk_path, "%s", path ? path : "");
    return path ? 0 : -1;
}
void sbx_aprs_set_deviation(int hz) { (void)hz; }
void sbx_aprs_set_txdelay(int flags) { (void)flags; }
int sbx_aprs_send_position(int32_t lat, int32_t lon, char table, char code, const char *comment)
{
    (void)lat, (void)lon;
    fk_table = table;
    fk_code = code;
    snprintf(fk_comment, sizeof fk_comment, "%s", comment ? comment : "");
    fk_queued = 1;
    return 0;
}
void sbx_aprs_tx_start(void) { fk_left = fk_queued ? 24000L * 7 / 10 : 0; fk_queued = 0; }
int sbx_aprs_tx_sample(int16_t mic, int16_t out[3])
{
    (void)mic;
    out[0] = out[1] = out[2] = 0;
    if (fk_left <= 0)
        return 0;
    fk_left -= 3;
    return 1;
}
void sbx_aprs_tx_stop(void) {}
/* SmartBeaconing: the test drives the decision through fk_sb_return */
static int fk_sb_return, fk_sb_resets;
int sbx_sb_update(uint32_t now_s, int speed_kmh_x10, int heading_deg)
{
    (void)now_s, (void)speed_kmh_x10, (void)heading_deg;
    return fk_sb_return;
}
void sbx_sb_reset(void) { fk_sb_resets++; }
int sbx_sb_set_params(int a, int b, int c, int d, int e, int f, int g)
{
    (void)a, (void)b, (void)c, (void)d, (void)e, (void)f, (void)g;
    return 0;
}
/* the digipeater library (the test drives fk_digi_pending; enable/mode
 * recorded; a pending frame moves into the fake modulator on tx_pending) */
static int fk_digi_enabled, fk_digi_mode_v = -1, fk_digi_pending_v;
static char fk_digi_call[16];
int sbx_digi_enable(const char *call, int mode, int max_n)
{
    (void)max_n;
    if (!call || !call[0]) {
        fk_digi_enabled = 0;
        return -1;
    }
    snprintf(fk_digi_call, sizeof fk_digi_call, "%s", call);
    fk_digi_enabled = 1;
    fk_digi_mode_v = mode;
    return 0;
}
void sbx_digi_disable(void) { fk_digi_enabled = 0; fk_digi_pending_v = 0; fk_digi_mode_v = -1; }
void sbx_digi_set_frequency(uint32_t hz) { (void)hz; }
void sbx_digi_allow_clear(void) {}
int sbx_digi_allow_add(uint32_t a, uint32_t b) { (void)a, (void)b; return 0; }
int sbx_digi_allow_hf_automatic(void) { return 0; }
int sbx_digi_pending(void) { return fk_digi_pending_v; }
int sbx_aprs_tx_pending(void)
{
    if (fk_left <= 0 && fk_digi_pending_v) {         /* take the queued repeat */
        fk_left = 24000L * 7 / 10;
        fk_digi_pending_v = 0;
    }
    return fk_left > 0;
}
#endif

#include "../app/gen_tx.c"
#include "../app/aprs_timer.c"
#include "../app/aprs_tx.c"
#include "../app/aprs_digi.c"
#include "../app/tx_enable.c"

#define HZ_APRS 144390000u

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&b, 0, sizeof b);
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    radio.hz = HZ_APRS;
    radio.mode = RADIO_FM;
    radio.squelch_open = 0;             /* the channel is clear unless a test opens it */
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    memset(&set, 0, sizeof set);
    memcpy(set.ft8_call, "K1ABC", 6);
    memset(&gps, 0, sizeof gps);
    gps.on = gps.fix = 1;
    gps.lat_e6 = 42350000;              /* 42.35 N, 71.0667 W: Boston, made up */
    gps.lon_e6 = -71066667;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_APRS, 1, 1), 0);
    memset(&tm, 0, sizeof tm);
    gen_tx_unlock(GEN_TX_TBEACON, 0, 1);
}

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

static void calls(void)
{
    char c[APRS_TX_CALL];

    CHECK_EQ(aprs_tx_call("K1ABC", c), 0);
    CHECK(host_same(c, "K1ABC-7"));
    CHECK_EQ(aprs_tx_call("n0call", c), 0);
    CHECK(host_same(c, "N0CALL-7"));
    CHECK_EQ(aprs_tx_call("K1ABC-9", c), 0);    /* its own SSID kept */
    CHECK(host_same(c, "K1ABC-9"));
    CHECK_EQ(aprs_tx_call("K1ABC-15", c), 0);
    CHECK(host_same(c, "K1ABC-15"));
    CHECK_EQ(aprs_tx_call("K1ABC-0", c), 0);    /* -0: none */
    CHECK(host_same(c, "K1ABC"));
    CHECK_EQ(aprs_tx_call("", c), -1);
    CHECK_EQ(aprs_tx_call(0, c), -1);
    CHECK_EQ(aprs_tx_call("N0CALLX", c), -1);   /* 7 characters */
    CHECK_EQ(aprs_tx_call("K1ABC-16", c), -1);
    CHECK_EQ(aprs_tx_call("K1ABC-", c), -1);
    CHECK_EQ(aprs_tx_call("K1ABC-07", c), -1);
    CHECK_EQ(aprs_tx_call("K1ABC-123", c), -1);
    CHECK_EQ(aprs_tx_call("K1/ABC", c), -1);
    CHECK_EQ(aprs_tx_call("-7", c), -1);
}

static void refusals(void)
{
    char t[80];

    reset();
    tx_guard_set_enabled(0);
    CHECK_EQ(aprs_tx_beacon(), TXG_TX_OFF);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "off"));
    radio.mode = RADIO_USB;
    gen_tx_unlock(GEN_TX_APRS, 0, 1);
    CHECK_EQ(aprs_tx_beacon(), TXG_TX_OFF);     /* OFF first, though locked and in USB */
    radio.mode = RADIO_FM;
    tx_guard_set_enabled(1);
    CHECK_EQ(GEN_TX_BENCH_APRS, 0);
    CHECK_EQ(aprs_tx_beacon(), TXG_LOCKED);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "locked (bench check first)"));
    CHECK_EQ(gen_tx_unlock(GEN_TX_APRS, 1, 1), 0);
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(aprs_tx_beacon(), TXG_NO_OPERATOR);
    tx_guard_operator();
    set.ft8_call[0] = 0;
    CHECK_EQ(aprs_tx_beacon(), TXG_LOCKED);     /* no call */
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "no call"));
    memcpy(set.ft8_call, "K1ABC", 6);
    gps.fix = 0;
    CHECK_EQ(aprs_tx_beacon(), TXG_LOCKED);     /* no position */
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "no GPS position"));
    gps.fix = 1;
    gps.lat_e6 = gps.lon_e6 = 0;
    CHECK_EQ(aprs_tx_beacon(), TXG_LOCKED);     /* 0, 0: no fix really */
    gps.lat_e6 = 42350000;
    gps.lon_e6 = -71066667;
    radio.mode = RADIO_USB;
    CHECK_EQ(aprs_tx_beacon(), TXG_NO_MODE);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "FM only"));
    radio.mode = RADIO_FM;
    radio.hz = 147995000u;              /* FM's width over 148 MHz */
    CHECK_EQ(aprs_tx_beacon(), TXG_OUT_OF_BAND);
    radio.hz = HZ_APRS;
    dsp_from_sd = 0;                    /* stock's DSP program */
    CHECK_EQ(aprs_tx_beacon(), GEN_TX_NOT_READY);
    dsp_from_sd = 1;
    radio_tx.on = 1;                    /* the PTT, say */
    CHECK_EQ(aprs_tx_beacon(), GEN_TX_BUSY);
    radio_tx.on = 0;
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_APRS), 0);
    CHECK_EQ(aprs_tx_on_air(), 0);
}

static void rules(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_BEACON];

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_BEACON));
    CHECK(APRS_TX_ASK_S < r->key_s);
    CHECK(APRS_TX_ASK_S <= tx_guard_ask_max(TXG_SRC_BEACON));
    CHECK(r->tries > 0 && r->per_hour > 0 && r->gap_s >= 60);
}

/* L2 (duty bound while the digipeater gap is 0): the APRS digipeater keeps
 * gap_s = 0 by design so it repeats promptly (docs/TX_WATCHDOG.md). That is
 * safe only because the per-hour budget and the key-down keep the duty
 * bounded without a gap. Guard those so the documented bound cannot silently
 * loosen: budget 30/hour, key-down 5 s => at most 150 s/hour, about 4 %.
 * (A regression guard, not a failing-first fix: the only behaviour change
 * for L2, a non-zero gap, would change the TXG_SRC_DIGI gap_s limit in
 * tx_guard, which is out of scope for this branch.) */
static void digi_rate_bound(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_DIGI];

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_DIGI));     /* the operator watchdog holds it */
    CHECK(r->per_hour > 0 && r->per_hour <= 30);
    CHECK(r->key_s > 0 && r->key_s <= 5);
    CHECK(r->per_hour * r->key_s <= 150);       /* <= ~4 % duty whatever the traffic */
    CHECK(APRS_TX_ASK_S < r->key_s);            /* the ask fits inside the key-down */
}

#ifndef APRS_FAKE_LIB
static char heard[400];
static int n_heard;

static void on_frame(const char *tnc2, int len)
{
    if (len > 0 && len < (int)sizeof heard) {
        memcpy(heard, tnc2, (size_t)len);
        heard[len] = 0;
    }
    n_heard++;
}
#endif

static int16_t sent_f[24000 * 4];

/* one press, one beacon: asked once; the frame, its deviation, its length */
static void one_press(void)
{
    const struct dv_mode *d;
    int16_t out[LINK_TX_PER];
    long n = 0;
    int lo = 0, hi = 0;
    char t[80];

    reset();
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_s, APRS_TX_ASK_S);
    CHECK_EQ(asked_src, TXG_SRC_BEACON);
    CHECK_EQ(radio_tx_digital, 1);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "K1ABC-7, sending"));
    CHECK_EQ(aprs_tx_beacon(), GEN_TX_BUSY);     /* not twice */
    CHECK_EQ(asks, 1);
    radio_takes(1);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);
    d = gen_tx_voc_mode();
    CHECK(d != 0);
    if (!d)
        return;
    d->tx_start();
    radio_tx_hold = 1;
    gen_tx_poll();
    while (n + LINK_TX_PER <= (long)(sizeof sent_f / sizeof sent_f[0])) {
        int r = d->tx_sample(0, out);

        for (int k = 0; k < LINK_TX_PER; k++) {
            int hz = (int)((long)out[k] * 4000 / 32768);

            sent_f[n + k] = out[k];
            lo = hz < lo ? hz : lo;
            hi = hz > hi ? hz : hi;
        }
        n += LINK_TX_PER;
        if (!r)
            break;
    }
    printf("APRS beacon: %.2f s, deviation %d..%d Hz", n / 24000.0, lo, hi);
    CHECK(n / 24000.0 < APRS_TX_ASK_S - 1);
#ifndef APRS_FAKE_LIB
    CHECK(n / 24000.0 > 0.4);
    CHECK(hi > APRS_TX_DEV_HZ * 95 / 100 && hi <= APRS_TX_DEV_HZ + 20);
    CHECK(-lo > APRS_TX_DEV_HZ * 95 / 100 && -lo <= APRS_TX_DEV_HZ + 20);
    {
        /* the frequency is what an FM receiver's discriminator gives: the
           library's own receiver takes it at 5 units a Hz */
        static int16_t disc[sizeof sent_f / sizeof sent_f[0] + 4800];
        long m = 0;

        for (long i = 0; i < 2400; i++)
            disc[m++] = 0;
        for (long i = 0; i < n; i++)
            disc[m++] = (int16_t)((long)sent_f[i] * 4000 / 32768 * 5);
        for (long i = 0; i < 2400; i++)
            disc[m++] = 0;
        sbx_aprs_on_frame(on_frame);
        sbx_aprs_rx_start();
        for (long i = 0; i < m; i += 240)
            sbx_aprs_rx_samples(disc + i, (int)(m - i < 240 ? m - i : 240));
        printf("; heard back: %s\n", n_heard ? heard : "nothing");
        CHECK_EQ(n_heard, 1);
        CHECK(has(heard, "K1ABC-7>APZ705,WIDE1-1,WIDE2-1:=4221.00N/07104.00W[ShackBox"));
        sbx_aprs_on_frame(0);
    }
#else
    printf("\n");
#endif
    radio_tx_hold = 0;                  /* the voc task: all out */
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    aprs_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK_EQ(aprs_tx_on_air(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_APRS), 0);     /* one press, one beacon */
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "sent"));
    for (int k = 0; k < 100; k++) {     /* nothing again by itself */
        host_rtos_ticks += 1000;
        gen_tx_poll();
        aprs_tx_poll();
    }
    CHECK_EQ(asks, 1);
    CHECK_EQ(radio_want_tx, -1);
}

static void ending(void)
{
    char t[80];

    /* Transmit OFF while sending */
    reset();
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);
    radio_takes(1);
    gen_tx_poll();
    tx_guard_set_enabled(0);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    aprs_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "stopped"));
    tx_guard_set_enabled(1);
    /* the page closed while sending */
    reset();
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);
    radio_takes(1);
    gen_tx_poll();
    aprs_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK_EQ(radio_tx_digital, 0);
    tx_guard_operator();
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);         /* the next press still goes */
    CHECK_EQ(asks, 2);
    /* refused by radio.c (tx_guard: its gap, say): given up, withdrawn */
    reset();
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);
    host_rtos_ticks += GEN_TX_REFUSED_MS + 1;
    gen_tx_poll();
    aprs_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_REFUSED);
    CHECK(radio_want_tx <= 0);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "refused"));
    CHECK_EQ(gen_tx_armed(GEN_TX_APRS), 0);
}

/* one transmission of the mode asked, all the way out */
static void run_out(void)
{
    const struct dv_mode *d;
    int16_t out[LINK_TX_PER];

    radio_takes(1);
    gen_tx_poll();
    d = gen_tx_voc_mode();
    CHECK(d != 0);
    if (!d)
        return;
    d->tx_start();
    radio_tx_hold = 1;
    gen_tx_poll();
    for (long n = 0; n < 24000L * APRS_TX_ASK_S && d->tx_sample(0, out); n += LINK_TX_PER)
        ;
    radio_tx_hold = 0;
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    aprs_tx_poll();
}

/* @s seconds of the page's polls, a second apart; the asks in them */
static int wait_s(int s)
{
    int before = asks;

    for (int k = 0; k < s; k++) {
        host_rtos_ticks += 1000;
        gen_tx_poll();
        aprs_tx_poll();
        if (radio_want_tx > 0)
            run_out();
    }
    return asks - before;
}

/* the timed beacon (aprs_timer.h): its own lock, a touch to start; the
 * first at once and then every N minutes under TXG_SRC_TBEACON; stopped
 * for good by TIMER, the page closed, Transmit OFF, the dial moved, the
 * mode changed, another mode armed, a beacon refused */
static void timed(void)
{
    char t[96];

    reset();
    CHECK_EQ(GEN_TX_BENCH_TBEACON, 0);
    CHECK_EQ(aprs_tx_timer_start(10), TXG_LOCKED);              /* its own lock */
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "beacon locked (bench check first)"));
    CHECK_EQ(gen_tx_unlock(GEN_TX_TBEACON, 1, 1), 0);
    tx_guard_set_enabled(0);
    CHECK_EQ(aprs_tx_timer_start(10), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(aprs_tx_timer_start(10), TXG_NO_OPERATOR);         /* a touch */
    tx_guard_operator();
    radio.mode = RADIO_USB;
    CHECK_EQ(aprs_tx_timer_start(10), TXG_NO_MODE);
    radio.mode = RADIO_FM;
    CHECK_EQ(asks, 0);
    CHECK_EQ(aprs_tx_timer_on(), 0);

    /* every 5 minutes (the least: 2 typed is 5) */
    CHECK_EQ(aprs_tx_timer_start(2), TXG_OK);
    CHECK_EQ(aprs_tx_timer_minutes(), 5);
    CHECK(aprs_tx_timer_on());
    CHECK_EQ(asks, 1);                  /* the first at once */
    CHECK_EQ(asked_src, TXG_SRC_TBEACON);
    CHECK_EQ(asked_s, APRS_TX_ASK_S);
    run_out();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK(gen_tx_armed(GEN_TX_TBEACON));        /* still armed: the next to come */
    CHECK(aprs_tx_status(t, sizeof t));
    CHECK_EQ(wait_s(5), 0);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "every 5 min") && has(t, "1 sent"));
    CHECK_EQ(wait_s(300 - 5 - 3), 0);
    CHECK_EQ(wait_s(6), 1);             /* 5 minutes after the first */
    CHECK_EQ(asked_src, TXG_SRC_TBEACON);
    CHECK_EQ(wait_s(1200), 4);
    CHECK_EQ(tm.sent, 6);

    /* TIMER again: stopped, never again by itself */
    aprs_tx_timer_stop();
    CHECK_EQ(aprs_tx_timer_on(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_TBEACON), 0);
    CHECK_EQ(wait_s(1800), 0);

    /* the dial moved, the mode changed, Transmit OFF, the page closed,
       another mode armed: each stops it */
    for (int k = 0; k < 5; k++) {
        tx_guard_operator();
        CHECK_EQ(aprs_tx_timer_start(5), TXG_OK);
        run_out();
        if (k == 0)
            radio.hz += 25000;
        else if (k == 1)
            radio.mode = RADIO_USB;
        else if (k == 2)
            tx_guard_set_enabled(0);
        else if (k == 3)
            aprs_tx_stop();
        else
            CHECK_EQ(gen_tx_arm(GEN_TX_APRS), TXG_OK);
        CHECK_EQ(wait_s(1), 0);
        CHECK_EQ(aprs_tx_timer_on(), 0);
        CHECK_EQ(gen_tx_armed(GEN_TX_TBEACON), 0);
        radio.hz = HZ_APRS;
        radio.mode = RADIO_FM;
        tx_guard_set_enabled(1);
        gen_tx_disarm(GEN_TX_APRS);
        CHECK_EQ(wait_s(900), 0);       /* never again by itself */
    }
    CHECK(aprs_tx_status(t, sizeof t) || 1);

    /* a beacon refused by radio.c (tx_guard's limits): stopped */
    tx_guard_operator();
    CHECK_EQ(aprs_tx_timer_start(5), TXG_OK);
    host_rtos_ticks += GEN_TX_REFUSED_MS + 1;
    gen_tx_poll();
    aprs_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_REFUSED);
    CHECK_EQ(aprs_tx_timer_on(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_TBEACON), 0);
    radio_want_tx = -1;
    CHECK_EQ(wait_s(900), 0);
}

/* The timed beacon with tx_guard's own clock and decisions (#109 A2): the
 * radio's stand-in asks tx_guard_may_key as radio.c does and counts the
 * key-up, and the watchdog's clock runs with the page's. With SET >
 * Function > Auto TX minutes at 60 (saved, put back by tx_enable_load),
 * a 5-minute timer goes on without a touch until its own rule stops it
 * (TXG_SRC_TBEACON: 10 without a touch, TXG_NO_REPLY), not the watchdog;
 * with the default 10 the watchdog stops it at its third beacon (no touch
 * for 10 minutes). With a touch in between, 12 in the hour, its own
 * hourly limit. */
static int guard_refused;               /* the last tx_guard refusal, TXG_OK none */

static int wait_guard_s(int s)
{
    int before = asks;

    for (int k = 0; k < s; k++) {
        if (radio_want_tx > 0) {        /* radio.c's next poll takes the ask */
            int why = tx_guard_may_key(asked_src, radio.hz, radio.mode, 1);

            if (why != TXG_OK) {        /* refused, nothing keyed */
                guard_refused = why;
                radio_want_tx = -1;
            } else {
                tx_guard_keyed(1);
                run_out();
                tx_guard_keyed(0);
            }
        }
        host_rtos_ticks += 1000;
        tx_guard_clock(1000);           /* radio.c's poll: the watchdog's clock */
        gen_tx_poll();
        aprs_tx_poll();
    }
    return asks - before;
}

static void timed_watchdog(int auto_min, int touch_at_s, int want_beacons, int want_why)
{
    char t[96];

    reset();
    set.tx_auto_min = (uint8_t)auto_min;        /* SET > Function > Auto TX minutes, saved */
    tx_enable_load(&set);                       /* the start: OFF, the minutes put back */
    CHECK_EQ(tx_guard_auto_min(), auto_min ? auto_min : TX_GUARD_AUTO_MIN_DEFAULT);
    tx_guard_set_enabled(1);                    /* the operator turns Transmit ON */
    CHECK_EQ(gen_tx_unlock(GEN_TX_TBEACON, 1, 1), 0);
    tx_guard_operator();
    guard_refused = TXG_OK;
    tm.sent = 0;
    CHECK_EQ(aprs_tx_timer_start(5), TXG_OK);   /* the first at once */
    if (touch_at_s) {
        wait_guard_s(touch_at_s);
        tx_guard_operator();                    /* a touch on the panel */
    }
    wait_guard_s(3600 - 1 - touch_at_s);        /* the first hour */
    CHECK_EQ((int)tm.sent, want_beacons);
    CHECK_EQ(guard_refused, want_why);
    if (want_why != TXG_OK) {
        CHECK_EQ(aprs_tx_timer_on(), 0);        /* a refusal stops it for good */
        CHECK(aprs_tx_status(t, sizeof t) || 1);
    }
    aprs_tx_timer_stop();
}

static void timed_guard(void)
{
    /* Auto TX 60: ten in 45 minutes with no touch, then its own rule */
    timed_watchdog(60, 0, 10, TXG_NO_REPLY);
    /* Auto TX OFF (the default; an older file's 0): the same, no watchdog */
    timed_watchdog(0, 0, 10, TXG_NO_REPLY);
    /* Auto TX 10: the watchdog at 10 min */
    timed_watchdog(10, 0, 2, TXG_NO_OPERATOR);
    /* Auto TX 60 and a touch at 32 min: twelve in the hour, its own limit */
    timed_watchdog(60, 32 * 60, 12, TXG_OK);
}

/* With the Japanese translation (src/ui/lang/ja.txt, as LANG.TXT on the
 * card) loaded, every status line the beacon gives is in Japanese: none
 * of the English left, the call still in it */
static void japanese(void)
{
    static char text[512 * 1024];
    static uint32_t mem[LANG_MEM_MAX(LANG_ARENA) / 4];      /* the whole table, the worst case */
    struct lang_load ld;
    FILE *f = fopen("../../ui/lang/ja.txt", "rb");
    size_t n = f ? fread(text, 1, sizeof text, f) : 0;
    char t[96];

    if (f)
        fclose(f);
    CHECK(n > 1000 && n < sizeof text); /* all of it read */
    if (n < 1000)
        return;
    CHECK_EQ(lang_begin(&ld, mem, sizeof mem), 0);
    lang_feed(&ld, (const uint8_t *)text, (uint32_t)n);
    CHECK(lang_end(&ld) > 0);
    CHECK_EQ(ld.bad, 0);
    CHECK(lang_active());
    reset();
    tx_guard_set_enabled(0);
    CHECK_EQ(aprs_tx_beacon(), TXG_TX_OFF);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "APRS送信") && !has(t, "transmit is off"));
    tx_guard_set_enabled(1);
    gen_tx_unlock(GEN_TX_APRS, 0, 1);
    CHECK_EQ(aprs_tx_beacon(), TXG_LOCKED);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "APRS送信") && !has(t, "locked"));
    CHECK_EQ(gen_tx_unlock(GEN_TX_APRS, 1, 1), 0);
    tx_guard_operator();
    radio.mode = RADIO_USB;
    CHECK_EQ(aprs_tx_beacon(), TXG_NO_MODE);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "APRS送信") && !has(t, "only"));
    radio.mode = RADIO_FM;
    tx_guard_operator();
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "APRS送信") && has(t, "K1ABC-7") && !has(t, "sending"));
    gen_tx_stop();
    radio_takes(0);
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    aprs_tx_poll();
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "APRS送信") && !has(t, "stopped") && !has(t, "refused"));
    lang_forget();
}

/* "aprs set"'s choices (dig_cfg2.h, bytes 812..855) are the beacon's
 * words: none set, what it always sent; set, the SSID, path, symbol and
 * comment chosen. They never make a beacon go out: Transmit OFF still
 * refuses with every one of them set */
static void station_words(void)
{
    struct dig_cfg2 c;

    reset();
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);
    CHECK_STR(b.call, "K1ABC-7");
    CHECK_STR(b.path, APRS_TX_PATH);
    CHECK_EQ(b.table, APRS_TX_TABLE);
    CHECK_EQ(b.code, APRS_TX_CODE);
    CHECK_STR(b.comment, APRS_TX_COMMENT);

    reset();
    dig_cfg2_read(&set, &c);
    c.aprs.ssid = 9;
    c.aprs.path_i = 3;                  /* WIDE2-2 */
    c.aprs.sym_i = 2;                   /* RV */
    memcpy(c.aprs.comment, "Portable 5W", 12);
    dig_cfg2_write(&set, &c);
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);
    CHECK_STR(b.call, "K1ABC-9");
    CHECK_STR(b.path, "WIDE2-2");
    CHECK_EQ(b.table, '/');
    CHECK_EQ(b.code, 'R');
    CHECK_STR(b.comment, "Portable 5W");
#ifndef APRS_FAKE_LIB
    {
        /* the library's own modulator and receiver: the frame heard back */
        static int16_t disc[sizeof sent_f / sizeof sent_f[0] + 4800];
        const struct dv_mode *d;
        int16_t out[LINK_TX_PER];
        long n = 0, m = 0;

        radio_takes(1);
        gen_tx_poll();
        d = gen_tx_voc_mode();
        CHECK(d != 0);
        if (d) {
            d->tx_start();
            while (n + LINK_TX_PER <= (long)(sizeof sent_f / sizeof sent_f[0])) {
                int r = d->tx_sample(0, out);

                for (int k = 0; k < LINK_TX_PER; k++)
                    sent_f[n + k] = out[k];
                n += LINK_TX_PER;
                if (!r)
                    break;
            }
            for (long i = 0; i < 2400; i++)
                disc[m++] = 0;
            for (long i = 0; i < n; i++)
                disc[m++] = (int16_t)((long)sent_f[i] * 4000 / 32768 * 5);
            for (long i = 0; i < 2400; i++)
                disc[m++] = 0;
            n_heard = 0;
            sbx_aprs_on_frame(on_frame);
            sbx_aprs_rx_start();
            for (long i = 0; i < m; i += 240)
                sbx_aprs_rx_samples(disc + i, (int)(m - i < 240 ? m - i : 240));
            printf("APRS beacon, aprs set's words: heard back: %s\n", n_heard ? heard : "nothing");
            CHECK_EQ(n_heard, 1);
            CHECK(has(heard, "K1ABC-9>APZ705,WIDE2-2:=4221.00N/07104.00WRPortable 5W"));
            sbx_aprs_on_frame(0);
        }
    }
#else
    radio_takes(1);
    gen_tx_poll();
    if (gen_tx_voc_mode()) {
        gen_tx_voc_mode()->tx_start();  /* the voc task's: what the library is given */
        CHECK_STR(fk_call, "K1ABC-9");
        CHECK_STR(fk_path, "WIDE2-2");
        CHECK_EQ(fk_table, '/');
        CHECK_EQ(fk_code, 'R');
        CHECK_STR(fk_comment, "Portable 5W");
    } else {
        CHECK(0);
    }
#endif

    /* SSID 0: the call alone; a call with its own "-n" keeps it */
    reset();
    c.aprs.ssid = 0;
    dig_cfg2_write(&set, &c);
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);
    CHECK_STR(b.call, "K1ABC");
    reset();
    memcpy(set.ft8_call, "K1ABC-3", 8);
    c.aprs.ssid = 12;
    dig_cfg2_write(&set, &c);
    CHECK_EQ(aprs_tx_beacon(), TXG_OK);
    CHECK_STR(b.call, "K1ABC-3");

    /* every word set, Transmit OFF: refused, nothing asked */
    reset();
    dig_cfg2_write(&set, &c);
    tx_guard_set_enabled(0);
    CHECK_EQ(aprs_tx_beacon(), TXG_TX_OFF);
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_want_tx, -1);
}

/* one second of the aprs task (SmartBeaconing's VFP decision) and then the
 * gui polls; the SmartBeaconing library's answer is @due. The asks in it. */
#ifdef APRS_FAKE_LIB
static int wait_smart_s(int s, int due)
{
    int before = asks;

    for (int k = 0; k < s; k++) {
        host_rtos_ticks += 1000;
        fk_sb_return = due;             /* the library's decision this second */
        aprs_smart_vfp();               /* the aprs task (VFP): sets smart_due */
        gen_tx_poll();
        aprs_tx_poll();                 /* the gui task: reads smart_due, keys */
        if (radio_want_tx > 0)
            run_out();
    }
    return asks - before;
}

/* SmartBeaconing (#13): OFF at start and after a reset; its own lock; a
 * touch, Transmit ON, a call and FM to start; the library's movement
 * decision drives the beacons, through TXG_SRC_BEACON (not TBEACON); the
 * same stops as the timer; one slot with the timer (one at a time). */
static void smart(void)
{
    char t[96];

    reset();
    CHECK_EQ(aprs_tx_smart_on(), 0);                /* off at start */
    /* the shared TBEACON bench lock holds it */
    CHECK_EQ(GEN_TX_BENCH_TBEACON, 0);
    CHECK_EQ(aprs_tx_smart_start(), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_TBEACON, 1, 1), 0);
    /* Transmit OFF first */
    tx_guard_set_enabled(0);
    CHECK_EQ(aprs_tx_smart_start(), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    /* a touch */
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(aprs_tx_smart_start(), TXG_NO_OPERATOR);
    tx_guard_operator();
    /* FM only */
    radio.mode = RADIO_USB;
    CHECK_EQ(aprs_tx_smart_start(), TXG_NO_MODE);
    radio.mode = RADIO_FM;
    CHECK_EQ(asks, 0);

    /* start it: nothing until the library says due */
    fk_sb_resets = 0;
    CHECK_EQ(aprs_tx_smart_start(), TXG_OK);
    CHECK(aprs_tx_smart_on());
    CHECK_EQ(aprs_tx_timer_on(), 0);                /* smart is not the timed beacon */
    CHECK_EQ(wait_smart_s(120, 0), 0);              /* not due: no beacon in two minutes */
    CHECK(aprs_tx_smart_on());
    CHECK(aprs_tx_status(t, sizeof t) && has(t, "smart"));   /* the running line (old notes expired) */
    CHECK_EQ(fk_sb_resets >= 1, 1);                 /* the aprs task reset it (next fix at once) */
    /* due now: one beacon, on TXG_SRC_BEACON (the smart source, not TBEACON) */
    CHECK_EQ(wait_smart_s(1, 1), 1);
    CHECK_EQ(asked_src, TXG_SRC_BEACON);
    CHECK_EQ(asked_s, APRS_TX_ASK_S);
    CHECK_EQ(tm.sent, 1);
    CHECK(gen_tx_armed(GEN_TX_TBEACON));            /* still armed: more to come */

    /* each stop: the dial, the mode, Transmit OFF, the page, another mode */
    for (int k = 0; k < 5; k++) {
        tx_guard_operator();
        CHECK_EQ(aprs_tx_smart_start(), TXG_OK);
        CHECK_EQ(wait_smart_s(1, 1), 1);            /* a beacon to be sure it is going */
        if (k == 0)
            radio.hz += 25000;
        else if (k == 1)
            radio.mode = RADIO_USB;
        else if (k == 2)
            tx_guard_set_enabled(0);
        else if (k == 3)
            aprs_tx_stop();
        else
            CHECK_EQ(gen_tx_arm(GEN_TX_APRS), TXG_OK);
        CHECK_EQ(wait_smart_s(1, 1), 0);
        CHECK_EQ(aprs_tx_smart_on(), 0);
        CHECK_EQ(gen_tx_armed(GEN_TX_TBEACON), 0);
        radio.hz = HZ_APRS;
        radio.mode = RADIO_FM;
        tx_guard_set_enabled(1);
        gen_tx_disarm(GEN_TX_APRS);
        CHECK_EQ(wait_smart_s(60, 1), 0);           /* never again by itself */
    }

    /* switching timed -> smart and back stops the other (one slot). Let
     * each first beacon finish before switching (can't switch mid-key). */
    tx_guard_operator();
    CHECK_EQ(aprs_tx_timer_start(5), TXG_OK);
    CHECK(aprs_tx_timer_on());
    run_out();                                      /* the timer's first beacon out */
    tx_guard_operator();
    CHECK_EQ(aprs_tx_smart_start(), TXG_OK);
    CHECK(aprs_tx_smart_on());
    CHECK_EQ(aprs_tx_timer_on(), 0);                /* the timer stopped */
    CHECK_EQ(wait_smart_s(1, 1), 1);                /* a smart beacon out */
    tx_guard_operator();
    CHECK_EQ(aprs_tx_timer_start(5), TXG_OK);
    CHECK_EQ(aprs_tx_smart_on(), 0);                /* smart stopped */
    aprs_tx_timer_stop();
    radio_want_tx = -1;
}

/* one turn of the aprs task's digipeater work, then the key-up it may ask
 * for runs to its end. Returns the asks in it. */
static int digi_cycle(void)
{
    int before = asks;

    host_rtos_ticks += 1000;
    aprs_digi_vfp();                    /* the aprs task (VFP): enable/freq, and gen_tx_start if a frame waits */
    gen_tx_poll();
    if (radio_want_tx > 0)
        run_out();
    aprs_digi_vfp();                    /* sees the result: repeats++ */
    return asks - before;
}

/* The digipeater (#13): OFF at start; its own lock; a touch, Transmit ON
 * and a call to turn on; a heard frame repeated through gen_tx with
 * TXG_SRC_DIGI; fill-in vs wide passed to the library; stopped by Off, the
 * page, Transmit OFF, another mode armed; one slot with the beacons. */
static void digi(void)
{
    char t[96];

    reset();
    sel = APRS_DIGI_OFF;
    applied = APRS_DIGI_OFF;
    repeats = 0;
    sending = 0;
    sbx_digi_disable();
    fk_digi_pending_v = 0;
    gen_tx_unlock(GEN_TX_DIGI, 0, 1);

    CHECK_EQ(aprs_digi_mode(), APRS_DIGI_OFF);         /* off at start */
    CHECK_EQ(aprs_digi_on(), 0);
    /* its own bench lock */
    CHECK_EQ(GEN_TX_BENCH_DIGI, 0);
    CHECK_EQ(aprs_digi_set(APRS_DIGI_FILLIN), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_DIGI, 1, 1), 0);
    /* Transmit OFF first */
    tx_guard_set_enabled(0);
    CHECK_EQ(aprs_digi_set(APRS_DIGI_FILLIN), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    /* no call: refused */
    memset(set.ft8_call, 0, sizeof set.ft8_call);
    CHECK_EQ(aprs_digi_set(APRS_DIGI_FILLIN), TXG_LOCKED);
    memcpy(set.ft8_call, "K1ABC", 6);
    /* a touch */
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(aprs_digi_set(APRS_DIGI_FILLIN), TXG_NO_OPERATOR);
    tx_guard_operator();

    /* on, fill-in: the library enabled with our call, mode 0 */
    CHECK_EQ(aprs_digi_set(APRS_DIGI_FILLIN), TXG_OK);
    CHECK(aprs_digi_on());
    CHECK_EQ(aprs_digi_mode(), APRS_DIGI_FILLIN);
    CHECK_EQ(digi_cycle(), 0);                         /* nothing heard: no key-up */
    CHECK_EQ(fk_digi_enabled, 1);
    CHECK_EQ(fk_digi_mode_v, 0);                        /* fill-in */
    CHECK(has(fk_digi_call, "K1ABC"));
    CHECK(aprs_digi_status(t, sizeof t) && has(t, "fill-in"));

    /* a frame heard: one repeat, on TXG_SRC_DIGI */
    fk_digi_pending_v = 1;
    CHECK_EQ(digi_cycle(), 1);
    CHECK_EQ(asked_src, TXG_SRC_DIGI);
    CHECK_EQ(asked_s, APRS_TX_ASK_S);
    CHECK_EQ(repeats, 1u);
    CHECK_EQ(fk_digi_pending_v, 0);                    /* taken */
    CHECK_EQ(digi_cycle(), 0);                          /* none now: quiet */

    /* not FM: no key-up (gen_tx_start refuses the mode) */
    radio.mode = RADIO_USB;
    fk_digi_pending_v = 1;
    CHECK_EQ(digi_cycle(), 0);
    CHECK_EQ(repeats, 1u);
    radio.mode = RADIO_FM;
    fk_digi_pending_v = 0;             /* drop that held frame before the next check */

    /* wide mode: the library gets mode 1 */
    tx_guard_operator();
    CHECK_EQ(aprs_digi_set(APRS_DIGI_WIDE), TXG_OK);
    CHECK_EQ(digi_cycle(), 0);                          /* apply the new mode */
    CHECK_EQ(fk_digi_mode_v, 1);

    /* each stop: Off (also the page-close path), Transmit OFF, another
     * mode armed. The library is disabled by the next aprs task tick. */
    for (int k = 0; k < 3; k++) {
        tx_guard_operator();
        CHECK_EQ(aprs_digi_set(APRS_DIGI_FILLIN), TXG_OK);
        CHECK(aprs_digi_on());
        digi_cycle();                   /* the library is enabled now */
        CHECK_EQ(fk_digi_enabled, 1);
        if (k == 0)
            aprs_digi_off();            /* DIGI Off, and the page-close path */
        else if (k == 1)
            tx_guard_set_enabled(0);    /* Transmit OFF */
        else {
            tx_guard_operator();
            CHECK_EQ(gen_tx_arm(GEN_TX_APRS), TXG_OK);  /* another mode armed takes the slot */
        }
        digi_cycle();                   /* the aprs task turns it off */
        CHECK_EQ(aprs_digi_on(), 0);
        CHECK_EQ(fk_digi_enabled, 0);   /* the library disabled */
        tx_guard_set_enabled(1);
        gen_tx_disarm(GEN_TX_APRS);
        fk_digi_pending_v = 1;          /* never repeats once off */
        CHECK_EQ(digi_cycle(), 0);
        fk_digi_pending_v = 0;
    }

    /* one slot with the beacon: starting the timed beacon stops the digi */
    tx_guard_operator();
    CHECK_EQ(aprs_digi_set(APRS_DIGI_FILLIN), TXG_OK);
    CHECK(aprs_digi_on());
    tx_guard_operator();
    gen_tx_unlock(GEN_TX_TBEACON, 1, 1);
    CHECK_EQ(aprs_tx_timer_start(5), TXG_OK);
    digi_cycle();
    CHECK_EQ(aprs_digi_on(), 0);        /* the digi's arming was taken by the beacon */
    aprs_tx_timer_stop();
    aprs_digi_off();
    radio_want_tx = -1;
}

/* M1 (listen before transmit): the digipeater must check the channel is
 * clear BEFORE it asks gen_tx to key. A frame waiting while the channel is
 * busy (FM squelch open) is held, not keyed over; it repeats once clear. */
static void digi_busy(void)
{
    reset();
    sel = APRS_DIGI_OFF;
    applied = APRS_DIGI_OFF;
    repeats = 0;
    sending = 0;
    sbx_digi_disable();
    fk_digi_pending_v = 0;
    gen_tx_unlock(GEN_TX_DIGI, 1, 1);
    tx_guard_operator();
    CHECK_EQ(aprs_digi_set(APRS_DIGI_FILLIN), TXG_OK);
    CHECK_EQ(digi_cycle(), 0);              /* enable the library, nothing heard yet */

    /* a frame heard, but the channel is busy: no key-up, the frame kept */
    fk_digi_pending_v = 1;
    radio.squelch_open = 1;
    CHECK_EQ(digi_cycle(), 0);              /* did not ask over a busy channel */
    CHECK_EQ(repeats, 0u);
    CHECK_EQ(fk_digi_pending_v, 1);         /* held, not dropped */

    /* the channel clears: now it repeats the held frame, on TXG_SRC_DIGI */
    radio.squelch_open = 0;
    CHECK_EQ(digi_cycle(), 1);
    CHECK_EQ(asked_src, TXG_SRC_DIGI);
    CHECK_EQ(repeats, 1u);
    CHECK_EQ(fk_digi_pending_v, 0);

    aprs_digi_off();
    radio.squelch_open = 0;
    radio_want_tx = -1;
}

/* M1 (listen before transmit): the SmartBeacon must do the same. A beacon
 * the library says is due while the channel is busy is deferred, not sent;
 * it goes out once the channel is clear. */
static void smart_busy(void)
{
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_TBEACON, 1, 1), 0);
    tx_guard_operator();
    CHECK_EQ(aprs_tx_smart_start(), TXG_OK);

    /* due every second, but the channel is busy: no beacon */
    radio.squelch_open = 1;
    CHECK_EQ(wait_smart_s(3, 1), 0);        /* not sent over a busy channel */

    /* the channel clears: the due beacon goes out, on TXG_SRC_BEACON */
    radio.squelch_open = 0;
    CHECK_EQ(wait_smart_s(1, 1), 1);
    CHECK_EQ(asked_src, TXG_SRC_BEACON);

    aprs_tx_stop();
    radio.squelch_open = 0;
    radio_want_tx = -1;
}

/* L4: once the automatic-transmit watchdog has suspended keying (no operator
 * touch for Auto TX minutes), the status line says "waiting for operator"
 * instead of looking as if it were still repeating. A touch (the watchdog's
 * next poll takes it) brings it back to the running line. */
static void digi_watchdog_status(void)
{
    char t[96];
    uint32_t limit_ms;

    reset();
    sel = APRS_DIGI_OFF;
    applied = APRS_DIGI_OFF;
    repeats = 0;
    sending = 0;
    sbx_digi_disable();
    fk_digi_pending_v = 0;
    gen_tx_unlock(GEN_TX_DIGI, 1, 1);
    tx_guard_operator();
    CHECK_EQ(aprs_digi_set(APRS_DIGI_FILLIN), TXG_OK);
    /* no limit, as at first: never waiting */
    tx_guard_clock(24 * 3600000u);
    CHECK(aprs_digi_status(t, sizeof t) && !has(t, "waiting"));
    tx_guard_set_auto_min(10);
    tx_guard_operator();
    tx_guard_clock(1);
    limit_ms = (uint32_t)tx_guard_auto_min() * 60000u;

    /* just turned on: running, not waiting */
    CHECK(aprs_digi_status(t, sizeof t) && has(t, "fill-in") && !has(t, "waiting"));

    /* Auto TX minutes with no touch: the watchdog has suspended keying */
    tx_guard_clock(limit_ms + 1);
    CHECK(aprs_digi_status(t, sizeof t) && has(t, "waiting for operator"));

    /* a touch (and the next watchdog poll takes it): running again */
    tx_guard_operator();
    tx_guard_clock(1);
    CHECK(aprs_digi_status(t, sizeof t) && has(t, "fill-in") && !has(t, "waiting"));

    aprs_digi_off();
    radio_want_tx = -1;
}

#endif

int main(void)
{
#ifdef APRS_FAKE_LIB
    printf("modulator: the test's stand-in (no host build of shackbox-modes)\n");
#else
    printf("modulator: shackbox-modes' own (its host build)\n");
#endif
    calls();
    refusals();
    rules();
    digi_rate_bound();
    one_press();
    ending();
    timed();
    timed_guard();
    japanese();
    station_words();
#ifdef APRS_FAKE_LIB
    smart();
    digi();
    digi_busy();
    smart_busy();
    digi_watchdog_status();
#endif
    return check_done("test_aprs_tx");
}
