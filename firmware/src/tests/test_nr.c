/* The noise reduction (src/dsp/nr.c) on the host, in float32 as the SHARC
 * runs it, on made-up 48 kHz audio as a receive machine's AGC leaves it.
 *
 * Checked:
 *   - noise alone (low-passed to 3 kHz), after 1 s: turned down 8 dB or more
 *     at stock's default level 4, 16 dB or more at 15;
 *   - Morse (700 Hz keyed at 20 words a minute) in that noise, 10 dB: at
 *     least 1 dB cleaner at 4 (its edges softened by the 21 ms window
 *     counted against it), the tone within 1.5 dB;
 *   - a speech-like sound (a voiced sound: 20 harmonics of a gliding
 *     110..150 Hz pitch, formant-shaped, syllables 4 a second), no noise:
 *     correlation with the input above 0.95 at the best lag at levels 4 and
 *     15, within 1.5 dB of its power; in noise at 5 dB, never pausing,
 *     2 dB cleaner at both;
 *   - silence, then a loud start: finite, and none louder than it came;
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
#define LEN   (4 * 48000)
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

static double power(const float *x)
{
    double p = 0.0;

    for (int n = FROM; n < LEN; n++)
        p += (double)x[n] * x[n];
    return p / (LEN - FROM);
}

/* the best normalised correlation of out with in over lags 0..1800, and
 * the power ratio, dB */
static void follow(double *corr, double *pdb)
{
    double best = -1.0, pi = 0.0, po = 0.0;

    for (int lag = 0; lag <= 1800; lag += 2) {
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

/* the output's part that follows the clean sound against the rest, dB */
static double cleaner(double corr)
{
    return db(corr * corr / (1.0 - corr * corr));
}

static void noise(float g)
{
    struct lp band;

    lp_design(&band, 3000.0f);
    for (int n = 0; n < LEN; n++)
        in[n] = lp_run(&band, g * (float)gauss());
}

static void test_noise_alone(void)
{
    double p, p4, p15;

    srand(705);
    noise(0.2f);
    p = power(in);
    run(4);
    p4 = db(power(out) / p);
    run(15);
    p15 = db(power(out) / p);
    printf("noise alone: level 4 %+.1f dB, level 15 %+.1f dB\n", p4, p15);
    CHECK(p4 < -8.0);
    CHECK(p15 < -16.0);
}

static void test_morse(void)
{
    double c, p, pc = 0.0, g;
    int unit = 48000 * 60 / 1000;       /* 20 words a minute */

    for (int n = 0; n < LEN; n++) {     /* di dah, di dah */
        int u = n / unit % 8;

        clean[n] = u == 0 || (u >= 2 && u <= 4) ? 0.1 * sin(2.0 * M_PI * 700.0 * n / RATE) : 0.0;
        if (n >= FROM)
            pc += clean[n] * clean[n] / (LEN - FROM);
    }
    noise(1.0f);
    g = sqrt(pc / power(in) / 10.0);
    for (int n = 0; n < LEN; n++)
        in[n] = (float)(clean[n] + g * in[n]);
    run(4);
    follow(&c, &p);
    printf("Morse at 10 dB: level 4 %.1f dB, power %+.2f dB\n", cleaner(c), p);
    CHECK(cleaner(c) > 11.0);
    CHECK(fabs(p) < 1.5);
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
    CHECK(c15 > 0.95);
    CHECK(fabs(p15) < 1.5);
    noise(1.0f);
    p4 = 0.0;
    for (int n = FROM; n < LEN; n++)
        p4 += clean[n] * clean[n] / (LEN - FROM);
    p4 = sqrt(p4 / power(in) / 3.162);
    for (int n = 0; n < LEN; n++)
        in[n] = (float)(clean[n] + p4 * in[n]);
    run(4);
    follow(&c4, &p4);
    run(15);
    follow(&c15, &p15);
    printf("speech-like at 5 dB: level 4 %.1f dB, level 15 %.1f dB\n", cleaner(c4), cleaner(c15));
    CHECK(cleaner(c4) > 7.0);
    CHECK(cleaner(c15) > 7.0);
}

static void test_start(void)
{
    float most = 0.0f;
    int bad = 0;

    for (int n = 0; n < LEN; n++)
        in[n] = n < LEN / 2 ? 0.0f : 0.9f * (float)sin(2.0 * M_PI * 1000.0 * n / RATE);
    run(15);
    for (int n = 0; n < LEN; n++) {
        bad += !isfinite(out[n]);
        most = fabsf(out[n]) > most ? fabsf(out[n]) : most;
    }
    printf("silence, then 0.9: at most %.2f\n", most);
    CHECK_EQ(bad, 0);
    CHECK(most < 1.1f && most > 0.5f);
}

static void test_words(void)
{
    nr_word(0x46000004);
    CHECK(fabsf(floor_g - 0.316228f) < 1e-5f);
    nr_word(0x4600000F);
    CHECK(fabsf(floor_g - 0.047315f) < 1e-5f);
    nr_word(0x46000020);                /* above 15: 15 */
    CHECK(fabsf(floor_g - 0.047315f) < 1e-5f);
    nr_word(0x46000000);
    CHECK(fabsf(floor_g - 0.630957f) < 1e-5f);
    nr_on = 0;
    nr_funcs(0x00404106);               /* NB only */
    CHECK_EQ(nr_on, 0);
    nr_funcs(0x00402106);               /* NR */
    CHECK_EQ(nr_on, 1);
    nr_funcs(0x00C00106);               /* transmitting */
    CHECK_EQ(nr_on, 0);
    /* on again: from nothing */
    sig[3] = 1.0f;
    nr_funcs(0x00402106);
    CHECK(sig[3] == 0.0f);
}

int main(void)
{
    test_noise_alone();
    test_morse();
    test_speech_like();
    test_start();
    test_words();
    return check_done("test_nr");
}
