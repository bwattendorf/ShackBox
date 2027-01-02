/* hs_fm_out.c and FM OUT's way through hs_core.c and hs_air.c: locked unless
 * BOTH locks are open, refused in AUTO, with a shift, with AllStarLink
 * or EchoLink on, or with no call sign; the sound: silence first, the voice
 * at an even level, never over the roof, no gap left unfilled; the call sign
 * in Morse at the end, once in five minutes, and before the time asked for
 * runs out; let go only when all is sent; frames stopping end it with the
 * call sign, not without. */
#include <math.h>
#include <stdlib.h>
#include "host.h"
#include "../app/hs_core.c"
#include "../app/hs_air.c"
#include "../app/hs_fm_out.c"

static int asks, stops, keyed = -1, tx_on = 1, ask_s;
static int ask(int s, int src, uint32_t hz, int mode)
{
    CHECK_EQ(src, TXG_SRC_HOTSPOT);
    CHECK_EQ(hz, 446000000u);
    if (s > 0) {
        asks++;
        ask_s = s;
    } else {
        stops++;
    }
    return 1;
}
static int keyed_src(void) { return keyed; }
static int tx_enabled(void) { return tx_on; }
static const struct hs_air_ops ops = { ask, keyed_src, tx_enabled, 0 };

static struct hs_cfg cfg(void)
{
    struct hs_cfg c = { 0 };

    c.on = c.rf_tx = c.xcode = c.tx_unlocked = c.fm_unlocked = 1;
    c.net = HSN_DMR;
    c.rf_modes = HSM_ALL | HSM_BIT(HSM_FM);
    c.rf_tx_mode = HSM_FM;
    return c;
}

static struct hs_air_radio rd = { HSM_FM, 5, 446000000u, 0, 0, 0, 0, 0, CHAN_L_FREE };
static struct hs_air_me me = { "W1BAW", 1, 446000000u, 120, 0 };
static struct hs_floor fl;
static struct hs_air a;
static struct hs_fmo o;
static char mem[64];

static void *take(int from, int to)
{
    CHECK_EQ(from, HSC_AMBE2);
    CHECK_EQ(to, HSC_PCM);
    return mem;
}

/* a "decoder": the frame's first byte is the voice's level, 300 Hz x 3 */
static int phase;
static int xc(struct hs_air *x, const uint8_t *in, int n, uint8_t *out)
{
    int16_t p[160];

    if (!in)
        return 0;
    for (int i = 0; i < 160; i++)
        p[i] = (int16_t)(in[0] * 100 * sin(2 * M_PI * 900 * phase++ / 8000));
    memcpy(out, p, sizeof p);
    return sizeof p;
}

static int begin(struct hs_cfg *c, uint32_t now)
{
    struct hs_air_call k = { "N0CALL", "", 3100001, 3100, 0 };

    return hs_air_begin(&a, c, &rd, &me, &fl, &k, &ops, now);
}

static void fresh(void)
{
    hs_air_init(&a);
    a.xc = xc;
    a.xc_take = take;
    hs_floor_init(&fl, 1000);
    keyed = -1;
}

