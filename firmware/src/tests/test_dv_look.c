/* A scan on digital voice channels (app/dv_look.c, issue #295), against each
 * decoder as the radio runs it and SCANNER's own state machine: open on the
 * mode's own signal wherever the scan comes into it, shut after it, never
 * open on noise or FM voice; a scan that goes by it leaves an empty channel
 * and stops on the one with a station, where one that goes by the squelch
 * (always open there) never leaves the first. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dv_area.h"
#include "settings.h"
#include "call_rx.h"
#include "radio.h"
#include "../app/dv_set.h"
#include "../app/scanner.c"
#include "../app/scanner_found.h"
#include "../app/dv_look.h"

struct dv_rx_seen dv_rx_seen;

void settings_get(struct settings *s)
{
    memset(s, 0, sizeof *s);
    memcpy(s->my_call, "N0CALL", 7);
}

int call_rx_post(int type, const uint8_t *p, int n)
{
    return 0;
}

int dv_sql_open(int dsql, const char *ur, const char *my, int flag1)
{
    return 1;
}

void dv_set_read(int *dsql, char my[16])
{
    *dsql = 0;
    memset(my, 0, 16);
}

static const int order[] = { RADIO_P25, RADIO_DMR, RADIO_NXDN96, RADIO_NXDN48, RADIO_YSF, RADIO_DV, RADIO_M17 };
#define N_ORDER ((int)(sizeof order / sizeof order[0]))
#define AIR_N   (LINK_RATE * 8)
#define TICK    10                      /* ms: the scans' poll */
#define TICK_N  (LINK_RATE / 1000 * TICK)

static const struct dv_mode *decoder(int mode)
{
    switch (mode) {
    case RADIO_P25:    return &dv_p25;
    case RADIO_DMR:    return &dv_dmr;
    case RADIO_NXDN96: return &dv_nxdn96;
    case RADIO_NXDN48: return &dv_nxdn48;
    case RADIO_YSF:    return &dv_ysf;
    case RADIO_M17:    return &dv_m17;
    default:           return &dv_dstar;
    }
}

static unsigned long long seed = 88172645463325252ull;

static double uni(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return ((seed >> 11) + 0.5) / 9007199254740992.0;
}

static double gauss(void)
{
    return sqrt(-2.0 * log(uni())) * cos(2.0 * M_PI * uni());
}

static int16_t disc(double hz)          /* a frequency, as the discriminator gives it */
{
    double v = hz * LINK_DISC_PER_HZ;

    return (int16_t)(v > 32767.0 ? 32767.0 : v < -32767.0 ? -32767.0 : v);
}

/* sample @n of what an analogue channel gives: @kind 0..2 noise (an empty
 * channel's 4 kHz RMS, 2.5, 1 kHz), 3 an FM voice, 4 the voice weak (a
 * hiss of 2 kHz RMS with it, as NOAA's was) */
static int16_t analog(int kind, uint32_t n)
{
    static const double sd[3] = { 4000.0, 2500.0, 1000.0 };
    double t = (double)n / LINK_RATE, env;

    if (kind < 3)
        return disc(sd[kind] * gauss());
    if (kind == 4)
        return disc((double)analog(3, n) / LINK_DISC_PER_HZ + 2000.0 * gauss());
    env = 0.5 + 0.5 * sin(2.0 * M_PI * 4.0 * t);
    return disc(3000.0 * env * (0.5 * sin(2.0 * M_PI * 220.0 * t) + 0.3 * sin(2.0 * M_PI * 660.0 * t + 1.0) +
                                0.2 * sin(2.0 * M_PI * 1800.0 * t)) +
                600.0 * sin(2.0 * M_PI * 100.0 * t) + 300.0 * gauss());
}

/* a voice of sorts for the transmitters */
static int16_t mic(int i)
{
    float t = (float)i / LINK_AUDIO_RATE;
    float env = 0.5f + 0.5f * sinf(2.0f * 3.14159265f * 3.0f * t);

    return (int16_t)(8000.0f * env * (sinf(2.0f * 3.14159265f * 300.0f * t) +
                                      0.5f * sinf(2.0f * 3.14159265f * 1100.0f * t)));
}

static int16_t air[AIR_N];
static int air_n;

