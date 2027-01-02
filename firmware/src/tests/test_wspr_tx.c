/* wspr_tx: WSPR transmit (app/wspr_tx.c) on the shared path (app/gen_tx.c)
 * on the PC: the power it reports, the even-minute timing, the press's
 * refusals (Transmit OFF first, the bench lock, no touch, no call, no
 * time), one press = one transmission (asked once, at the even minute,
 * TXG_SRC_WSPR, USB only; disarmed after), stopping by a second press.
 * With the host build of shackbox-modes (SBX_MODES_HOST_LIB) its own
 * transmitter: the four tones 1.46 Hz apart at the offset, 162 symbols
 * in 110.6 s; without, a stand-in (WSPR_FAKE_LIB) for the rest. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_wspr.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

static int asks, asked_s, asked_src = -1;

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

static int32_t utc = -1;
int32_t ft8_rx_utc_ms(void) { return utc; }
static char gps_g[8];
void gps_grid(char *out) { memcpy(out, gps_g, sizeof gps_g); }
static struct settings set;
void settings_get(struct settings *s) { *s = set; }

#ifdef WSPR_FAKE_LIB
static int fk_left, fk_msg;
int sbx_wspr_set_message(const char *call, const char *grid, int dbm)
{
    fk_msg = call[0] && grid[0] && dbm >= 0;
    return fk_msg ? 0 : -1;
}
void sbx_wspr_set_offset_hz(int hz) { (void)hz; }
void sbx_wspr_tx_start(void) { fk_left = 162 * 8192 / 3; }
int sbx_wspr_tx_sample(int16_t mic, int16_t out[3])
{
    (void)mic;
    for (int k = 0; k < 3; k++)
        out[k] = 12288;
    return fk_left-- > 0;
}
void sbx_wspr_tx_stop(void) { fk_left = 0; }
#endif

#define WSPR_TX_EVERY_BENCHED 1         /* the repeat, locked in the build */
#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/wspr_tx.c"

#define HZ_20 14095600u

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&w, 0, sizeof w);
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    radio.hz = HZ_20;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    utc = 10000;
    gps_g[0] = 0;
    memset(&set, 0, sizeof set);
    memcpy(set.ft8_call, "K1ABC", 6);
    memcpy(set.ft8_grid, "FN42", 4);
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

static void power_and_time(void)
{
    CHECK_EQ(wspr_tx_dbm_of(1), 20);    /* 0.1 W: 1 % */
    CHECK_EQ(wspr_tx_dbm_of(2), 23);
    CHECK_EQ(wspr_tx_dbm_of(4), 23);
    CHECK_EQ(wspr_tx_dbm_of(5), 27);
    CHECK_EQ(wspr_tx_dbm_of(10), 30);   /* 1 W */
    CHECK_EQ(wspr_tx_dbm_of(50), 37);
    CHECK_EQ(wspr_tx_dbm_of(100), 40);
    CHECK_EQ(wspr_tx_dbm_of(0), 20);
    CHECK_EQ(wspr_tx_dbm_of(250), 40);
    for (int p = 1; p < 100; p++) {
        int d = wspr_tx_dbm_of(p);

        CHECK(d <= wspr_tx_dbm_of(p + 1));      /* never more for less */
        CHECK(d % 10 == 0 || d % 10 == 3 || d % 10 == 7);
    }
    CHECK_EQ(wspr_tx_wait_ms(0), WSPR_TX_KEY_MS);
    CHECK_EQ(wspr_tx_wait_ms(WSPR_TX_KEY_MS), 0);
    CHECK_EQ(wspr_tx_wait_ms(WSPR_TX_LATE_MS - 1), 0);
    CHECK_EQ(wspr_tx_wait_ms(WSPR_TX_LATE_MS), 120000 - WSPR_TX_LATE_MS + WSPR_TX_KEY_MS);
    CHECK_EQ(wspr_tx_wait_ms(60000 + WSPR_TX_KEY_MS), 60000);  /* an odd minute: never */
    CHECK_EQ(wspr_tx_wait_ms(119999), WSPR_TX_KEY_MS + 1);
    CHECK_EQ(wspr_tx_wait_ms(86280000 + 900), 0);               /* 23:58 */
    CHECK(wspr_tx_wait_ms(-1) > 0);
    /* the request fits under radio.c's cap and tx_guard's key-down */
    CHECK(WSPR_TX_ASK_S <= tx_guard_ask_max(TXG_SRC_WSPR));
    CHECK((WSPR_TX_KEY_MS + 110600 + 500) < WSPR_TX_ASK_S * 1000);
}

