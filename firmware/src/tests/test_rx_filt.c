/* rx_filt: the SHARC's receive low-pass in its two shapes (src/dsp/filt.c,
 * filt_proto.h from tools/filters/design.py), alone and inside the SSB
 * machine (ssb.c: the Weaver demodulator), on the host in float32 as the
 * SHARC computes it.
 *
 * Fed with complex tones (a station d Hz from the tuned frequency); the
 * steady output's level measured. Checked against the designs' targets
 * (design.py's docstring and --report):
 *   - SHARP is the table filt.c had before the shapes: the same biquads;
 *   - SHARP: 0.5 dB ripple across the passband; SOFT: no ripple, a droop of
 *     at most about 1.4 dB at the edges;
 *   - both 6 dB down at the same frequencies (the same width at -6 dB);
 *   - the other sideband and the stopband 80 dB down from 1.35 (SHARP) or
 *     1.55 (SOFT) times the low-pass's cut-off from the passband's centre;
 *   - SOFT rings less than SHARP (CW: a keyed tone's envelope settles
 *     sooner, overshoots less), and its group delay varies less;
 *   - every cut-off the words can ask for (25 Hz .. 10.8 kHz) is stable,
 *     with a gain of 1 at DC.
 * The figures are printed. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/ssb.c"

#define RATE 48000.0
#define AMP 0.25                        /* the tones' amplitude, of full scale */

static double db(double x)
{
    return 20.0 * log10(x + 1e-30);
}

/* A tone switched on abruptly splashes across the band, and the sharpest
 * poles (Q about 18) take a long time to let go of the splash: each tone
 * is faded in over ramp samples (a raised cosine, its spectrum narrow
 * beside the cut-off), then left settle samples to reach its steady state
 * 80 dB and more down: 10 of the slowest poles' time constants,
 * Q / (pi cut-off), and the tail of the fade. */
static int ramp_of(double cut)
{
    double r = 8.0 / cut;

    return (int)(RATE * (r > 0.03 ? r : 0.03));
}

static int settle_of(double cut)
{
    return ramp_of(cut) + (int)(RATE * (0.01 + 10.0 * 18.0 / (M_PI * cut)));
}

static double fade(int n, int ramp)
{
    return n >= ramp ? 1.0 : 0.5 - 0.5 * cos(M_PI * n / ramp);
}

/* ------------------------------------------------ the low-pass alone */

/* filt.c's SHARP table before the shapes (z0, p1, p0) and its formula:
 * SHARP must still make exactly these biquads */
static const float before[4][3] = {
    { 1.760005996f, 0.529910839f, 0.133505753f },
    { 2.207976672f, 0.367644763f, 0.475036655f },
    { 4.225032151f, 0.187412049f, 0.826059218f },
    { 30.382475048f, 0.054690926f, 1.008610561f },
};

static void sharp_unchanged(void)
{
    static const float cuts[] = { 25.0f, 125.0f, 250.0f, 1200.0f, 4500.0f, 7500.0f, 21600.0f };
    unsigned i;
    int k, same = 1;

    for (i = 0; i < sizeof cuts / sizeof cuts[0]; i++) {
        struct lp f;
        float w = PI * cuts[i] / FS, c = cos_(w) / sin_(w), c2 = c * c;

        lp_design(&f, cuts[i]);
        CHECK_EQ(f.n, 4);
        for (k = 0; k < 4; k++) {
            float z0 = before[k][0], p1 = before[k][1], p0 = before[k][2];
            float a0 = c2 + p1 * c + p0, g = p0 / z0 / a0;

            same &= f.c[k][0] == (c2 + z0) * g && f.c[k][1] == (2.0f * z0 - 2.0f * c2) * g &&
                    f.c[k][2] == (c2 + z0) * g && f.c[k][3] == (2.0f * p0 - 2.0f * c2) / a0 &&
                    f.c[k][4] == (c2 - p1 * c + p0) / a0;
        }
        /* SHARP by name, and a shape not known, are the same */
        {
            struct lp g, h;

            lp_design_shape(&g, cuts[i], LP_SHARP);
            lp_design_shape(&h, cuts[i], 7);
            for (k = 0; k < 4; k++)
                for (int j = 0; j < 5; j++)
                    same &= g.c[k][j] == f.c[k][j] && h.c[k][j] == f.c[k][j];
            CHECK_EQ(g.n, 4);
            CHECK_EQ(h.n, 4);
        }
    }
    CHECK(same);
    {
        struct lp s;

        lp_design_shape(&s, 1200.0f, LP_SOFT);
        CHECK_EQ(s.n, 5);
    }
}