static void test_locks(void)
{
    struct hs_cfg c = cfg();

    CHECK_EQ(HS_FM_OUT_BENCHED, 1);             /* open since its bench, 2026-12-30 */
    CHECK_EQ(hotspot_fm_unlocked(), HS_FM_OUT_BENCHED);
    CHECK_EQ(hotspot_fm_unlock(0, 0), 0);
    CHECK_EQ(hotspot_fm_unlock(1, 0), -1);
    CHECK_EQ(hotspot_fm_unlock(1, 2), -1);
    CHECK_EQ(hotspot_fm_unlocked(), 0);
    CHECK_EQ(hotspot_fm_unlock(1, 1), 0);
    CHECK_EQ(hotspot_fm_unlocked(), 1);
    CHECK_EQ(hotspot_fm_unlock(0, 0), 0);
    CHECK_EQ(hotspot_fm_unlocked(), 0);
    CHECK_EQ(hs_route_net(&c).why, HSW_OK);
    CHECK_EQ(hs_route_net(&c).how, HSR_TRANSCODE);
    for (int v = 0; v < 256; v++)
        if (v != 1) {
            c = cfg(), c.fm_unlocked = (uint8_t)v;
            CHECK_EQ(hs_route_net(&c).why, HSW_TX_LOCKED);
            c = cfg(), c.tx_unlocked = (uint8_t)v;
            CHECK_EQ(hs_route_net(&c).why, HSW_TX_LOCKED);
        }
    c = cfg(), c.rf_auto = 1;
    CHECK_EQ(hs_route_net(&c).why, HSW_BAD_MODE);
    c = cfg(), c.rf_modes = HSM_ALL;
    CHECK_EQ(hs_route_net(&c).why, HSW_MODE_OFF);
    c = cfg(), c.xcode = 0;
    CHECK_EQ(hs_route_net(&c).why, HSW_CODEC);
    c = cfg(), c.rf_tx = 0;
    CHECK_EQ(hs_route_net(&c).why, HSW_RF_TX_OFF);
    c = cfg(), c.fm_unlocked = 0, c.rf_tx_mode = HSM_DMR;       /* the DV modes do not need FM's lock */
    CHECK_EQ(hs_route_net(&c).why, HSW_OK);
}

static void test_refused(void)
{
    struct hs_cfg c = cfg();
    int was;

    fresh();
    was = asks;
    c.fm_unlocked = 0;
    CHECK_EQ(begin(&c, 0), HSA_ROUTE);
    c = cfg();
    tx_on = 0;
    CHECK_EQ(begin(&c, 0), HSA_TX_OFF);
    tx_on = 1;
    me.lacks = HSM_BIT(HSM_FM);
    CHECK_EQ(begin(&c, 0), HSA_NO_ID);
    CHECK_STR(hs_air_said(&a, ""), "no MY CALL (SET > My Station)");
    me.lacks = 0;
    rd.mode = -1;
    CHECK_EQ(begin(&c, 0), HSA_RADIO_MODE);
    rd.mode = HSM_FM;
    rd.duplex = 1;
    CHECK_EQ(begin(&c, 0), HSA_DUPLEX);
    rd.duplex = 0;
    rd.voip = 1;
    CHECK_EQ(begin(&c, 0), HSA_VOIP);
    rd.voip = 0;
    rd.rf_busy = 1;
    CHECK_EQ(begin(&c, 0), HSA_RF_BUSY);
    rd.rf_busy = 0;
    CHECK_EQ(asks, was);
}

/* the sound line, played at 48 kHz against the test's clock */
static int16_t snd[48000 * 125];
static int sent, played, put_no, put_wait;
static int ahead(void) { return (sent - played) / 48; }
static int put(const int16_t *s, int n)
{
    if (put_no)
        return -1;
    if (put_wait > 0) {
        put_wait--;
        return 0;
    }
    memcpy(snd + sent, s, (size_t)n * 2);
    sent += n;
    return n;
}

/* a call of @voice_ms at @level, its end told or not; the ms it was on */
static int run(uint32_t t0, int voice_ms, int level, int end, int gap_at)
{
    struct hs_cfg c = cfg();
    uint8_t f[HS_AIR_FRAME] = { 0 };
    int on = 0;

    sent = played = 0;
    memset(snd, 0, sizeof snd);
    CHECK_EQ(begin(&c, t0), HSA_OK);
    f[0] = (uint8_t)level;
    for (int t = 0; t < 130000; t += 10) {
        uint32_t now = t0 + (uint32_t)t;

        if (t == 100)
            keyed = TXG_SRC_HOTSPOT;
        if (t < voice_ms && t % 20 == 0 && !(gap_at && t >= gap_at && t < gap_at + 600))
            hs_air_frame(&a, f, &fl, now);
        if (end && t == voice_ms)
            hs_air_end(&a);
        hs_air_poll(&a, &c, &rd, &me, &fl, &ops, now);
        if (a.state == HSA_ENDING)
            keyed = -1;
        if (a.state == HSA_ON) {
            on += 10;
            if (played < sent)
                played += played + 480 > sent ? sent - played : 480;
            hs_fmo_run(&o, &a, me.call, ask_s, now, ahead, put);
        }
        if (a.state == HSA_IDLE)
            break;
    }
    CHECK_EQ(a.state, HSA_IDLE);
    keyed = -1;
    return on;
}