static void refusals(void)
{
    char t[80];

    reset();
    tx_guard_set_enabled(0);
    CHECK_EQ(wspr_tx_request(0), TXG_TX_OFF);    /* OFF first, though locked */
    CHECK_EQ(wspr_tx_status(t, sizeof t), 1);
    CHECK(has(t, "off"));
    tx_guard_set_enabled(1);
    CHECK_EQ(wspr_tx_request(0), TXG_LOCKED);    /* GEN_TX_BENCH_WSPR 0 */
    CHECK(wspr_tx_status(t, sizeof t) && has(t, "bench"));
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(wspr_tx_request(0), TXG_NO_OPERATOR);
    tx_guard_operator();
    set.ft8_call[0] = 0;
    CHECK_EQ(wspr_tx_request(0), TXG_LOCKED);    /* no call */
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);
    memcpy(set.ft8_call, "K1ABC", 6);
    utc = -1;
    tx_guard_operator();
    CHECK_EQ(wspr_tx_request(0), TXG_LOCKED);    /* no time */
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);
    CHECK_EQ(wspr_tx_busy(), 0);
    CHECK_EQ(asks, 0);
    /* LSB at the minute: not started, disarmed */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    CHECK_EQ(wspr_tx_request(0), TXG_OK);
    radio.mode = RADIO_LSB;
    utc = 120000 + WSPR_TX_KEY_MS;
    wspr_tx_poll();
    CHECK_EQ(asks, 0);
    CHECK_EQ(wspr_tx_busy(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);
    CHECK(wspr_tx_status(t, sizeof t) && has(t, "USB"));
    /* pressed again while waiting: stopped, nothing asked later */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    CHECK_EQ(wspr_tx_request(0), TXG_OK);
    CHECK_EQ(wspr_tx_busy(), 1);
    CHECK_EQ(wspr_tx_request(0), TXG_OK);
    CHECK_EQ(wspr_tx_busy(), 0);
    utc = 120000 + WSPR_TX_KEY_MS;
    wspr_tx_poll();
    CHECK_EQ(asks, 0);
}

/* #109 A4: a press that cannot send (no call, no UTC, a call WSPR
 * cannot carry, LSB, the radio busy) arms nothing and leaves the BBS's
 * AUTO and the timed beacon armed */
static void others_kept(void)
{
    static const int kinds[] = { GEN_TX_BBS, GEN_TX_TBEACON };

    for (unsigned i = 0; i < 2; i++) {
        reset();
        CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
        CHECK_EQ(gen_tx_unlock(kinds[i], 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(kinds[i]), TXG_OK);
        set.ft8_call[0] = 0;
        CHECK_EQ(wspr_tx_request(0), TXG_LOCKED);            /* no call */
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        memcpy(set.ft8_call, "K1ABC/P", 8);
        CHECK_EQ(wspr_tx_request(0), TXG_LOCKED);            /* not a plain call */
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        memcpy(set.ft8_call, "K1ABC", 6);
        utc = -1;
        CHECK_EQ(wspr_tx_request(0), TXG_LOCKED);            /* no time */
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        utc = 10000;
        radio.mode = RADIO_LSB;
        CHECK_EQ(wspr_tx_request(0), TXG_NO_MODE);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        radio.mode = RADIO_USB;
        radio_tx.on = 1;
        CHECK_EQ(wspr_tx_request(0), GEN_TX_BUSY);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        radio_tx.on = 0;
        CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);
        CHECK_EQ(wspr_tx_busy(), 0);
        CHECK_EQ(wspr_tx_request(0), TXG_OK);                /* one that can: as before */
        CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 1);
        CHECK_EQ(gen_tx_armed(kinds[i]), 0);
        wspr_tx_cancel();
        CHECK_EQ(asks, 0);
    }
}