/* the steady gain of the low-pass at f Hz for a real cosine */
static double lp_gain(int shape, float cut, double f)
{
    struct lp lp;
    int n, ramp = ramp_of(cut), settle = settle_of(cut);
    double cycles = ceil(0.1 * f) > 4.0 ? ceil(0.1 * f) : 4.0;
    int len = (int)(cycles * RATE / f + 0.5);           /* whole cycles */
    double e = 0.0, ein = 0.0;

    lp_design_shape(&lp, cut, shape);
    if (len > (int)RATE)
        len = (int)RATE;
    for (n = 0; n < settle + len; n++) {
        double x = AMP * fade(n, ramp) * cos(2.0 * M_PI * f * n / RATE);
        float y = lp_run(&lp, (float)x);

        if (n >= settle) {
            e += (double)y * y;
            ein += x * x;
        }
    }
    return sqrt(e / ein);
}

/* every cut-off the 20 and 21 words can give: stable, 1 at DC and in the
 * low passband, deep down an octave and more above. The lowest, 25 Hz (a
 * 50 Hz wide 21 word), loses float32 precision in SHARP's coefficients
 * (c^2 about 3.7e5 beside z0 about 2): its passband is up to 1.2 dB off,
 * as it always was; noted, not changed here. From 50 Hz up both shapes
 * hold their design. */
static void every_cutoff(void)
{
    static const float cuts[] = { 25.0f, 50.0f, 125.0f, 250.0f, 600.0f, 1200.0f, 3000.0f,
                                  4500.0f, 7500.0f, 10800.0f };
    double worst_pass = 0.0, worst_stop = -200.0, low_pass = 0.0;
    unsigned i;
    int s;

    for (s = 0; s < LP_SHAPES; s++)
        for (i = 0; i < sizeof cuts / sizeof cuts[0]; i++) {
            double p = db(lp_gain(s, cuts[i], 0.2 * cuts[i]));
            double q = db(lp_gain(s, cuts[i], 2.0 * cuts[i]));

            if (cuts[i] < 50.0f) {
                if (fabs(p) > low_pass)
                    low_pass = fabs(p);
            } else if (fabs(p) > worst_pass) {
                worst_pass = fabs(p);
            }
            if (q > worst_stop)
                worst_stop = q;
        }
    printf("low-pass, both shapes: at 0.2 cut-off within %.3f dB of 1 (50 Hz .. 10.8 kHz), "
           "%.3f dB (25 Hz); at 2 cut-offs at most %.1f dB\n", worst_pass, low_pass, worst_stop);
    CHECK(worst_pass < 0.6);            /* SHARP's 0.5 dB ripple; SOFT has none there */
    CHECK(low_pass < 1.5);
    CHECK(worst_stop < -78.0);
}

/* ------------------------------------------------ the SSB machine */

static struct rx_setup setup;
static double ref = 1.0;                /* the gain at the passband's centre */

/* the machine's steady output (rms / input rms) for a station d Hz from
 * the tuned frequency, over ref */