static double level_at(int from, int n, double hz)
{
    double c = 0, s = 0;

    for (int i = 0; i < n; i++) {
        c += snd[from + i] * cos(2 * M_PI * hz * i / 48000);
        s += snd[from + i] * sin(2 * M_PI * hz * i / 48000);
    }
    return 2 * hypot(c, s) / n;
}

/* the Morse in the sound from sample @at, read as dits and dahs */
static void read_morse(int at, int end, char *out, int size)
{
    int run_n = 0, was = 0, n = 0;
    char el[8] = "";
    int e = 0;

    for (int i = at; i + 480 <= end && n < size - 1; i += 480) {
        int on = level_at(i, 480, 800) > 4000;

        if (on == was) {
            run_n++;
            if (!on && run_n == 14 && e) {      /* 2+ dits of silence: a letter */
                char c;

                el[e] = 0;
                for (c = '0'; c <= 'Z'; c++)
                    if (!strcmp(hs_fmo_morse(c), el))
                        break;
                out[n++] = c <= 'Z' ? c : '?';
                e = 0;
            }
            continue;
        }
        if (was && e < 7)
            el[e++] = run_n > 12 ? '-' : '.';
        was = on;
        run_n = 1;
    }
    out[n] = 0;
}

static void test_call(void)
{
    char t[16];
    int on, pk = 0;

    fresh();
    hs_fmo_init(&o);
    on = run(1000, 3000, 100, 1, 0);
    CHECK_EQ(a.why, HSA_SENT);
    CHECK_EQ(o.ids, 1);
    CHECK(level_at(0, 48000 / 10, 900) < 50);               /* silence first */
    for (int i = 0; i < sent; i++)
        pk = abs(snd[i]) > pk ? abs(snd[i]) : pk;
    CHECK(pk > 18000 && pk <= 30000);
    CHECK(fabs(level_at(48000 * 2, 48000, 900) - 22000) < 2500);    /* 10000 in: brought up */
    CHECK(level_at(48000 * 2, 48000, 7100) < 30);           /* no image of it */
    read_morse(48000 * 33 / 10, sent, t, sizeof t);
    CHECK_STR(t, "W1BAW");
    CHECK(on > 6500 && on < 8500);
    CHECK_EQ(played, sent);                                 /* let go only when all was out */
}

static void test_id_times(void)
{
    fresh();
    hs_fmo_init(&o);
    run(1000, 1000, 80, 1, 0);
    CHECK_EQ(o.ids, 1);
    run(60000, 1000, 80, 1, 0);                             /* a minute later: none */
    CHECK_EQ(o.ids, 1);
    CHECK_EQ(a.why, HSA_SENT);
    run(320000, 1000, 80, 1, 0);                            /* five minutes on: again */
    CHECK_EQ(o.ids, 2);
}

/* a talker who does not stop: the voice cut in time, the call sign whole,
 * all inside the time asked for */
static void test_long(void)
{
    char t[16];
    int on;

    fresh();
    hs_fmo_init(&o);
    on = run(1000, 125000, 80, 1, 0);
    CHECK_EQ(ask_s, HS_AIR_ASK_MAX_S);
    CHECK_EQ(o.cut_long, 1);
    CHECK(on < HS_AIR_ASK_MAX_S * 1000 - 3000);
    CHECK_EQ(a.why, HSA_SENT);
    read_morse(48000 * (HS_AIR_ASK_MAX_S - HS_FMO_END_S), sent, t, sizeof t);
    CHECK_STR(t, "W1BAW");
}