/* one press, one transmission: asked once at the even minute; the tones */
static void one_press(void)
{
    const struct dv_mode *d;
    int16_t out[LINK_TX_PER];
    long n = 0, lo = 1000000000L, hi = -1000000000L;     /* milli-Hz */
    char t[80];

    reset();
    /* the default Max TX Power, 100 % (Bruce, 2026-12-24): 10 W, 40 dBm */
    CHECK_EQ(tx_guard_ceiling(), 100);
    CHECK_EQ(wspr_tx_dbm_of(tx_guard_ceiling()), 40);
    /* the operator's 1 %: 0.1 W, 20 dBm, as reported below */
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    memcpy(gps_g, "FN31pr", 7);           /* the GPS's grid wins, 4 characters */
    CHECK_EQ(wspr_tx_request(0), TXG_OK);
    CHECK(host_same(w.grid, "FN31"));
    CHECK_EQ(w.dbm, 20);
    CHECK(wspr_tx_status(t, sizeof t) && has(t, "K1ABC FN31 20 dBm in 110 s"));
    CHECK(has(t, "once") && has(t, "TX: stop"));        /* one press sends one: said before it goes (#234) */
    wspr_tx_poll();
    CHECK_EQ(asks, 0);                  /* not before the minute */
    utc = 120000 + WSPR_TX_KEY_MS + 3;
    wspr_tx_poll();
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_s, WSPR_TX_ASK_S);
    CHECK_EQ(asked_src, TXG_SRC_WSPR);
    CHECK_EQ(radio_tx_digital, 1);
    radio_takes(1);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);
    d = gen_tx_voc_mode();
    CHECK(d != 0);
    if (!d)
        return;
    d->tx_start();
    radio_tx_hold = 1;                  /* the voc task: sending */
    gen_tx_poll();
    while (n < 24000L * 130) {
        int r = d->tx_sample(0, out);

        for (int k = 0; k < LINK_TX_PER; k++) {
            long mhz = (long)out[k] * 4000000L / 32768;        /* milli-Hz */

            if (!r)
                break;
            lo = mhz < lo ? mhz : lo;
            hi = mhz > hi ? mhz : hi;
        }
        n += LINK_TX_PER;
        if (!r)
            break;
    }
#ifndef WSPR_FAKE_LIB
    /* 162 symbols of 8192 / 12000 s: 110.6 s; four tones 1.4648 Hz apart
     * from the offset (the lowest tone at it, or centred on it) */
    CHECK(labs(n - 2654208L) < 24000);
    CHECK(hi - lo > 3 * 1464 - 200 && hi - lo < 3 * 1465 + 200);
    CHECK(lo > (WSPR_TX_HZ_DEF - 10) * 1000L && hi < (WSPR_TX_HZ_DEF + 10) * 1000L);
    printf("WSPR: %ld samples (%.2f s), tones %.3f..%.3f Hz\n", n, n / 24000.0, lo / 1000.0, hi / 1000.0);
#else
    printf("WSPR: the stand-in transmitter (no SBX_MODES_HOST_LIB): tones not checked\n");
#endif
    radio_tx_hold = 0;                  /* the voc task: all out */
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    wspr_tx_poll();
    CHECK_EQ(wspr_tx_busy(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);     /* one press, one transmission */
    CHECK(wspr_tx_status(t, sizeof t) && has(t, "sent"));
    utc = 240000 + WSPR_TX_KEY_MS;
    wspr_tx_poll();
    gen_tx_poll();
    CHECK_EQ(asks, 1);                  /* not again by itself */

    /* a second press while sending stops it */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    CHECK_EQ(wspr_tx_request(0), TXG_OK);
    utc = WSPR_TX_KEY_MS;
    wspr_tx_poll();
    radio_takes(1);
    gen_tx_poll();
    tx_guard_operator();
    CHECK_EQ(wspr_tx_request(0), TXG_OK);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    wspr_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK_EQ(wspr_tx_busy(), 0);
    CHECK_EQ(asks, 1);
}

