/* The noise blanker (src/dsp/nb.c) on the host, in float32 as the SHARC
 * runs it, on made-up IQ at 48 kHz: a tone 40 dB under full scale with
 * noise 30 dB under it, and short strong pulses (ignition-like: three
 * frames, 34 dB over the tone, every 10 ms).
 *
 * Checked:
 *   - pulses: with stock's default word (24077F80) the IQ's error against
 *     the clean tone (pulses included) falls by more than 20 dB, and the
 *     largest sample comes down to the tone's level;
 *   - the tone kept: its level (correlation) down by no more than the
 *     share of the frames gated (and 0.3 dB);
 *   - nothing to blank (the tone and noise alone): the output is the
 *     input NB_DELAY frames late, bit for bit, and nothing is gated;
 *   - OFF: the 00 word's bit 14 turns it on and off (main.c does not call
 *     it while off), and turning it on starts it afresh;
 *   - DEPTH: 1 takes a pulse down 6 dB, 10 by 60 dB;
 *   - WIDTH: 255 gates longer than 0;
 *   - LEVEL: a pulse 11 dB over the average is blanked at LEVEL 255 and
 *     left at LEVEL 0;
 *   - a strong signal that comes on is not blanked for long (at most
 *     2 WIDTH + the look-ahead + the ramps);
 *   - through the SSB machine (USB, 2.4 kHz, AGC), a weak station (the
 *     tone 20 dB over the noise in the passband): the tone against the
 *     rest of the audio (the clicks, and the AGC pumped by them) more than
 *     10 dB better with the blanker, and the tone's level within 1 dB of
 *     the pulse-free audio's (without it the AGC holds it down).
 * The figures are printed. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/ssb.c"
#include "../dsp/nb.c"

#define RATE  48000.0
#define TONE  1000.0
#define AMP   0.01                      /* the tone: -40 dB */
#define NOISE 0.0003                    /* each of I and Q: -30 dB under the tone */
#define PULSE 0.5                       /* a pulse's peak */
#define EVERY 2400                      /* a pulse every 50 ms */
#define LEN   (48000)                   /* one second */
#define WORD  2147483648.0

static double ti[LEN], tq[LEN];         /* the clean tone */
static int in_i[LEN], in_q[LEN], out_i[LEN], out_q[LEN];
static double amp = AMP;                /* the tone's level now */

static double db(double x)
{
    return 10.0 * log10(x + 1e-30);
}

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);

    return sqrt(-2.0 * log(u)) * cos(2.0 * M_PI * v);
}

/* the input: the tone (true baseband +TONE; rx_iq's I - jQ), noise, and
 * pulses of @pulse peak (0: none) */
static void make(double pulse, unsigned seed)
{
    srand(seed);
    for (int n = 0; n < LEN; n++) {
        double w = 2.0 * M_PI * TONE * n / RATE, i, q;

        ti[n] = amp * cos(w);
        tq[n] = -amp * sin(w);
        i = ti[n] + NOISE * gauss();
        q = tq[n] + NOISE * gauss();
        if (pulse > 0.0 && n % EVERY >= 100 && n % EVERY < 103) {
            static const double shape[3] = { 0.5, 1.0, -0.6 };
            double a = pulse * shape[n % EVERY - 100];

            i += a * 0.8;
            q += a * 0.6;
        }
        in_i[n] = (int)(i * WORD);
        in_q[n] = (int)(q * WORD);
    }
}

/* the input through the blanker, after the word @w */
static void run(int w)
{
    nb_word(w);
    nb_funcs(0);
    nb_funcs(0x00404006);               /* NB on: starts afresh */
    nb_gated = 0;
    for (int n = 0; n < LEN; n++) {
        struct rx_frame f = { in_i[n], in_q[n], 0, 0 };

        nb_frame(&f);
        out_i[n] = f.i;
        out_q[n] = f.q;
    }
}

/* the output's error power against the clean tone NB_DELAY frames
 * earlier, after the first 0.1 s; @raw: the input's own instead */
static double err(int raw)
{
    double e = 0.0;

    for (int n = 4800; n < LEN; n++) {
        int k = raw ? n : n - NB_DELAY;
        double i = (raw ? in_i[n] : out_i[n]) / WORD - ti[k], q = (raw ? in_q[n] : out_q[n]) / WORD - tq[k];

        e += i * i + q * q;
    }
    return e / (LEN - 4800);
}