static double ssb_gain(double d)
{
    struct rx_frame fr = { 0, 0, 0, 0 };
    double cut = 0.5 * (setup.hi - setup.lo);
    int ramp = ramp_of(cut), settle = settle_of(cut), len = (int)(RATE * 0.1), n;
    double e = 0.0;

    rx_ssb.reset(&setup);
    for (n = 0; n < settle + len; n++) {
        double ph = 2.0 * M_PI * d * n / RATE;
        float y;

        /* rx_iq: x = I, y = -Q, full scale 2^31 */
        fr.i = (int)(AMP * fade(n, ramp) * cos(ph) * 2147483648.0);
        fr.q = (int)(-AMP * fade(n, ramp) * sin(ph) * 2147483648.0);
        y = rx_ssb.frame(&fr);
        if (n >= settle)
            e += (double)y * y;
    }
    /* the output is real: a cosine of AMP has rms AMP / sqrt 2 */
    return sqrt(e / len) / (AMP / sqrt(2.0)) / ref;
}

/* the station offset d for audio a: audio = bfo + d (upper), bfo - d (lower) */
static int upper_of(int mode)
{
    return mode == RX_USB || mode == RX_CW || mode == RX_RTTYR;
}

static double station(double audio)
{
    return upper_of(setup.mode) ? audio - setup.bfo : setup.bfo - audio;
}

static double audio_gain(double audio)
{
    return ssb_gain(station(audio));
}

/* the audio frequency, above the passband's centre, where the gain falls
 * through -6 dB (bisection) */
static double upper_6db(void)
{
    double a = 0.5 * (setup.lo + setup.hi), b = setup.hi + 0.5 * (setup.hi - setup.lo);
    int k;

    for (k = 0; k < 18; k++) {
        double m = 0.5 * (a + b);

        if (db(audio_gain(m)) > -6.0)
            a = m;
        else
            b = m;
    }
    return 0.5 * (a + b);
}

struct ssb_case {
    const char *name;
    int mode;
    float lo, hi, bfo;                  /* the 20 / 21 word's passband, the 11 word */
};

/* radio.c's FIL1..3 (the stock words' passbands) */
static const struct ssb_case cases[] = {
    { "USB FIL1 3.0k", RX_USB, 0.0f, 3000.0f, 0.0f },
    { "USB FIL2 2.4k", RX_USB, 300.0f, 2700.0f, 0.0f },
    { "LSB FIL3 1.8k", RX_LSB, 600.0f, 2400.0f, 0.0f },
    { "CW FIL1 1.2k", RX_CW, 300.0f, 1500.0f, 600.0f },
    { "CW FIL2 500", RX_CW, 351.25f, 851.25f, 600.0f },
    { "CW FIL3 250", RX_CW, 476.25f, 726.25f, 600.0f },
    { "RTTY FIL1 2.4k", RX_RTTY, 1000.0f, 3400.0f, 2125.0f },
    /* the reverse modes: the same passband and BFO as CW and RTTY, the
       mode code alone flips the sideband (upper_of, ssb.c): CW-R hears the
       lower sideband, RTTY-R the upper, each rejecting the other 80 dB
       down */
    { "CW-R FIL2 500", RX_CWR, 351.25f, 851.25f, 600.0f },
    { "RTTY-R FIL1 2.4k", RX_RTTYR, 1000.0f, 3400.0f, 2125.0f },
};

struct ssb_figs {
    double pass_var, e6, other, stop;
};