/* one transmission from its minute @at (UTC ms) on, ended as @how: 1 sent,
 * 2 cut; tx_guard's own clock along */
static uint32_t up_ms;
static void slot(int32_t at, int how)
{
    int n = asks;

    utc = at + WSPR_TX_KEY_MS + 5;
    wspr_tx_poll();
    CHECK_EQ(asks, n + 1);
    if (asks == n)
        return;
    CHECK_EQ(asked_src, TXG_SRC_WSPR);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_WSPR, radio.hz, radio.mode, 1), TXG_OK);
    radio_takes(1);
    gen_tx_poll();
    radio_tx_hold = 1;
    gen_tx_poll();
    if (how == 1) {
        radio_tx_hold = 0;
        gen_tx_poll();
    }
    radio_tx.on = 0;                    /* let go, or cut under it */
    radio_want_tx = -1;
    radio_tx_hold = 0;
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), how == 1 ? GEN_TX_DONE : GEN_TX_CUT);
    wspr_tx_poll();
}

static void every_ten(void)
{
    char t[80];

    /* the whole of two hours, over midnight: each 10 minutes, never between */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    utc = 85800000 + 5000;              /* 23:50:05 */
    CHECK_EQ(wspr_tx_request(10), TXG_OK);
    CHECK(wspr_tx_status(t, sizeof t) && has(t, "every 10 min") && has(t, "next in 1:5"));
    for (int k = 0; k < 13; k++) {
        int32_t at = (85920000 + k * 600000) % 86400000;

        slot(at, 1);
        CHECK_EQ(wspr_tx_busy(), 1);
        CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 1);
        for (int s = 120; s < 600; s++) {
            int n = asks;

            utc = (at + s * 1000 + 900) % 86400000;
            wspr_tx_poll();
            CHECK_EQ(asks, n);
        }
        up_ms += 600000;
        tx_guard_clock(up_ms);
    }
    CHECK_EQ(asks, 13);
    /* TX again stops it for good */
    tx_guard_operator();
    CHECK_EQ(wspr_tx_request(10), TXG_OK);
    CHECK_EQ(wspr_tx_busy(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);

    /* a cut (SWR) ends it */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    CHECK_EQ(wspr_tx_request(20), TXG_OK);
    slot(120000, 2);
    CHECK_EQ(wspr_tx_busy(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);

    /* tuned elsewhere, Transmit OFF: it ends, nothing asked */
    for (int k = 0; k < 3; k++) {
        reset();
        CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
        CHECK_EQ(wspr_tx_request(30), TXG_OK);
        slot(120000, 1);
        CHECK_EQ(wspr_tx_busy(), 1);
        if (k == 0)
            radio.hz = 7038600;
        else if (k == 1)
            radio.mode = RADIO_LSB;
        else
            tx_guard_set_enabled(0);
        utc = 120000 + 1800000 + WSPR_TX_KEY_MS + 5;
        gen_tx_poll();
        wspr_tx_poll();
        CHECK_EQ(asks, 1);
        CHECK_EQ(wspr_tx_busy(), 0);
        CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);
    }

    /* its minute missed: the next even one, then on from there */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    CHECK_EQ(wspr_tx_request(10), TXG_OK);
    slot(120000, 1);
    up_ms += 660000;
    tx_guard_clock(up_ms);
    utc = 120000 + 660000;
    wspr_tx_poll();
    CHECK_EQ(asks, 1);
    slot(840000, 1);
    utc = 840000 + 480000 + 900;
    wspr_tx_poll();
    CHECK_EQ(asks, 2);

    /* anything but 10, 20, 30: once */
    for (int k = -10; k < 70; k++) {
        reset();
        CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
        CHECK_EQ(wspr_tx_request(k), TXG_OK);
        CHECK_EQ(w.every, k == 10 || k == 20 || k == 30 ? k : 0);
        wspr_tx_cancel();
        CHECK_EQ(w.every, 0);
    }
}

