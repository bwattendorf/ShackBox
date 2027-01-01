/* dtmf_tx: DTMF send (app/dtmf_tx.c) on the shared path's FREQ carrier
 * (app/gen_tx.c), FM only, on the PC: every refusal (Transmit OFF first,
 * the code's own checks, the bench lock, no touch, the radio mode, the
 * band plan, something else on the air) with nothing asked; one SEND =
 * one code (asked once, DTMF_TX_ASK_S, TXG_SRC_DTMF; disarmed after); the
 * page closing and Transmit OFF stop it. The voc task played by the test:
 * the frequency samples it gives are the deviation, so each digit's burst
 * is read back with Goertzel filters: its two ITU-T Q.23 tones and no
 * other DTMF tone, the deviation and the twist as designed, the timing
 * (lead, tone, pause, tail), smooth edges, a CTCSS tone under it all, and
 * the slowest 24-digit code inside what radio.c is asked for. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"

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

void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    radio_want_tx = seconds;
}

/* the ARM's sound: never used by DTMF (FREQ), refused as the firmware is built */
int radio_tx_audio_source(int src) { (void)src; return -1; }
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; (void)n; return -1; }
int play_ahead_ms(void) { return 0; }

#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/dtmf_tx.c"

#define HZ_2M 146520000u                /* 2 m FM */
#define DEV_HZ(q) ((double)(q) * 4000.0 / 32768.0)

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&t, 0, sizeof t);
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    radio.hz = HZ_2M;
    radio.mode = RADIO_FM;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

static void unlock_dtmf(void)
{
    CHECK_EQ(gen_tx_unlock(GEN_TX_DTMF, 1, 1), 0);
    tx_guard_operator();                /* SEND: a touch just now */
}

static void nothing_left(void)
{
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_want_tx, -1);
    CHECK(!gen_tx_armed(GEN_TX_DTMF));
    CHECK(!dtmf_tx_on_air());
    CHECK(gen_tx_now() == 0);
    CHECK_EQ(radio_tx_digital, 0);
}

static void tones_table(void)
{
    int r, c;

    CHECK(dtmf_tx_pair('1', &r, &c) && r == 697 && c == 1209);
    CHECK(dtmf_tx_pair('5', &r, &c) && r == 770 && c == 1336);
    CHECK(dtmf_tx_pair('9', &r, &c) && r == 852 && c == 1477);
    CHECK(dtmf_tx_pair('D', &r, &c) && r == 941 && c == 1633);
    CHECK(dtmf_tx_pair('*', &r, &c) && r == 941 && c == 1209);
    CHECK(dtmf_tx_pair('#', &r, &c) && r == 941 && c == 1477);
    CHECK(dtmf_tx_pair('0', &r, &c) && r == 941 && c == 1336);
    CHECK(dtmf_tx_pair('A', &r, &c) && r == 697 && c == 1633);
    CHECK(!dtmf_tx_pair('E', &r, &c));
    CHECK(!dtmf_tx_pair('a', &r, &c));
    CHECK(!dtmf_tx_pair(0, &r, &c));
    CHECK(!dtmf_tx_pair(' ', &r, &c));
}

/* #109 A4: a send the radio cannot make (not ready, out of the band
 * plan) is refused before arming, so the BBS's AUTO and the timed APRS
 * beacon stay armed */