static void ssb_measure(const struct ssb_case *c, int shape, struct ssb_figs *g)
{
    double w = c->hi - c->lo, cut = 0.5 * w, centre = 0.5 * (c->lo + c->hi);
    double reach = shape == LP_SOFT ? 1.55 : 1.35;      /* x cut-off from the centre: 80 dB */
    double mx = -200.0, mn = 200.0, d;
    int k;

    setup.mode = c->mode;
    setup.lo = c->lo;
    setup.hi = c->hi;
    setup.bfo = c->bfo;
    setup.agc_s = 0.0f;                 /* the AGC off: gain 1 */
    setup.shape = shape;
    ref = 1.0;
    ref = audio_gain(centre);
    /* the passband: 0.05 .. 0.95 of the width from each edge (the low-pass's
     * 0.9 of its cut-off), 21 tones */
    for (k = 0; k <= 20; k++) {
        double v = db(audio_gain(centre + (k / 20.0 - 0.5) * 0.9 * w));

        if (v > mx)
            mx = v;
        if (v < mn)
            mn = v;
    }
    g->pass_var = mx - mn;
    g->e6 = upper_6db() - centre;
    /* every station 6 kHz either side, except those within reach
     * cut-offs of the passband's centre (in baseband, station(centre)):
     * on the other sideband (its audio would be below 0 Hz, mirrored) or
     * in the wanted sideband's stopband */
    g->other = g->stop = -200.0;
    for (d = -6000.0; d <= 6000.0; d += 61.0) {
        double aud = upper_of(c->mode) ? c->bfo + d : c->bfo - d, v;

        if (fabs(d - station(centre)) < reach * cut)
            continue;
        v = db(ssb_gain(d));
        if (aud < 0.0 && v > g->other)
            g->other = v;
        if (aud >= 0.0 && v > g->stop)
            g->stop = v;
    }
}

static void ssb_shapes(void)
{
    unsigned i;

    printf("%-15s %-5s %9s %9s %9s %9s\n", "filter", "shape", "pb var", "-6 dB", "other sb",
           "stopband");
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const struct ssb_case *c = &cases[i];
        struct ssb_figs f[LP_SHAPES];
        double cut = 0.5 * (c->hi - c->lo);
        int s;

        for (s = 0; s < LP_SHAPES; s++) {
            ssb_measure(c, s, &f[s]);
            printf("%-15s %-5s %6.2f dB %+6.1f Hz %6.1f dB %6.1f dB\n", c->name,
                   s == LP_SOFT ? "SOFT" : "SHARP", f[s].pass_var, f[s].e6 - cut, f[s].other,
                   f[s].stop);
            CHECK(f[s].other < -78.0);
            CHECK(f[s].stop < -78.0);
        }
        CHECK(f[LP_SHARP].pass_var < 0.6);
        CHECK(f[LP_SOFT].pass_var < 1.5);
        /* SHARP: 6 dB down just past the cut-off (design: 1.027 times) */
        CHECK(fabs(f[LP_SHARP].e6 / cut - 1.027) < 0.01);
        /* both shapes the same width at -6 dB, to 1 % */
        CHECK(fabs(f[LP_SOFT].e6 - f[LP_SHARP].e6) < 0.01 * cut);
    }
}

/* ------------------------------------------------ ringing: CW keyed */

/* a 600 Hz CW tone keyed on at sample 0 through CW FIL3 (250 Hz) or FIL2:
 * when the output's envelope stays within 1 % of its final level, and its
 * overshoot */
static void keyed(float lo, float hi, int shape, double *settle_ms, double *over_pct)
{
    struct rx_frame fr = { 0, 0, 0, 0 };
    static double env[48000];
    double fin = 0.0, peak = 0.0;
    int n, last = 0, len = 48000;

    setup.mode = RX_CW;
    setup.lo = lo;
    setup.hi = hi;
    setup.bfo = 600.0f;
    setup.agc_s = 0.0f;
    setup.shape = shape;
    rx_ssb.reset(&setup);
    for (n = 0; n < len; n++) {
        /* zero beat: the station on the carrier, heard at the pitch */
        fr.i = (int)(AMP * 2147483648.0);
        fr.q = 0;
        rx_ssb.frame(&fr);
        env[n] = sqrt(rx_ssb.power());  /* |the low-pass's output|: the envelope */
    }
    for (n = len - 4800; n < len; n++)
        fin += env[n] / 4800.0;
    for (n = 0; n < len; n++) {
        if (fabs(env[n] / fin - 1.0) > 0.01)
            last = n;
        if (env[n] > peak)
            peak = env[n];
    }
    *settle_ms = (last + 1) * 1000.0 / RATE;
    *over_pct = (peak / fin - 1.0) * 100.0;
}