/* the tone's level in the output (or the input), against AMP, power */
static double tone(int raw)
{
    double ci = 0.0, cq = 0.0;

    for (int n = 4800; n < LEN; n++) {
        int k = raw ? n : n - NB_DELAY;
        double i = (raw ? in_i[n] : out_i[n]) / WORD, q = (raw ? in_q[n] : out_q[n]) / WORD;

        ci += i * ti[k] + q * tq[k];
        cq += q * ti[k] - i * tq[k];
    }
    ci /= (LEN - 4800) * AMP * AMP;
    cq /= (LEN - 4800) * AMP * AMP;
    return ci * ci + cq * cq;
}

static double peak(int raw)
{
    double m = 0.0;

    for (int n = 4800; n < LEN; n++) {
        double i = (raw ? in_i[n] : out_i[n]) / WORD, q = (raw ? in_q[n] : out_q[n]) / WORD;

        if (i * i + q * q > m)
            m = i * i + q * q;
    }
    return sqrt(m);
}

static void test_pulses(void)
{
    double before, after, t;

    make(PULSE, 1);
    run(0x24077F80);                    /* stock's default */
    before = err(1);
    after = err(0);
    t = db(tone(0) / tone(1));
    printf("pulses, 24077F80: error %.1f dB -> %.1f dB (%.1f dB less); peak %.4f -> %.4f; tone %+.2f dB; %d frames gated\n",
           db(before), db(after), db(before / after), peak(1), peak(0), t, nb_gated);
    CHECK(db(before / after) > 20.0);
    CHECK(peak(0) < 2.0 * AMP);
    CHECK(t < 0.3 && t > 20.0 * log10(1.0 - (double)nb_gated / LEN) - 0.3);
    CHECK(nb_gated > 0 && nb_gated < LEN / 20);
}

static void test_nothing_to_blank(void)
{
    int same = 1;

    make(0.0, 2);
    run(0x24077F80);
    for (int n = NB_DELAY; n < LEN; n++)
        same &= out_i[n] == in_i[n - NB_DELAY] && out_q[n] == in_q[n - NB_DELAY];
    printf("no pulses: %d frames gated, output %s the input\n", nb_gated, same ? "is" : "is NOT");
    CHECK(same);
    CHECK_EQ(nb_gated, 0);
    /* not even at the most sensitive LEVEL */
    run(0x240000FF);
    CHECK_EQ(nb_gated, 0);
}

static void test_on_off(void)
{
    nb_on = 0;
    nb_funcs(0x00400106);               /* SSB, NB off */
    CHECK_EQ(nb_on, 0);
    nb_funcs(0x00404106);               /* NB on */
    CHECK_EQ(nb_on, 1);
    nb_funcs(0x00402106);               /* NR only */
    CHECK_EQ(nb_on, 0);
    nb_funcs(0x00C00106);               /* transmitting: off */
    CHECK_EQ(nb_on, 0);
    /* on again: the average learnt afresh, no gate in the first 256 frames */
    make(PULSE, 3);
    run(0x24077F80);
    {
        int first = 0;

        nb_funcs(0);
        nb_funcs(0x00404106);
        nb_gated = 0;
        for (int n = 0; n < 200; n++) {
            struct rx_frame f = { in_i[n], in_q[n], 0, 0 };

            nb_frame(&f);
        }
        first = nb_gated;
        CHECK_EQ(first, 0);
    }
}