static void others_kept(void)
{
    static const int kinds[] = { GEN_TX_BBS, GEN_TX_TBEACON };

    for (unsigned i = 0; i < 2; i++) {
        reset();
        CHECK_EQ(gen_tx_unlock(GEN_TX_DTMF, 1, 1), 0);
        CHECK_EQ(gen_tx_unlock(kinds[i], 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(kinds[i]), TXG_OK);
        dsp_from_sd = 0;
        CHECK_EQ(dtmf_tx_send("123", 100, 0, HZ_2M, RADIO_FM), GEN_TX_NOT_READY);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        dsp_from_sd = 1;
        CHECK_EQ(dtmf_tx_send("123", 100, 0, 150000000u, RADIO_FM), TXG_OUT_OF_BAND);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        CHECK_EQ(gen_tx_armed(GEN_TX_DTMF), 0);
        CHECK_EQ(asks, 0);
    }
}

static void refusals(void)
{
    char long_code[DTMF_TX_CODE + 1];

    /* Transmit OFF: first, even before the code's own checks */
    reset();
    unlock_dtmf();
    tx_guard_set_enabled(0);
    CHECK_EQ(dtmf_tx_send("", 0, 0, HZ_2M, RADIO_FM), TXG_TX_OFF);
    CHECK_EQ(dtmf_tx_send("123", 100, 0, HZ_2M, RADIO_FM), TXG_TX_OFF);
    nothing_left();

    /* the code, the speed and the tone */
    reset();
    unlock_dtmf();
    memset(long_code, '1', sizeof long_code);
    long_code[DTMF_TX_CODE] = 0;
    CHECK_EQ(dtmf_tx_send("", 100, 0, HZ_2M, RADIO_FM), TXG_LOCKED);
    CHECK_EQ(dtmf_tx_send(0, 100, 0, HZ_2M, RADIO_FM), TXG_LOCKED);
    CHECK_EQ(dtmf_tx_send(long_code, 100, 0, HZ_2M, RADIO_FM), TXG_LOCKED);
    CHECK_EQ(dtmf_tx_send("12E", 100, 0, HZ_2M, RADIO_FM), TXG_LOCKED);
    CHECK_EQ(dtmf_tx_send("12 3", 100, 0, HZ_2M, RADIO_FM), TXG_LOCKED);
    CHECK_EQ(dtmf_tx_send("123", DTMF_TX_SPEED_MIN - 1, 0, HZ_2M, RADIO_FM), TXG_LOCKED);
    CHECK_EQ(dtmf_tx_send("123", DTMF_TX_SPEED_MAX + 1, 0, HZ_2M, RADIO_FM), TXG_LOCKED);
    CHECK_EQ(dtmf_tx_send("123", 100, DTMF_TX_CTCSS_MIN - 1, HZ_2M, RADIO_FM), TXG_LOCKED);
    CHECK_EQ(dtmf_tx_send("123", 100, DTMF_TX_CTCSS_MAX + 1, HZ_2M, RADIO_FM), TXG_LOCKED);
    nothing_left();

    /* the bench lock (GEN_TX_BENCH_DTMF 0): nothing until unlocked */
    reset();
    CHECK_EQ(GEN_TX_BENCH_DTMF, 0);
    CHECK(dtmf_tx_locked());
    CHECK_EQ(dtmf_tx_send("123", 100, 0, HZ_2M, RADIO_FM), TXG_LOCKED);
    nothing_left();

    /* no touch on the panel just now */
    reset();
    unlock_dtmf();
    tx_guard_clock(GEN_TX_PRESS_MS + 1000);
    CHECK_EQ(dtmf_tx_send("123", 100, 0, HZ_2M, RADIO_FM), TXG_NO_OPERATOR);
    nothing_left();

    /* FM only */
    reset();
    unlock_dtmf();
    CHECK_EQ(dtmf_tx_send("123", 100, 0, 14200000u, RADIO_USB), TXG_NO_MODE);
    CHECK_EQ(dtmf_tx_send("123", 100, 0, 14200000u, RADIO_LSB), TXG_NO_MODE);
    CHECK_EQ(dtmf_tx_send("123", 100, 0, HZ_2M, RADIO_AM), TXG_NO_MODE);
    nothing_left();

    /* outside the band plan: 150 MHz */
    reset();
    unlock_dtmf();
    CHECK_EQ(dtmf_tx_send("123", 100, 0, 150000000u, RADIO_FM), TXG_OUT_OF_BAND);
    nothing_left();

    /* something else on the air */
    reset();
    unlock_dtmf();
    radio_tx.on = 1;
    CHECK_EQ(dtmf_tx_send("123", 100, 0, HZ_2M, RADIO_FM), TXG_LOCKED);
    nothing_left();
}

/* The voc task's part, as voc_cmd.c runs it, for one SEND: the frequency
 * samples into @buf (at most @max), how many */
#define MAX_S (LINK_RATE * 30L)
static int16_t fq[MAX_S];

static long run_out(const char *code, int speed, int ctcss)
{
    const struct dv_mode *m;
    int16_t out[LINK_TX_PER];
    long n = 0;

    reset();
    unlock_dtmf();
    CHECK_EQ(dtmf_tx_send(code, speed, ctcss, HZ_2M, RADIO_FM), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_s, DTMF_TX_ASK_S);
    CHECK_EQ(asked_src, TXG_SRC_DTMF);
    CHECK_EQ(radio_tx_digital, 1);
    CHECK(dtmf_tx_on_air());
    /* a second SEND while it sends: refused, the first goes on */
    CHECK_EQ(dtmf_tx_send("1", speed, ctcss, HZ_2M, RADIO_FM), TXG_LOCKED);
    CHECK_EQ(asks, 1);
    radio_takes(1);                     /* keyed */
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);
    m = gen_tx_voc_mode();
    CHECK(m != 0);
    if (!m)
        return 0;
    radio_tx_hold = 1;                  /* the voc task holds it while it sends */
    m->tx_start();
    host_rtos_ticks += 10;
    gen_tx_poll();                      /* the radio task sees it held */
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);
    for (;;) {
        int r = m->tx_sample(0, out);

        for (int k = 0; k < LINK_TX_PER; k++)
            if (n < MAX_S)
                fq[n++] = out[k];
        if (!r || n >= MAX_S)
            break;
    }
    radio_tx_hold = 0;                  /* all out: let go */
    host_rtos_ticks += 10;
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    dtmf_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK(!dtmf_tx_on_air());
    CHECK(!gen_tx_armed(GEN_TX_DTMF));  /* one SEND, one code */
    CHECK_EQ(radio_tx_digital, 0);
    for (int i = 0; i < 300; i++) {     /* nothing more by itself */
        host_rtos_ticks += 10;
        gen_tx_poll();
        dtmf_tx_poll();
    }
    CHECK_EQ(asks, 1);
    return n;
}