/* the network goes quiet without a word: the call sign still goes out */
static void test_lost(void)
{
    char t[16];

    fresh();
    hs_fmo_init(&o);
    run(1000, 2000, 80, 0, 0);
    CHECK_EQ(a.why, HSA_SENT);
    CHECK_EQ(o.ids, 1);
    read_morse(48000 * 3, sent, t, sizeof t);
    CHECK_STR(t, "W1BAW");
    hs_fmo_init(&o);
    fresh();
    run(1000, 3000, 80, 1, 1000);                           /* a hole in it: silence, and on */
    CHECK(o.gaps > 3);
    CHECK_EQ(a.why, HSA_SENT);
}

/* the lock shut, the sound line taken, AllStarLink on in the middle: off */
static void test_line_late(void)
{
    char t[16];

    fresh();
    hs_fmo_init(&o);
    put_wait = 6;                       /* the sound line runs only 60 ms on [HW 2026-12-30]: nothing lost */
    run(1000, 2000, 80, 1, 0);
    CHECK_EQ(a.why, HSA_SENT);
    CHECK_EQ(o.holds, 1);
    CHECK_EQ(o.ids, 1);
    CHECK(o.frames > 90);
    read_morse(48000 * 23 / 10, sent, t, sizeof t);
    CHECK_STR(t, "W1BAW");
    fresh();
    hs_fmo_init(&o);
    put_wait = 100000;                  /* it never runs: let go within a second, no bare carrier */
    CHECK(run(1000, 5000, 80, 1, 0) < 1000);
    CHECK_EQ(o.frames, 0);
    put_wait = 0;
}

static void test_stops(void)
{
    for (int k = 0; k < 4; k++) {
        struct hs_cfg c = cfg();
        uint8_t f[HS_AIR_FRAME] = { 90 };

        fresh();
        hs_fmo_init(&o);
        sent = played = 0;
        CHECK_EQ(begin(&c, 0), HSA_OK);
        keyed = TXG_SRC_HOTSPOT;
        hs_air_frame(&a, f, &fl, 10);
        hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 10);
        CHECK_EQ(a.state, HSA_ON);
        put_no = k == 1;
        hs_fmo_run(&o, &a, me.call, 115, 10, ahead, put);
        put_no = 0;
        if (k == 0)
            c.fm_unlocked = 0;
        else if (k == 2)
            rd.voip = 1;
        else if (k == 3)
            tx_on = 0;
        stops = 0;
        hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 20);
        CHECK_EQ(a.state, HSA_ENDING);
        CHECK_EQ(stops, 1);
        rd.voip = 0;
        tx_on = 1;
        keyed = -1;
        hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 30);
        CHECK_EQ(a.state, HSA_IDLE);
    }
}

/* quiet voices up by 4 at most, loud ones never clipped hard, pauses not pumped */
static void test_level(void)
{
    fresh();
    hs_fmo_init(&o);
    run(1000, 3000, 20, 1, 0);
    CHECK(fabs(level_at(48000 * 2, 48000, 900) - 8000) < 900);
    fresh();
    hs_fmo_init(&o);
    run(1000, 3000, 250, 1, 0);
    CHECK(fabs(level_at(48000 * 2, 48000, 900) - 22000) < 1200);
    fresh();
    hs_fmo_init(&o);
    run(1000, 3000, 3, 1, 0);
    CHECK(level_at(48000 * 2, 48000, 900) < 400);
}

int main(void)
{
    test_locks();
    test_refused();
    test_call();
    test_id_times();
    test_long();
    test_lost();
    test_line_late();
    test_stops();
    test_level();
    return check_done("test_hs_fm_out");
}