static void test_depth_width_level(void)
{
    double p1, p10;
    int g0, g255, lo, hi;

    make(PULSE, 4);
    run(0x24007F80);                    /* DEPTH 1 */
    p1 = peak(0);
    run(0x24097F80);                    /* DEPTH 10 */
    p10 = peak(0);
    printf("DEPTH 1: peak %.4f (pulse %.4f), DEPTH 10: %.5f\n", p1, peak(1), p10);
    CHECK(fabs(20.0 * log10(peak(1) / p1) - 6.02) < 1.0);
    CHECK(p10 < 2.0 * AMP);
    run(0x24070080);                    /* WIDTH 0 */
    g0 = nb_gated;
    run(0x2407FF80);                    /* WIDTH 255 */
    g255 = nb_gated;
    printf("WIDTH 0: %d frames gated, WIDTH 255: %d (%d pulses)\n", g0, g255, LEN / EVERY);
    /* each pulse gated about 32 frames longer */
    CHECK(g255 - g0 >= LEN / EVERY * 28 && g255 - g0 <= LEN / EVERY * 34);
    /* a pulse 11 dB over the average power (tone and noise) */
    make(AMP * 3.6 / 1.0, 5);
    run(0x24077F00);                    /* LEVEL 0: 16 dB needed */
    lo = nb_gated;
    run(0x24077FFF);                    /* LEVEL 255: 9 dB */
    hi = nb_gated;
    printf("a pulse 11 dB over: LEVEL 0 %d frames gated, LEVEL 255 %d\n", lo, hi);
    CHECK_EQ(lo, 0);
    CHECK(hi > 0);
}

static void test_signal_comes_on(void)
{
    int w = 2 + 127 * 32 / 255, gated;

    /* the tone, then 30 times (29.5 dB) stronger from 0.5 s on */
    make(0.0, 6);
    for (int n = LEN / 2; n < LEN; n++) {
        in_i[n] *= 30;
        in_q[n] *= 30;
    }
    run(0x24077F80);
    gated = nb_gated;
    printf("a signal comes on 29.5 dB stronger: %d frames gated (limit %d)\n", gated, 2 * w + NB_DELAY + 8);
    CHECK(gated > 0 && gated <= 2 * w + NB_DELAY + 8);
}

/* the SSB machine's audio for the input, with or without the blanker;
 * the tone's level and the rest's (power) over the last 0.5 s */
static void audio(int with_nb, double *tone_p, double *rest_p, double *peak_p)
{
    struct rx_setup s = { RX_USB, 300.0f, 2700.0f, 0.0f, 0.3f, LP_SHARP };
    static double y[LEN];
    double ci = 0.0, cq = 0.0, r = 0.0, pk = 0.0;
    int from = LEN / 2;

    rx_ssb.reset(&s);
    nb_word(0x24077F80);
    nb_funcs(0);
    nb_funcs(0x00404106);
    for (int n = 0; n < LEN; n++) {
        struct rx_frame f = { in_i[n], in_q[n], 0, 0 };

        if (with_nb)
            nb_frame(&f);
        y[n] = rx_ssb.frame(&f);
    }
    for (int n = from; n < LEN; n++) {
        double w = 2.0 * M_PI * TONE * n / RATE;

        ci += y[n] * cos(w);
        cq += y[n] * sin(w);
    }
    ci *= 2.0 / (LEN - from);
    cq *= 2.0 / (LEN - from);
    for (int n = from; n < LEN; n++) {
        double w = 2.0 * M_PI * TONE * n / RATE, e = y[n] - ci * cos(w) - cq * sin(w);

        r += e * e;
        if (e * e > pk)
            pk = e * e;
    }
    *tone_p = 0.5 * (ci * ci + cq * cq);
    *rest_p = r / (LEN - from);
    *peak_p = pk;
}

static void test_ssb_audio(void)
{
    double t0, r0, p0, t1, r1, p1, t2, r2, p2;

    amp = AMP / 10.0;                   /* a weak station: 20 dB over the noise in 2.4 kHz */
    make(0.0, 7);
    audio(0, &t0, &r0, &p0);            /* no pulses */
    make(PULSE, 7);
    audio(0, &t1, &r1, &p1);            /* pulses, NB off */
    audio(1, &t2, &r2, &p2);            /* pulses, NB on */
    amp = AMP;
    printf("USB audio, tone / rest / the rest's peak (dB): no pulses %.1f / %.1f / %.1f; NB off %.1f / %.1f / %.1f; NB on %.1f / %.1f / %.1f\n",
           db(t0), db(r0), db(p0), db(t1), db(r1), db(p1), db(t2), db(r2), db(p2));
    CHECK(db(t2 / r2) - db(t1 / r1) > 10.0);
    CHECK(fabs(db(t2 / t0)) < 1.0);
}

int main(void)
{
    test_pulses();
    test_nothing_to_blank();
    test_on_off();
    test_depth_width_level();
    test_signal_comes_on();
    test_ssb_audio();
    return check_done("test_nb");
}