/* the amplitude (Hz of deviation) of @hz in fq[a..b), Goertzel through a
 * Hann window (so a tone 70 Hz away does not leak in) */
static double level_at(long a, long b, double hz)
{
    double w = 2 * M_PI * hz / LINK_RATE, c = 2 * cos(w), s1 = 0, s2 = 0, sum = 0;

    for (long i = a; i < b; i++) {
        double h = 0.5 - 0.5 * cos(2 * M_PI * (double)(i - a) / (double)(b - a - 1)), s0;

        s0 = h * DEV_HZ(fq[i]) + c * s1 - s2;
        sum += h;
        s2 = s1;
        s1 = s0;
    }
    return sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / sum * 2;
}

static const double all_hz[8] = { 697, 770, 852, 941, 1209, 1336, 1477, 1633 };

static void digits(void)
{
    const char *code = "159D*0#A";
    int speed = 100, n = (int)strlen(code);
    long lead = DTMF_TX_LEAD_MS * PER_MS, per = 2L * speed * PER_MS, tone = speed * PER_MS;
    long len = run_out(code, speed, 0), want = lead + n * per + DTMF_TX_TAIL_MS * PER_MS;
    double peak = 0, step = 0, worst_twist = 0, worst_other = 0;

    printf("DTMF %s at %d ms: %ld samples (%.3f s; %.3f s planned)\n", code, speed, len,
           len / (double)LINK_RATE, want / (double)LINK_RATE);
    CHECK(len >= want && len <= want + LINK_TX_PER);
    for (long i = 0; i < lead; i++)
        if (fq[i]) {
            CHECK_EQ(fq[i], 0);         /* the lead: the carrier alone (no CTCSS asked) */
            break;
        }
    for (int d = 0; d < n; d++) {
        long a = lead + d * per, b = a + tone;
        int rh, ch;
        double lr, lc;

        dtmf_tx_pair(code[d], &rh, &ch);
        /* the burst's middle (the ramps left out): its two tones */
        lr = level_at(a + RAMP, b - RAMP, rh);
        lc = level_at(a + RAMP, b - RAMP, ch);
        for (int k = 0; k < 8; k++)
            if (all_hz[k] != rh && all_hz[k] != ch) {
                double o = level_at(a + RAMP, b - RAMP, all_hz[k]) / (lr < lc ? lr : lc);

                if (o > worst_other)
                    worst_other = o;
            }
        /* each tone's deviation in proportion to its frequency, the column 2 dB up */
        {
            double want_ratio = (double)ch / rh * pow(10, DTMF_TX_TWIST_DB / 20.0), e = lc / lr / want_ratio;

            if (fabs(e - 1) > worst_twist)
                worst_twist = fabs(e - 1);
        }
        CHECK(fabs(lr + lc - DTMF_TX_DEV_HZ) < DTMF_TX_DEV_HZ * 0.03);
        /* the pause: nothing */
        for (long i = b; i < a + per; i++)
            if (fq[i]) {
                CHECK_EQ(fq[i], 0);
                break;
            }
        /* the edges: the burst starts and ends near zero */
        CHECK(fabs(DEV_HZ(fq[a])) < 30);
        CHECK(fabs(DEV_HZ(fq[b - 1])) < 30);
    }
    for (long i = 0; i < len; i++) {
        if (fabs(DEV_HZ(fq[i])) > peak)
            peak = fabs(DEV_HZ(fq[i]));
        if (i && fabs(DEV_HZ(fq[i]) - DEV_HZ(fq[i - 1])) > step)
            step = fabs(DEV_HZ(fq[i]) - DEV_HZ(fq[i - 1]));
    }
    printf("DTMF: peak deviation %.0f Hz, largest step %.0f Hz a sample, twist off by %.1f %%, "
           "other DTMF tones %.1f dB down\n", peak, step, worst_twist * 100, 20 * log10(worst_other));
    CHECK(peak <= DTMF_TX_DEV_HZ + 10);
    CHECK(peak >= DTMF_TX_DEV_HZ * 0.9);
    /* no step: at most a full-deviation 1633 Hz sine's slope */
    CHECK(step <= 2 * M_PI * 1633.0 / LINK_RATE * DTMF_TX_DEV_HZ);
    CHECK(worst_twist < 0.03);
    CHECK(worst_other < 0.03);          /* 30 dB down */
    for (long i = len - DTMF_TX_TAIL_MS * PER_MS; i < len; i++)
        if (fq[i]) {
            CHECK_EQ(fq[i], 0);         /* the tail */
            break;
        }
}