/* the press checks the message itself (the gui task never calls the
 * library: no VFP there); its answer is the transmitter's own, and a call
 * WSPR does not take is refused at the press, nothing armed or asked */
static void message_check(void)
{
    static const char *const calls[] = {
        "K1ABC", "N0CALL", "W1AW", "G4ABC", "2E0ABC", "K1A", "VE3XYZ", "JA1AB", "AB1CD", "1A2B",
        "K1ABC/P", "VE3/K1ABC", "KK1ABCD", "K", "K1", "KA", "K12AB", "K1AB2", "", "K1 AB", "A12",
    };
    static const char *const grids[] = { "FN42", "AA00", "RR99", "SA00", "FN4", "FN42ab", "fn42", "F142" };
    char t[80];

    for (unsigned i = 0; i < sizeof calls / sizeof calls[0]; i++)
        for (unsigned j = 0; j < sizeof grids / sizeof grids[0]; j++) {
            int ours = wspr_tx_message_ok(calls[i], grids[j]);
#ifndef WSPR_FAKE_LIB
            int lib = sbx_wspr_set_message(calls[i], grids[j], 20) == 0;

            if (ours && !lib)           /* never one the transmitter would refuse */
                printf("wspr_tx_message_ok takes %s %s, the library does not\n", calls[i], grids[j]);
            CHECK(!ours || lib);
#endif
            (void)ours;
        }
    CHECK_EQ(wspr_tx_message_ok("K1ABC", "FN42"), 1);
    CHECK_EQ(wspr_tx_message_ok("W1AW", "FN31"), 1);
    CHECK_EQ(wspr_tx_message_ok("2E0ABC", "IO91"), 1);
    CHECK_EQ(wspr_tx_message_ok("K1ABC/P", "FN42"), 0);
    CHECK_EQ(wspr_tx_message_ok("VE3/K1ABC", "FN42"), 0);
    CHECK_EQ(wspr_tx_message_ok("K1ABC", "SA00"), 0);
    CHECK_EQ(wspr_tx_message_ok(0, "FN42"), 0);
    CHECK_EQ(wspr_tx_message_ok("K1ABC", 0), 0);

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    memcpy(set.ft8_call, "K1ABC/P", 8);
    CHECK_EQ(wspr_tx_request(0), TXG_LOCKED);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);
    CHECK_EQ(wspr_tx_busy(), 0);
    CHECK(wspr_tx_status(t, sizeof t) && has(t, "plain call"));
    utc = 120000 + WSPR_TX_KEY_MS;
    wspr_tx_poll();
    CHECK_EQ(asks, 0);
}

/* the time's source changes while a transmission is out (rtos/ontime.h: the
 * GPS, the network, the PC, or none any more): the clock steps, and nothing
 * moves: not asked again, not stopped */
static void clock_steps(void)
{
    static const int32_t step[] = { 400, -400, 1000, -1000, 7000, -7000, 60000 };
    int32_t at;

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    CHECK_EQ(wspr_tx_request(0), TXG_OK);
    for (int i = 0; i < 13000 && !asks; i++) {
        utc += 10;
        wspr_tx_poll();
    }
    CHECK_EQ(asks, 1);
    radio_takes(1);
    gen_tx_poll();
    radio_tx_hold = 1;                  /* the voc task: sending */
    gen_tx_poll();
    at = utc;
    for (unsigned i = 0; i <= sizeof step / sizeof step[0]; i++) {
        utc = i < sizeof step / sizeof step[0] ? at + step[i] : -1;
        wspr_tx_poll();
        gen_tx_poll();
        CHECK_EQ(asks, 1);
        CHECK_EQ(radio_want_tx, -1);
        CHECK_EQ(gen_tx_state(), GEN_TX_ON);
        CHECK_EQ(radio_tx.on, 1);
    }
}

int main(void)
{
    power_and_time();
    message_check();
    refusals();
    others_kept();
    one_press();
    every_ten();
    clock_steps();
    return check_done("test_wspr_tx");
}