/* the group delay's spread across the passband: the phase of the low-pass
 * at f, from the output's correlation with the input */
static double lp_phase(int shape, float cut, double f)
{
    struct lp lp;
    int n, ramp = ramp_of(cut), settle = settle_of(cut), len = (int)(RATE * 0.5);
    double re = 0.0, im = 0.0;

    lp_design_shape(&lp, cut, shape);
    for (n = 0; n < settle + len; n++) {
        double ph = 2.0 * M_PI * f * n / RATE;
        float y = lp_run(&lp, (float)(AMP * fade(n, ramp) * cos(ph)));

        if (n >= settle) {
            re += y * cos(ph);
            im -= y * sin(ph);
        }
    }
    return atan2(im, re);
}

static double gd_spread_ms(int shape, float cut)
{
    double lo = 1e9, hi = -1e9, df = 0.02 * cut, prev = lp_phase(shape, cut, 0.02 * cut), f;

    for (f = 0.04 * cut; f <= 0.8 * cut + 1e-9; f += df) {
        double p = lp_phase(shape, cut, f), d = p - prev, gd;

        while (d > M_PI)
            d -= 2 * M_PI;
        while (d < -M_PI)
            d += 2 * M_PI;
        gd = -d / (2 * M_PI * df) * 1000.0;
        if (gd < lo)
            lo = gd;
        if (gd > hi)
            hi = gd;
        prev = p;
    }
    return hi - lo;
}

static void ringing(void)
{
    static const struct { const char *name; float lo, hi; } cw[] = {
        { "CW 500", 351.25f, 851.25f }, { "CW 250", 476.25f, 726.25f },
    };
    unsigned i;

    for (i = 0; i < sizeof cw / sizeof cw[0]; i++) {
        double st[LP_SHAPES], ov[LP_SHAPES], gd[LP_SHAPES];
        int s;

        for (s = 0; s < LP_SHAPES; s++) {
            keyed(cw[i].lo, cw[i].hi, s, &st[s], &ov[s]);
            gd[s] = gd_spread_ms(s, 0.5f * (cw[i].hi - cw[i].lo));
        }
        printf("%s keyed: SHARP settles to 1 %% in %.1f ms, overshoot %.1f %%, group delay "
               "spread %.2f ms; SOFT %.1f ms, %.1f %%, %.2f ms\n", cw[i].name, st[0], ov[0],
               gd[0], st[1], ov[1], gd[1]);
        CHECK(st[LP_SOFT] < 0.6 * st[LP_SHARP]);
        CHECK(ov[LP_SOFT] < ov[LP_SHARP]);
        CHECK(gd[LP_SOFT] < gd[LP_SHARP]);
    }
}

/* the AM machine's low-pass (am.c: cut-off the 20 word's hi) in both shapes:
 * the passband and the stopband at each stock filter */
static void am_filters(void)
{
    static const float his[] = { 4500.0f, 3000.0f, 1500.0f };
    unsigned i;
    int s;

    for (i = 0; i < sizeof his / sizeof his[0]; i++)
        for (s = 0; s < LP_SHAPES; s++) {
            double reach = s == LP_SOFT ? 1.55 : 1.35, p = db(lp_gain(s, his[i], 0.5 * his[i]));
            double q = -200.0, f;

            for (f = reach * his[i]; f < 23000.0; f += 97.0)
                if (db(lp_gain(s, his[i], f)) > q)
                    q = db(lp_gain(s, his[i], f));
            printf("AM %.1fk each side %-5s: at half the cut-off %+.2f dB, from %.2f cut-offs "
                   "at most %.1f dB\n", his[i] / 1000.0, s ? "SOFT" : "SHARP", p, reach, q);
            CHECK(fabs(p) < 0.6);
            CHECK(q < -78.0);
        }
}

int main(void)
{
    sharp_unchanged();
    every_cutoff();
    ssb_shapes();
    ringing();
    am_filters();
    return check_done("test_rx_filt");
}