/* @mode's own transmission, 6 s of it */
static void send(int mode)
{
    const struct dv_mode *m = decoder(mode);
    int i;

    air_n = 0;
    m->rx_start();                      /* the link: a new mode (the modes share their area) */
    m->tx_start();
    for (i = 0; i < LINK_AUDIO_RATE * 7 && air_n + LINK_TX_PER <= AIR_N; i++) {
        if (i == LINK_AUDIO_RATE * 6)
            m->tx_stop();
        if (!m->tx_sample(i < LINK_AUDIO_RATE * 6 ? mic(i) : 0, &air[air_n]))
            break;
        air_n += LINK_TX_PER;
    }
    for (i = 0; i < air_n; i++)
        air[i] = (int16_t)((float)air[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
}

/* 10 ms of a channel into @mode's decoder: its signal from @at on, noise before and after */
static void hear(int mode, int at)
{
    int16_t c[TICK_N];
    static uint32_t n;

    for (int i = 0; i < TICK_N; i++)
        c[i] = at + i >= 0 && at + i < air_n ? air[at + i] : analog(0, n++);
    decoder(mode)->rx_samples(c, TICK_N);
}

static int anew = 1;                    /* 0: the decoder runs on over a tune */

static int gate_of(struct dv_look *l, uint32_t now, uint32_t hz, int mode)
{
    int open = dv_look_step(l, now, hz, mode, dv_look_count(mode));

    if (l->anew && anew)                /* the voc task's part */
        decoder(mode)->rx_start();
    return open;
}

/* come to at every 0.1 s of a transmission: open within the dwell, open to
 * its end without a gap, then shut within the hold and a little */
static void opens_and_shuts(void)
{
    for (int k = 0; k < N_ORDER; k++) {
        int mode = order[k], tries = 0, missed = 0, gaps = 0, stuck = 0, slowest = 0, last = 0;

        send(mode);
        for (int off = -LINK_RATE / 2; off <= LINK_RATE * 4; off += LINK_RATE / 10) {
            struct dv_look l = { 0 };
            uint32_t now = 1000, t0 = now, opened = 0, shut = 0;
            int at = off, from = off < 0 ? -off / (LINK_RATE / 1000) : 0;
            uint32_t end = now + (uint32_t)(air_n - off) / (LINK_RATE / 1000);

            decoder(mode)->rx_start();
            for (; now < end + 2500; now += TICK, at += TICK_N) {
                int open;

                hear(mode, at);
                open = gate_of(&l, now, 145670000, mode);
                if (open && !opened)
                    opened = now;
                if (!open && opened && !shut) {
                    shut = now;
                    gaps += now < end - 200;
                }
            }
            tries++;
            if (off >= 0) {             /* on the air as we came */
                int ms = opened ? (int)(opened - t0) - DV_LOOK_FROM_MS : 99999;

                missed += ms > DV_LOOK_TRY_MS - 50;
                slowest = ms > slowest ? ms : slowest;
            } else {
                missed += !opened || opened < t0 + (uint32_t)from;
            }
            stuck += !shut || shut > end + DV_LOOK_HOLD_MS + 1000;
            if (shut && (int)(shut - end) > last)
                last = (int)(shut - end);
        }
        printf("mode %d: %d tries, slowest open %d ms after the settling, shut at most %d ms after the end\n", mode, tries,
               slowest, last);
        CHECK_EQ(missed, 0);
        CHECK_EQ(gaps, 0);
        CHECK_EQ(stuck, 0);
    }
}

/* two minutes of noise, and of FM voice, in each mode: never open */
static void shut_on_analog(void)
{
    for (int k = 0; k < N_ORDER; k++)
        for (int kind = 0; kind < 5; kind++) {
            struct dv_look l = { 0 };
            uint32_t n = 0;
            int opens = 0;

            decoder(order[k])->rx_start();
            for (uint32_t now = 0; now < 120000; now += TICK) {
                int16_t c[TICK_N];

                for (int i = 0; i < TICK_N; i++)
                    c[i] = analog(kind, n++);
                decoder(order[k])->rx_samples(c, TICK_N);
                opens += gate_of(&l, now, 145670000, order[k]);
            }
            if (opens)
                printf("mode %d, kind %d: open %d ms of 120000\n", order[k], kind, opens * TICK);
            CHECK_EQ(opens, 0);
        }
}

/* SCANNER's own machine over four channels in one digital mode, the third
 * with a 6 s transmission from 3 s on, the rest empty. @gate: the squelch
 * from dv_look, else always open, as radio.squelch_open is. What came of it: */
struct ran {
    int tunes, heard, heard_right;      /* in 20 s */
    uint32_t away;                      /* left the first channel at */
    uint32_t on, off;                   /* the reception: HEARD and ENDED */
};

static struct ran run(int mode, const char *name, int gate)
{
    static struct scanner_list l;
    static struct scanner sc;
    struct scanner_cfg cfg;
    struct scanner_rd rd;
    struct dv_look lk = { 0 };
    struct ran r = { 0 };
    char text[200];
    uint32_t hz_now = 0, first = 0;

    send(mode);
    snprintf(text, sizeof text, "145.60,%s,A,G\n145.62,%s,B,G\n145.64,%s,C,G\n145.66,%s,D,G\n", name, name, name, name);
    scanner_rd_init(&rd, &l, 0);
    scanner_rd_feed(&rd, text, (int)strlen(text));
    scanner_rd_end(&rd);
    CHECK_EQ(l.n, 4);
    scanner_cfg_default(&cfg);
    cfg.dwell_ms = dv_look_dwell(mode, cfg.dwell_ms);
    scanner_init(&sc, &l, &cfg);
    decoder(mode)->rx_start();
    scanner_start(&sc, 0);
    for (uint32_t now = 0; now < 20000; now += TICK) {
        uint32_t hz = 0;
        int m = -1, ev, open;

        hear(mode, hz_now == 145640000 ? ((int)now - 3000) * (LINK_RATE / 1000) : -TICK_N);
        open = gate_of(&lk, now, hz_now, mode);
        ev = scanner_poll(&sc, now, hz_now, gate ? open : 1, &hz, &m);
        if (ev & SCNR_EV_HEARD) {
            r.heard++;
            r.heard_right += hz_now == 145640000;
            if (!r.on)
                r.on = now;
        }
        if ((ev & SCNR_EV_ENDED) && !r.off)
            r.off = now;
        if (ev & SCNR_EV_TUNE) {
            if (first && !r.away && hz != first)
                r.away = now;
            if (!first)
                first = hz;
            hz_now = hz;
            r.tunes++;
        }
    }
    return r;
}

static void scans(void)
{
    static const char *const names[] = { "P25", "DMR", "NXDN", "NXDN-N", "YSF", "DV" };

    for (int k = 0; k < 6; k++) {       /* M17: not a mode SCANNER takes */
        struct ran old = run(order[k], names[k], 0), r = run(order[k], names[k], 1);

        printf("%s: by the squelch %d tunes in 20 s, %d of %d receptions real; by the decoder %d tunes, %d of %d, "
               "on at %u, off at %u ms\n", names[k], old.tunes, old.heard_right, old.heard, r.tunes, r.heard_right,
               r.heard, (unsigned)r.on, (unsigned)r.off);
        CHECK_EQ(old.tunes, 1);         /* the fault: on the first channel, empty, all the time */
        CHECK(r.away && r.away <= 1000);
        CHECK(r.tunes >= 12);
        CHECK_EQ(r.heard, 1);
        CHECK_EQ(r.heard_right, 1);
        CHECK(r.on >= 3000 && r.on <= 3000 + 4 * 1000);
        CHECK(r.off >= 9000 && r.off <= 9000 + DV_LOOK_HOLD_MS + SCNR_RESUME_MS + 1500);      /* DMR runs on 0.8 s */
    }
}

/* away from a station in the middle of its call (SKIP, a look at the
 * priority channel), to an empty channel of the same mode: with the decoder
 * started again it is shut; the counts alone say how long it runs on */
static void left_mid_call(void)
{
    for (int k = 0; k < N_ORDER; k++) {
        int mode = order[k], ran[2] = { 0, 0 };

        for (int fresh = 0; fresh < 2; fresh++)
            for (int cut = 2000; cut < 4000; cut += 130) {
                struct dv_look l = { 0 };
                int open = 0;

                send(mode);
                decoder(mode)->rx_start();
                for (uint32_t now = 0; now < (uint32_t)cut; now += TICK) {
                    hear(mode, (int)now * (LINK_RATE / 1000));
                    open = gate_of(&l, now, 145640000, mode);
                }
                CHECK_EQ(open, 1);
                anew = fresh;
                for (uint32_t now = (uint32_t)cut; now < (uint32_t)cut + 800; now += TICK) {
                    /* 30 ms of the station yet: the receiver moves, the samples on their way */
                    hear(mode, now < (uint32_t)cut + 30 ? (int)now * (LINK_RATE / 1000) : -TICK_N);
                    open = gate_of(&l, now, 145660000, mode);
                    if (open) {
                        ran[fresh]++;
                        break;
                    }
                }
                anew = 1;
            }
        printf("mode %d, left in mid-call, 16 times: empty channel open %d with the decoder running on, %d with it "
               "started again\n", mode, ran[0], ran[1]);
        CHECK_EQ(ran[1], 0);
    }
}

/* the logic alone: counts given by hand */
static void rules(void)
{
    struct dv_look l = { 0 };
    uint32_t t = 0xFFFFFF00u;           /* over the clock's wrap */

    CHECK_EQ(dv_look_step(&l, t, 1, RADIO_DMR, 500), 0);
    CHECK_EQ(dv_look_step(&l, t + 50, 1, RADIO_DMR, 503), 0);      /* settling: the channel before's */
    CHECK_EQ(dv_look_step(&l, t + 100, 1, RADIO_DMR, 504), 0);
    CHECK_EQ(dv_look_step(&l, t + 110, 1, RADIO_DMR, 504), 0);
    CHECK_EQ(dv_look_step(&l, t + 300, 1, RADIO_DMR, 0), 0);         /* the decoder started again */
    CHECK_EQ(dv_look_step(&l, t + 400, 1, RADIO_DMR, 1), 1);
    CHECK_EQ(dv_look_step(&l, t + 400 + DV_LOOK_HOLD_MS - 1, 1, RADIO_DMR, 1), 1);
    CHECK_EQ(dv_look_step(&l, t + 400 + DV_LOOK_HOLD_MS, 1, RADIO_DMR, 1), 0);
    CHECK_EQ(dv_look_step(&l, t + 1500, 1, RADIO_DMR, 2), 1);        /* found again, the same channel */
    CHECK_EQ(dv_look_step(&l, t + 1510, 2, RADIO_DMR, 3), 0);        /* another channel: anew */
    CHECK_EQ(dv_look_step(&l, t + 1700, 2, RADIO_DMR, 4), 0);
    CHECK_EQ(dv_look_step(&l, t + 1710, 2, RADIO_DMR, 5), 1);
    CHECK_EQ(dv_look_step(&l, t + 1720, 2, RADIO_NXDN96, 9), 0);     /* another mode: anew */
    CHECK_EQ(dv_look_step(&l, t + 1900, 2, RADIO_NXDN96, 9), 0);
    CHECK_EQ(dv_look_step(&l, t + 1910, 2, RADIO_NXDN96, 11), 0);   /* two SACCHs may be chance */
    CHECK_EQ(dv_look_step(&l, t + 1920, 2, RADIO_NXDN96, 12), 1);
    l = (struct dv_look){ 0 };          /* the decoder asked anew once a channel, before its count is taken */
    for (int ms = 0, n = 0; ms <= 400; ms += 10) {
        dv_look_step(&l, 5000 + (uint32_t)ms, ms < 200 ? 1 : 2, RADIO_DV, 0);
        n += l.anew;
        CHECK_EQ(n, (ms >= DV_LOOK_ANEW_MS) + (ms >= 200 + DV_LOOK_ANEW_MS));
        CHECK(!l.anew || !l.counting);
    }
    CHECK_EQ(dv_look_dwell(RADIO_FM, 150), 150);
    CHECK_EQ(dv_look_dwell(RADIO_LSB, 150), 150);
    CHECK_EQ(dv_look_dwell(RADIO_M17, 150), DV_LOOK_TRY_MS);
    CHECK_EQ(dv_look_dwell(RADIO_DV, 5000), 5000);      /* a list that asks for longer gets it */
}

int main(void)
{
    rules();
    opens_and_shuts();
    shut_on_analog();
    scans();
    left_mid_call();
    return check_done("test_dv_look");
}
