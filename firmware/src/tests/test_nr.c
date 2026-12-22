/* The noise reduction (src/dsp/nr.c) on the host, in float32 as the SHARC
 * runs it, on made-up 48 kHz audio as a receive machine's AGC leaves it.
 *
 * Checked:
 *   - a tone in noise (700 Hz, noise low-passed to 3 kHz, 0 dB SNR in
 *     that band): the SNR (the tone's power against the rest, after 1 s
 *     to adapt) rises with the level: more than 2 dB at stock's default 4,
 *     more than 6 dB at 15, never down, and level 15 better than level 4;
 *   - a speech-like sound (a voiced sound: 20 harmonics of a gliding
 *     110..150 Hz pitch, formant-shaped, syllables 4 a second), no noise:
 *     not destroyed: at level 4 the output follows the input (correlation
 *     above 0.95 at the best lag) within 1.5 dB of its power, at level 15
 *     correlation above 0.8, within 4 dB;
 *   - the words: 46 00 00 LL sets the level (above 15: 15), the 00 word's
 *     bit 13 turns it on and off, and on again starts afresh.
 * The figures are printed. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../dsp/filt.c"
#include "../dsp/nr.c"

#define RATE  48000.0
#define LEN   (3 * 48000)
#define FROM  48000                     /* measured after 1 s */

static float in[LEN], out[LEN];
static double clean[LEN];

static double db(double x)
{
    return 10.0 * log10(x + 1e-30);
}

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);

    return sqrt(-2.0 * log(u)) * cos(2.0 * M_PI * v);
}

static void run(int level)
{
    nr_word(0x46000000 | level);
    nr_funcs(0);
    nr_funcs(0x00402106);
    for (int n = 0; n < LEN; n++)
        out[n] = nr_frame(in[n]);
}

/* the tone's power and the rest's in @x after FROM (the tone fitted) */
static double snr(const float *x, double hz)
{
    double ci = 0.0, cq = 0.0, t, r = 0.0;

    for (int n = FROM; n < LEN; n++) {
        double w = 2.0 * M_PI * hz * n / RATE;

        ci += x[n] * cos(w);
        cq += x[n] * sin(w);
    }
    ci *= 2.0 / (LEN - FROM);
    cq *= 2.0 / (LEN - FROM);
    for (int n = FROM; n < LEN; n++) {
        double w = 2.0 * M_PI * hz * n / RATE, e = x[n] - ci * cos(w) - cq * sin(w);

        r += e * e;
    }
    t = 0.5 * (ci * ci + cq * cq);
    return db(t / (r / (LEN - FROM)));
}

static void test_tone_in_noise(void)
{
    struct lp band;
    double s_in, s0, s4, s15;

    srand(705);
    lp_design(&band, 3000.0f);
    for (int n = 0; n < LEN; n++)
        in[n] = 0.1f * (float)sin(2.0 * M_PI * 700.0 * n / RATE) + lp_run(&band, (float)(0.1 * 0.7071 * gauss() * 2.83));
    s_in = snr(in, 700.0);
    run(0);
    s0 = snr(out, 700.0);
    run(4);
    s4 = snr(out, 700.0);
    run(15);
    s15 = snr(out, 700.0);
    printf("tone in noise: SNR in %.1f dB; out level 0 %.1f, level 4 %.1f, level 15 %.1f dB\n", s_in, s0, s4, s15);
    CHECK(s0 >= s_in - 0.3);
    CHECK(s4 - s_in > 2.0);
    CHECK(s15 - s_in > 6.0);
    CHECK(s15 > s4);
}

/* the best normalised correlation of out with in over lags 0..400, and
 * the power ratio, dB */
static void follow(double *corr, double *pdb)
{
    double best = -1.0, pi = 0.0, po = 0.0;

    for (int lag = 0; lag <= 400; lag++) {
        double xy = 0.0, xx = 0.0, yy = 0.0;

        for (int n = FROM; n < LEN; n++) {
            xy += clean[n - lag] * out[n];
            xx += clean[n - lag] * clean[n - lag];
            yy += (double)out[n] * out[n];
        }
        if (xy / sqrt(xx * yy + 1e-30) > best)
            best = xy / sqrt(xx * yy + 1e-30);
    }
    for (int n = FROM; n < LEN; n++) {
        pi += clean[n] * clean[n];
        po += (double)out[n] * out[n];
    }
    *corr = best;
    *pdb = db(po / pi);
}

static void test_speech_like(void)
{
    double ph = 0.0, c4, p4, c15, p15;

    for (int n = 0; n < LEN; n++) {
        double t = n / RATE, f0 = 130.0 + 20.0 * sin(2.0 * M_PI * 1.3 * t), s = 0.0;
        double syl = 0.5 + 0.5 * sin(2.0 * M_PI * 4.0 * t);

        ph += 2.0 * M_PI * f0 / RATE;
        for (int k = 1; k <= 20; k++) {
            double f = k * f0;
            /* formants near 500, 1500 and 2500 Hz on a falling slope */
            double g = 1.0 / k * (1.0 + 3.0 * exp(-pow((f - 500.0) / 150.0, 2)) +
                                  2.0 * exp(-pow((f - 1500.0) / 200.0, 2)) + exp(-pow((f - 2500.0) / 250.0, 2)));

            s += g * sin(k * ph);
        }
        clean[n] = 0.05 * syl * syl * s;
        in[n] = (float)clean[n];
    }
    run(4);
    follow(&c4, &p4);
    run(15);
    follow(&c15, &p15);
    printf("speech-like: level 4 correlation %.3f, power %+.2f dB; level 15 %.3f, %+.2f dB\n", c4, p4, c15, p15);
    CHECK(c4 > 0.95);
    CHECK(fabs(p4) < 1.5);
    CHECK(c15 > 0.8);
    CHECK(fabs(p15) < 4.0);
}

static void test_words(void)
{
    nr_word(0x46000004);
    CHECK(fabsf(gmix - 5.0f / 16.0f) < 1e-6f);
    nr_word(0x4600000F);
    CHECK(fabsf(gmix - 1.0f) < 1e-6f);
    nr_word(0x46000020);                /* above 15: 15 */
    CHECK(fabsf(gmix - 1.0f) < 1e-6f);
    nr_word(0x46000000);
    CHECK(fabsf(gmix - 1.0f / 16.0f) < 1e-6f);
    nr_on = 0;
    nr_funcs(0x00404106);               /* NB only */
    CHECK_EQ(nr_on, 0);
    nr_funcs(0x00402106);               /* NR */
    CHECK_EQ(nr_on, 1);
    nr_funcs(0x00C00106);               /* transmitting */
    CHECK_EQ(nr_on, 0);
    /* on again: the predictor starts from nothing */
    w[3] = 1.0f;
    nr_funcs(0x00402106);
    CHECK(w[3] == 0.0f);
}

int main(void)
{
    test_tone_in_noise();
    test_speech_like();
    test_words();
    return check_done("test_nr");
}