/* a CTCSS tone under it all: the lead, the bursts, the pauses, the tail */
static void ctcss_tone(void)
{
    long lead = DTMF_TX_LEAD_MS * PER_MS;
    long len = run_out("12", 200, 1000);
    double l_lead = level_at(0, lead, 100.0), l_all = level_at(0, len, 100.0), peak = 0;

    for (long i = 0; i < len; i++)
        if (fabs(DEV_HZ(fq[i])) > peak)
            peak = fabs(DEV_HZ(fq[i]));
    printf("DTMF with CTCSS 100.0 Hz: %.0f Hz in the lead, %.0f Hz overall, peak %.0f Hz\n", l_lead, l_all, peak);
    CHECK(fabs(l_lead - DTMF_TX_CTCSS_DEV_HZ) < DTMF_TX_CTCSS_DEV_HZ * 0.03);
    CHECK(fabs(l_all - DTMF_TX_CTCSS_DEV_HZ) < DTMF_TX_CTCSS_DEV_HZ * 0.05);
    CHECK(peak <= DTMF_TX_DEV_HZ + DTMF_TX_CTCSS_DEV_HZ + 10);
    CHECK(fq[0] == 0);                  /* from zero: no step at key-up */
}

/* the slowest, longest code: inside what radio.c is asked for, with room */
static void longest(void)
{
    char code[DTMF_TX_CODE];
    long len;

    memset(code, '#', DTMF_TX_CODE - 1);
    code[DTMF_TX_CODE - 1] = 0;
    len = run_out(code, DTMF_TX_SPEED_MAX, DTMF_TX_CTCSS_MAX);
    printf("DTMF: 24 digits at %d ms: %.2f s\n", DTMF_TX_SPEED_MAX, len / (double)LINK_RATE);
    CHECK(len < LINK_RATE * (DTMF_TX_ASK_S - 1L));
}

/* the page closed while it sends; Transmit OFF while it sends */
static void stopped(void)
{
    reset();
    unlock_dtmf();
    CHECK_EQ(dtmf_tx_send("123", 100, 0, HZ_2M, RADIO_FM), TXG_OK);
    radio_takes(1);
    host_rtos_ticks += 10;
    gen_tx_poll();
    dtmf_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    dtmf_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK(!dtmf_tx_on_air());
    CHECK_EQ(radio_tx_digital, 0);
    CHECK_EQ(asks, 1);

    reset();
    unlock_dtmf();
    CHECK_EQ(dtmf_tx_send("123", 100, 0, HZ_2M, RADIO_FM), TXG_OK);
    radio_takes(1);
    tx_guard_set_enabled(0);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    dtmf_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK(!dtmf_tx_on_air());
}

int main(void)
{
    tones_table();
    refusals();
    others_kept();
    digits();
    ctcss_tone();
    longest();
    stopped();
    return check_done("test_dtmf_tx");
}
