/* ssb_tx: the SHARC's SSB transmitter on the host (src/dsp: tx.c;
 * txlim.c, the peak limiter; txsrc.c, the ARM's sound as a source;
 * fmath.c; tx.c's COMP (off here: test_ssb_comp has it); the ALC's peak
 * (the 6F word, upstream's) as the limiter's ceiling, SSB and AM;
 * filt.c; cwkey.c, CW's keying, which tx.c calls), fed with tones;
 * its complex baseband measured with a windowed DFT.
 *
 * The SHARC parts stay out: tx.c's only outside calls are armlink.c's
 * transmitter for the digital voice modes (link_tx_start, link_tx),
 * stubbed below; main.c (the hardware's buffers, the words) is not
 * built: what it does for source 4 is one call, txsrc_frame(), made
 * here as it does. The figures printed are the ones docs quote
 * (src/dsp/TX_AUDIO.md). */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/txlim.c"
#include "../dsp/txsrc.c"
#include "../dsp/cwkey.c"
#include "../dsp/fmath.c"
#include "../dsp/txeq.c"
#include "../dsp/tx.c"

/* tx.c's ALC peak now (the 6F word's), where a local "peak" hides it */
static float alc_peak(void)
{
    return peak;
}

/* the seams: the digital voice modes' transmitter (armlink.c) */
void link_tx_start(void) {}
int link_tx_on;
float link_tx(float mic) { return 0.0f; }
float link_tx_audio(float mic) { return 0.0f; }   /* FreeDV's (armlink.c) */

#define N_DFT 24000                     /* 0.5 s: 2 Hz bins */
static double zr[N_DFT], zj[N_DFT], win[N_DFT];
static double win_sum;

/* Blackman-Harris, 4 terms: sidelobes 92 dB down */
static void window_make(void)
{
    int n;

    win_sum = 0.0;
    for (n = 0; n < N_DFT; n++) {
        double x = 2.0 * M_PI * n / N_DFT;

        win[n] = 0.35875 - 0.48829 * cos(x) + 0.14128 * cos(2 * x) - 0.01168 * cos(3 * x);
        win_sum += win[n];
    }
}

/* the amplitude of e^(j 2 pi f t) in zr + j zj */
static double amp(double f)
{
    double c = 1.0, s = 0.0, dc = cos(-2.0 * M_PI * f / 48000.0), ds = sin(-2.0 * M_PI * f / 48000.0);
    double ar = 0.0, aj = 0.0;
    int n;

    for (n = 0; n < N_DFT; n++) {
        double t;

        ar += win[n] * (zr[n] * c - zj[n] * s);
        aj += win[n] * (zr[n] * s + zj[n] * c);
        t = c * dc - s * ds;
        s = c * ds + s * dc;
        c = t;
    }
    return sqrt(ar * ar + aj * aj) / win_sum;
}

static double db(double x)
{
    return 20.0 * log10(x + 1e-30);
}

/* the largest component in -24 .. 24 kHz (50 Hz steps) away from the
 * listed frequencies by more than 30 Hz; its frequency into *at */
static double worst_other(const double *skip, int n_skip, double *at)
{
    double worst = 0.0, f;
    int k;

    *at = 0.0;
    for (f = -24000.0; f < 24000.0; f += 50.0) {
        double a;

        for (k = 0; k < n_skip; k++)
            if (fabs(f - skip[k]) < 30.0)
                break;
        if (k < n_skip)
            continue;
        a = amp(f);
        if (a > worst) {
            worst = a;
            *at = f;
        }
    }
    return worst;
}

/* ---------------------------------------------------------- the limiter alone */

static double ceil_err;                 /* the largest |out| / C - 1 seen */

static void lim_feed(double a, double f, int n, int *t, double *peak)
{
    int k;

    for (k = 0; k < n; k++, (*t)++) {
        float zi = (float)(a * cos(2.0 * M_PI * f * *t / 48000.0));
        float zq = (float)(a * sin(2.0 * M_PI * f * *t / 48000.0));
        double m;

        lim_run(&zi, &zq);
        m = sqrt((double)zi * zi + (double)zq * zq);
        if (m > *peak)
            *peak = m;
        if (m / LIM_CEIL - 1.0 > ceil_err)
            ceil_err = m / LIM_CEIL - 1.0;
    }
}

/* A 1 kHz burst 12 dB over the ceiling: never above it, not even in the
 * attack (the look-ahead); the ceiling itself once the attack is done;
 * below the ceiling untouched; then the gain back at the release rate. */
static void limiter_burst(void)
{
    double peak = 0.0, a = 4.0 * LIM_CEIL, r = 0.25, g, want, worst = 0.0, g_tau = 0.0;
    int t = 0, k, t_end;
    float zi, zq;

    lim_ceiling(0.0f);
    lim_reset();
    lim_guard_hits = 0;
    ceil_err = 0.0;
    lim_feed(0.5 * LIM_CEIL, 1000.0, 4800, &t, &peak);
    CHECK(fabs(peak - 0.5 * LIM_CEIL) < 1e-6);          /* below: as it was */
    CHECK(lim_gain() == 1.0f);
    peak = 0.0;
    lim_feed(a, 1000.0, LIM_DELAY, &t, &peak);          /* the attack */
    lim_feed(a, 1000.0, 9600 - LIM_DELAY, &t, &peak);   /* 0.2 s */
    CHECK(fabs(peak - LIM_CEIL) < 1e-6 * LIM_CEIL);     /* at the ceiling, not over */
    CHECK(fabs(lim_gain() - r) < 1e-5);
    t_end = t;
    /* the release: h (and so g, M - 1 samples later) from r back towards
     * 1 with the time constant LIM_RELEASE_S once the burst's last
     * sample has left the minimum's window */
    for (k = 0; k < 4 * 4800; k++, t++) {
        zi = zq = 0.0f;
        lim_run(&zi, &zq);
        int steps = t - t_end - (LIM_HOLD - 1) - (LIM_M - 1);

        want = steps <= 0 ? r : 1.0 - (1.0 - r) * pow(1.0 - LIM_K, steps);
        g = lim_gain();
        if (steps == (int)(LIM_RELEASE_S * 48000))
            g_tau = g;
        if (k > 2 * LIM_M + LIM_HOLD && fabs(g - want) > worst)
            worst = fabs(g - want);
    }
    CHECK(worst < 0.002);
    CHECK(fabs(g_tau - (1.0 - (1.0 - r) * exp(-1.0))) < 0.002);
    printf("limiter: burst +12 dB: peak out %.6f, ceiling %.3f (worst %+.1e); "
           "release: gain %.4f one time constant (%.0f ms) on, 1 - 0.75/e = %.4f; "
           "worst error from the curve %.4f\n",
           peak, LIM_CEIL, ceil_err, g_tau, LIM_RELEASE_S * 1000, 1.0 - (1.0 - r) * exp(-1.0),
           worst);
    CHECK(ceil_err <= 1e-6);
    CHECK_EQ(lim_guard_hits, 0);
}

/* Random tones and jumps, up to 30 dB over: never above the ceiling. */
static void limiter_random(void)
{
    unsigned seed = 12345;
    int t = 0, k;
    double peak = 0.0;

    lim_reset();
    lim_guard_hits = 0;
    ceil_err = 0.0;
    for (k = 0; k < 400; k++) {
        double a, f;

        seed = seed * 1103515245u + 12345u;
        a = LIM_CEIL * pow(10.0, ((seed >> 8) % 4000) / 4000.0 * 1.5 - 0.5);   /* -10 .. +20 dB */
        seed = seed * 1103515245u + 12345u;
        f = ((seed >> 8) % 6000) - 3000.0;
        seed = seed * 1103515245u + 12345u;
        lim_feed(a, f, 1 + (seed >> 8) % 600, &t, &peak);
    }
    printf("limiter: random bursts: worst |out| / ceiling - 1 = %+.2e\n", ceil_err);
    CHECK(ceil_err <= 1e-6);
    CHECK_EQ(lim_guard_hits, 0);
    /* a non-finite sample: zeroed, counted */
    {
        float zi = NAN, zq = 0.0f;
        int j;

        for (j = 0; j <= LIM_DELAY; j++) {
            lim_run(&zi, &zq);
            CHECK(zi == zi && zq == zq);
            zi = zq = 0.0f;
        }
        CHECK_EQ(lim_guard_hits, 1);
        CHECK(zi == 0.0f && zq == 0.0f);
    }
    /* the ALC's peak, the 6F word (upstream's; also the bench's ceiling
     * by hand, where 7E 10 was): L / 32768, clamped to LIM_CEIL_MAX; 0 the default */
    tx_peak(0x6F000000 | 1966);         /* 0.06 */
    CHECK(fabs(alc_peak() - 0.06) < 1e-4);
    tx_peak(0x6F00FFFF);
    CHECK(alc_peak() == LIM_CEIL_MAX);
    tx_peak(0x6F000000);
    CHECK(alc_peak() == PEAK);
    CHECK(lim_get_ceiling() == LIM_CEIL);
    CHECK_EQ(test, 0);                  /* not a test signal */
    lim_reset();
}

/* ---------------------------------------------------------- through tx.c */

static void tx_off(void)
{
    float i, q;
    int k;

    for (k = 0; k < 2 * RAMP_N; k++)
        tx_frame(0, RX_USB, 0.0f, &i, &q);
}

/* @mode on, its microphone a1 cos(f1) + a2 cos(f2); after @settle
 * samples, N_DFT of z (the true baseband: the FPGA gets its conjugate)
 * into zr, zj. Returns the largest |z| over all of it. */
static double tx_run(int mode, double a1, double f1, double a2, double f2, int settle)
{
    double peak = 0.0;
    int t;

    tx_off();
    for (t = 0; t < settle + N_DFT; t++) {
        double ph = 2.0 * M_PI * t / 48000.0;
        float mic = (float)(a1 * cos(f1 * ph) + a2 * cos(f2 * ph)), i, q, m;

        tx_frame(1, mode, mic, &i, &q);
        m = sqrtf(i * i + q * q);
        if (m > peak)
            peak = m;
        if (t >= settle) {
            zr[t - settle] = i;
            zj[t - settle] = -q;
        }
    }
    return peak;
}

/* Two tones from the microphone path, below the ceiling, then 6 and
 * 12 dB above it: 700 and 1900 Hz (the 7E 02 test's), and 1000 and
 * 1300 Hz. The limiter's gain can only move with the envelope (beat
 * period 1 / (f2 - f1)) where that period is longer than its look-ahead
 * window (2 ms): for 700 + 1900 the gain stays put; for 1000 + 1300
 * (3.3 ms) it ripples a little. Its products are at f1 - k d and
 * f2 + k d (d = f2 - f1): IM3 at k = 1, IM5 at k = 2. Anything else
 * would be new: none may stand above the chain's own floor (the Weaver
 * filter's opposite sideband, about -80 dBc). */
static void two_tone(double f1, double f2, double im3_max, double im5_max)
{
    double d = f2 - f1, skip[8] = { f1, f2, f1 - d, f2 + d, f1 - 2 * d, f2 + 2 * d,
                                    f1 - 3 * d, f2 + 3 * d };
    double over[] = { -6.0, 6.0, 12.0 };
    int k;

    lim_ceiling(0.0f);
    tx_test(0x7E000000);
    for (k = 0; k < 3; k++) {
        /* each tone: MIC_GAIN a gives |z| = PEAK a (the Weaver stage), so
         * the PEP is 2 PEAK a; over[k] dB above the ceiling */
        double a = LIM_CEIL / (2.0 * PEAK) * pow(10.0, over[k] / 20.0) / MIC_GAIN;
        double peak = tx_run(RX_USB, a, f1, a, f2, 9600);
        double t1 = amp(f1), t2 = amp(f2), at;
        double im3 = fmax(amp(f1 - d), amp(f2 + d)), im5 = fmax(amp(f1 - 2 * d), amp(f2 + 2 * d));
        double other = worst_other(skip, 8, &at);
        double ref = fmax(t1, t2);

        printf("limiter: two tones %.0f + %.0f Hz, PEP %+.0f dB on the ceiling: tones %.2f %.2f dBFS, "
               "peak |z| / ceiling - 1 %+.1e; IM3 %.1f dBc, IM5 %.1f dBc, worst other %.1f dBc at %.0f Hz\n",
               f1, f2, over[k], db(t1), db(t2), peak / LIM_CEIL - 1.0, db(im3 / ref), db(im5 / ref),
               db(other / ref), at);
        CHECK(peak <= LIM_CEIL * (1.0 + 1e-6));
        CHECK(fabs(db(t1 / t2)) < 0.6);    /* the elliptic filter: 0.5 dB ripple */
        CHECK(db(other / ref) < -78.0);
        if (over[k] < 0) {
            CHECK(db(im3 / ref) < -100.0);      /* nothing limited: no products at all */
            CHECK(db(im5 / ref) < -100.0);
        } else {
            CHECK(db(im3 / ref) < im3_max);
            CHECK(db(im5 / ref) < im5_max);
        }
    }
    /* the same +6 dB, the limiter out of the way (the peak, its ceiling,
     * 2x by the 6F word, the tones half as loud: their PEP at it) and |z|
     * clipped hard at LIM_CEIL instead */
    {
        double a = LIM_CEIL / (2.0 * PEAK) * 2.0 / MIC_GAIN / 2.0, t1, t2, im3, at, other;
        int n;

        tx_peak(0x6F000000 | (int)(2.0 * PEAK * 32768.0 + 0.5));
        tx_run(RX_USB, a, f1, a, f2, 9600);
        for (n = 0; n < N_DFT; n++) {
            double m = sqrt(zr[n] * zr[n] + zj[n] * zj[n]);

            if (m > LIM_CEIL) {
                zr[n] *= LIM_CEIL / m;
                zj[n] *= LIM_CEIL / m;
            }
        }
        t1 = amp(f1);
        t2 = amp(f2);
        im3 = fmax(amp(f1 - d), amp(f2 + d));
        other = worst_other(skip, 2, &at);
        printf("compare: the same +6 dB clipped hard instead: IM3 %.1f dBc, worst other %.1f dBc at %.0f Hz\n",
               db(im3 / fmax(t1, t2)), db(other / fmax(t1, t2)), at);
        CHECK(db(im3 / fmax(t1, t2)) > -30.0);  /* the measurement sees splatter */
        tx_peak(0x6F000000);
    }
}

/* ---------------------------------------------------------- TBW */

/* the test tone (7E 01, level 0.5: |z| half the ceiling) at @f in
 * @mode: its amplitude at +f (USB) or -f (LSB), and the opposite
 * sideband's into *opp */
static double tone_at(int mode, double f, double *opp)
{
    double s = mode == RX_LSB ? -1.0 : 1.0;

    tx_test(0x7E014000);
    tx_tone((int)f);
    tx_run(mode, 0.0, 0.0, 0.0, 0.0, 4800);
    if (opp)
        *opp = amp(-s * f);
    return amp(s * f);
}

/* where the response crosses -6 dB between @in (passing) and @out (Hz) */
static double edge_6db(double in, double out, double ref)
{
    int k;

    for (k = 0; k < 9; k++) {
        double m = 0.5 * (in + out);

        if (db(tone_at(RX_USB, m, 0) / ref) > -6.0)
            in = m;
        else
            out = m;
    }
    return 0.5 * (in + out);
}

/* Each TBW byte: the passband's edges within 1 dB of its centre, flat
 * between them, the -6 dB points, the stopbands and the opposite
 * sideband. The edges' low-pass is filt.c's: 0.5 dB ripple, 80 dB down
 * from 1.31 times its cut-off, (hi - lo) / 2, about the centre. */
static void tbw_sweep(int byte, double lo, double hi)
{
    double fa = 0.5 * (lo + hi), cut = 0.5 * (hi - lo), ref, f, opp, worst_flat = 0.0;
    double worst_opp = 0.0, worst_opp_f = 0.0, worst_opp_in = 0.0, e_lo, e_hi;
    double a_lo, a_hi, stop_hi, stop_lo, stop_far, at_lo, at_hi, opp_lo, opp_100;

    tx_tbw(0x22000000 | byte);
    ref = tone_at(RX_USB, fa, 0);
    CHECK(fabs(db(ref / (0.5 * PEAK))) < 0.6);
    a_lo = db(tone_at(RX_USB, lo, &opp_lo) / ref);
    tone_at(RX_USB, lo + 100.0, &opp_100);
    a_hi = db(tone_at(RX_USB, hi, 0) / ref);
    CHECK(fabs(a_lo) <= 1.0);
    CHECK(fabs(a_hi) <= 1.0);
    for (f = lo; f <= hi + 1.0; f += 100.0) {
        double a = db(tone_at(RX_USB, f, &opp) / ref), o = db(opp / ref);

        if (fabs(a) > worst_flat)
            worst_flat = fabs(a);
        if (o > worst_opp || worst_opp == 0.0) {
            worst_opp = o;
            worst_opp_f = f;
        }
        if (f >= lo + 250.0 && (o > worst_opp_in || worst_opp_in == 0.0))
            worst_opp_in = o;
    }
    CHECK(worst_flat <= 0.6);
    e_lo = edge_6db(lo, lo - 400.0 < 10.0 ? 10.0 : lo - 400.0, ref);
    e_hi = edge_6db(hi, hi + 400.0, ref);
    CHECK(e_lo < lo && e_lo > lo - 100.0);
    CHECK(e_hi > hi && e_hi < hi + 100.0);
    /* the low-pass at 1.35 times its cut-off: its stopband */
    at_hi = fa + 1.35 * cut;
    stop_hi = db(tone_at(RX_USB, at_hi, 0) / ref);
    CHECK(stop_hi < -75.0);
    at_lo = fa - 1.35 * cut;
    stop_lo = at_lo >= 20.0 ? db(tone_at(RX_USB, at_lo, 0) / ref) : 0.0;
    if (at_lo >= 20.0)
        CHECK(stop_lo < -75.0);
    stop_far = db(tone_at(RX_USB, hi + 500.0, 0) / ref);
    CHECK(stop_far < -60.0);
    CHECK(worst_opp_in < -60.0);
    printf("TBW %02X %.0f..%.0f Hz: %+.2f dB at %.0f, %+.2f dB at %.0f, flat to %.2f dB; "
           "-6 dB at %.0f and %.0f Hz; %.1f dB at %.0f Hz, %.1f dB at %.0f Hz (hi + 500)",
           byte, lo, hi, a_lo, lo, a_hi, hi, worst_flat, e_lo, e_hi, stop_hi, at_hi, stop_far, hi + 500.0);
    if (at_lo >= 20.0)
        printf(", %.1f dB at %.0f Hz", stop_lo, at_lo);
    printf("; opposite sideband %.1f dBc at %.0f Hz, %.1f at %.0f, worst %.1f dBc (at %.0f Hz), %.1f dBc from %.0f Hz up\n",
           db(opp_lo / ref), lo, db(opp_100 / ref), lo + 100.0,
           worst_opp, worst_opp_f, worst_opp_in, lo + 250.0);
}

static void tbw(void)
{
    double opp, a, ref;

    tbw_sweep(0x13, 100.0, 2900.0);     /* WIDE */
    tbw_sweep(0x19, 300.0, 2700.0);     /* MID */
    tbw_sweep(0x1C, 500.0, 2500.0);     /* NAR */
    /* LSB: the same, mirrored */
    tx_tbw(0x2201011C);
    ref = tone_at(RX_LSB, 1500.0, 0);
    a = tone_at(RX_LSB, 1000.0, &opp);
    CHECK(fabs(db(a / ref)) < 0.6);
    CHECK(db(opp / ref) < -60.0);
    CHECK(db(tone_at(RX_LSB, 3000.0, 0) / ref) < -60.0);   /* NAR: 3 kHz out */
    /* 60 m in Canada's plan (tx_guard.c M60_SSB_LO, _HI): what goes out is
     * 170..2830 Hz to its -26 dB points (RBR-4 section 4) with MID and NAR,
     * not with WIDE, which tx_guard therefore refuses there */
    for (int i = 0; i < 3; i++) {
        static const int b[3] = { 0x19, 0x1C, 0x13 };
        double lo26, hi26;

        tx_tbw(0x22000000u | (unsigned)b[i]);
        ref = tone_at(RX_USB, 1500.0, 0);
        lo26 = db(tone_at(RX_USB, 170.0, 0) / ref);
        hi26 = db(tone_at(RX_USB, 2830.0, 0) / ref);
        printf("TBW %02X: %.1f dB at 170 Hz, %.1f dB at 2830 Hz\n", b[i], lo26, hi26);
        CHECK_EQ(lo26 < -26.0 && hi26 < -26.0, i < 2);
    }
    /* no TBW byte yet, or one without bit 4: MID, as before */
    tx_tbw(0x22000000);
    CHECK(fabs(db(tone_at(RX_USB, 300.0, 0) / ref)) <= 1.0);
    CHECK(db(tone_at(RX_USB, 3200.0, 0) / ref) < -60.0);
    tx_tbw(0x22000019);
    /* no carrier: none with a tone, nothing at all with silence */
    {
        double peak, c;
        int n;

        a = tone_at(RX_USB, 1000.0, 0);
        c = amp(0.0);
        printf("carrier: %.1f dBc with a 1 kHz tone (MID)\n", db(c / a));
        CHECK(db(c / a) < -80.0);
        tx_test(0x7E000000);
        tx_run(RX_USB, 0.0, 0.0, 0.0, 0.0, 9600);  /* the high-pass's old state gone */
        for (peak = 0.0, n = 0; n < N_DFT; n++)
            peak = fmax(peak, hypot(zr[n], zj[n]));
        printf("carrier: silence gives |z| at most %.1e\n", peak);
        CHECK(peak < 1e-9);
    }
    tx_test(0x7E000000);
}

/* ---------------------------------------------------------- source 4 */

#define D TXSRC_DELAY
#define FN TXSRC_FADE_N

static double fade(int k)               /* the raised cosine, k = 0 .. FN */
{
    return 0.5 - 0.5 * cos(M_PI * k / FN);
}

/* the ARM's stream: a 1 kHz tone at Q15 @a, sample @n */
static int arm_sample(int n, int a)
{
    return (int)lrint(a * sin(2.0 * M_PI * 1000.0 * n / 48000.0));
}

#define SRC_N 3000
static float src_out[SRC_N];
static int src_in[SRC_N], src_has[SRC_N], src_state[SRC_N];

/* frames 0 .. SRC_N - 1 through txsrc_frame(), selected, the stream
 * present where src_has[] says */
static void src_run(void)
{
    int n;

    for (n = 0; n < SRC_N; n++) {
        src_out[n] = txsrc_frame(1, src_has[n], src_has[n] ? src_in[n] : 0);
        src_state[n] = txsrc_state();
    }
}

static void src_stream(int from, int to)
{
    int n;

    for (n = 0; n < SRC_N; n++) {
        src_has[n] = n >= from && n < to;
        src_in[n] = src_has[n] ? arm_sample(n, 16384) : 0;
    }
}

/* the largest |out[n] - want(n)| for n in [a, b) */
static double src_err(int a, int b, double (*want)(int))
{
    double worst = 0.0;
    int n;

    for (n = a; n < b; n++)
        if (fabs(src_out[n] - want(n)) > worst)
            worst = fabs(src_out[n] - want(n));
    return worst;
}

static int s_from, s_to;                /* the stream's first and last + 1 sample */

static double in_at(int n)              /* the input, -1..1, delayed; 0 outside the stream */
{
    int k = n - D;

    return k >= s_from && k < s_to ? src_in[k] / 32768.0 : 0.0;
}

static double want_live(int n)          /* faded in from s_from, out to s_to - 1 */
{
    int k = n - D;
    double g = 1.0;

    if (k < s_from || k >= s_to)
        return 0.0;
    if (k - s_from < FN)
        g *= fade(k - s_from);
    if (s_to - 1 - k < FN)
        g *= fade(s_to - 1 - k);
    return g * in_at(n);
}

/* The state machine and the fades, with txsrc_frame() alone. */
static void source_fades(void)
{
    int n, ok;

    /* not selected: off, silent, whatever comes */
    CHECK_EQ(txsrc_state(), TXSRC_OFF);
    CHECK(txsrc_frame(0, 1, 30000) == 0.0f);
    CHECK_EQ(txsrc_state(), TXSRC_OFF);

    /* selected, nothing from the ARM: idle and silent */
    src_stream(0, 0);
    src_run();
    for (ok = 1, n = 0; n < SRC_N; n++)
        ok &= src_out[n] == 0.0f && src_state[n] == TXSRC_IDLE;
    CHECK(ok);

    /* a stream from frame 100 to 2000: out TXSRC_DELAY frames late,
     * faded in over the first FN samples and out over the last FN,
     * exactly the input between */
    s_from = 100;
    s_to = 2000;
    src_stream(s_from, s_to);
    src_run();
    CHECK_EQ(src_state[99], TXSRC_IDLE);
    CHECK_EQ(src_state[100], TXSRC_FADE_IN);
    CHECK_EQ(src_state[100 + FN - 2], TXSRC_FADE_IN);
    CHECK_EQ(src_state[100 + FN], TXSRC_LIVE);
    CHECK_EQ(src_state[2000 + TXSRC_STALE_N - 2], TXSRC_LIVE);    /* a gap, not yet a stop */
    CHECK_EQ(src_state[2000 + TXSRC_STALE_N - 1], TXSRC_FADE_OUT);
    CHECK_EQ(src_state[1999 + D - 1], TXSRC_FADE_OUT);
    CHECK_EQ(src_state[1999 + D], TXSRC_IDLE);                    /* the last sample out */
    CHECK(src_err(0, SRC_N, want_live) < 2e-4);
    CHECK(src_out[100 + D] == 0.0f);                              /* both ends at 0 */
    CHECK(src_out[1999 + D] == 0.0f);
    CHECK(src_err(100 + D + FN, 2000 + D - FN, in_at) < 1e-6);    /* untouched between */
    {
        double step = 0.0;

        for (n = 1; n < SRC_N; n++)
            if (fabs(src_out[n] - src_out[n - 1]) > step)
                step = fabs(src_out[n] - src_out[n - 1]);
        /* no step bigger than the tone's own (0.5 x 2 pi 1000 / 48000) */
        CHECK(step <= 0.5 * 2.0 * M_PI * 1000.0 / 48000.0 + 1e-4);
    }

    /* a gap shorter than TXSRC_STALE_N: passed as it is (zeros), no fade */
    src_stream(0, SRC_N);
    for (n = 1000; n < 1000 + TXSRC_STALE_N - 1; n++) {
        src_has[n] = 0;
        src_in[n] = 0;
    }
    src_run();                          /* continues from the idle state above */
    for (ok = 1, n = 1000; n < 1000 + TXSRC_STALE_N + 10; n++)
        ok &= src_state[n] == TXSRC_LIVE;
    CHECK(ok);
    for (ok = 1, n = 900 + D; n < 1100 + D; n++)
        ok &= fabs(src_out[n] - src_in[n - D] / 32768.0) < 1e-6;
    CHECK(ok);

    /* deselected: off at once, the delay emptied; selected again it
     * starts from silence, faded in */
    CHECK(txsrc_frame(0, 1, 1000) == 0.0f);
    CHECK_EQ(txsrc_state(), TXSRC_OFF);
    s_from = 0;
    s_to = SRC_N + D;                   /* not stopping here */
    src_stream(0, SRC_N);
    src_run();
    for (ok = 1, n = 0; n < D; n++)
        ok &= src_out[n] == 0.0f;
    CHECK(ok);
    CHECK(src_err(0, SRC_N, want_live) < 2e-4);

    /* a burst shorter than the fades (100 samples), then a second one
     * starting during the first's fade-out: each faded in and out on
     * its own, never louder than its input */
    txsrc_frame(0, 0, 0);
    src_stream(0, 0);
    for (n = 200; n < 300; n++) {
        src_has[n] = 1;
        src_in[n] = arm_sample(n, 16384);
    }
    for (n = 300 + TXSRC_STALE_N + 20; n < 1500; n++) {
        src_has[n] = 1;
        src_in[n] = arm_sample(n, 16384);
    }
    src_run();
    for (ok = 1, n = 0; n < SRC_N; n++)
        ok &= fabs(src_out[n]) <= (n >= D ? fabs(src_in[n - D] / 32768.0) + 1e-6 : 0.0);
    CHECK(ok);
    s_from = 200;
    s_to = 300;
    CHECK(src_err(0, 300 + TXSRC_STALE_N + 20 + D, want_live) < 2e-4);
    s_from = 300 + TXSRC_STALE_N + 20;
    s_to = 1500;
    CHECK(src_err(300 + TXSRC_STALE_N + 20 + D, SRC_N, want_live) < 2e-4);
    txsrc_frame(0, 0, 0);
}

/* Source 4 through tx.c in USB, as main.c does it: the fixed data
 * level (a full-scale tone |z| = PEAK, unlimited), the stream stopping
 * mid-transmission (|z| down to 0 and staying there, never over the
 * ceiling). */
static void source_tx(void)
{
    double peak = 0.0, tail = 0.0, ref;
    int n, stop = N_DFT + 9600;
    float i, q;

    tx_tbw(0x22000019);
    tx_test(0x7E000000);
    tx_source(4);
    lim_ceiling(0.0f);
    tx_off();
    lim_least();
    txsrc_frame(0, 0, 0);
    for (n = 0; n < stop + 4800; n++) {
        int has = n < stop;
        float s = txsrc_frame(1, has, has ? arm_sample(n, 32767) : 0), m;

        tx_frame(1, RX_USB, s, &i, &q);
        m = sqrtf(i * i + q * q);
        if (m > peak)
            peak = m;
        if (n >= 9600 && n < 9600 + N_DFT) {
            zr[n - 9600] = i;
            zj[n - 9600] = -q;
        }
        if (n >= stop + D + 2400 && m > tail)   /* 50 ms after the fade: silence */
            tail = m;
    }
    ref = amp(1000.0);
    printf("source 4: full-scale 1 kHz from the ARM: %.2f dB on PEAK, limiter gain at least %.4f; "
           "peak |z| / ceiling - 1 %+.1e; after the stream stops %.1e\n",
           db(ref / PEAK), lim_least(), peak / LIM_CEIL - 1.0, tail);
    CHECK(fabs(db(ref / PEAK)) < 0.6);
    CHECK(peak <= LIM_CEIL * (1.0 + 1e-6));
    CHECK(tail < 1e-6);
    /* the microphone's gain again for the other sources */
    tx_source(0);
    CHECK(!data_src);
    tx_source(3);
    CHECK(!data_src);
    tx_source(4);
    CHECK(data_src);
    tx_source(0);
    txsrc_frame(0, 0, 0);
}

/* ---------------------------------------------------------- the ALC */

/* The ALC (upstream's, bf75c78): the ARM's peak (6F) is the limiter's
 * ceiling. SSB: a full-scale tone at that peak, a tone 8x over it (the
 * 7E 04 test) still at it, never over. AM: the carrier at half the peak,
 * the audio limited so the envelope stays within 0 .. peak (never past
 * 100 %) even 18 dB over; before the ALC AM had no limit. */
static void alc(void)
{
    static const int words[] = { 0x0400, 0x2000, 0x4000 };   /* 0.03, 0.25, 0.5 */
    int k, n;

    for (k = 0; k < 3; k++) {
        double p = words[k] / 32768.0, top, a;

        tx_peak(0x6F000000 | words[k]);
        top = tx_run(RX_USB, 1.0 / MIC_GAIN, 1000.0, 0.0, 0.0, 9600);
        a = amp(1000.0);
        printf("ALC peak %.4f: a full-scale tone at %.2f dB on it, top %+.1e over\n", p, db(a / p), top / p - 1.0);
        CHECK(fabs(db(a / p)) < 0.6);
        CHECK(top <= p * (1.0 + 1e-6));
        top = tx_run(RX_USB, 8.0 / MIC_GAIN, 1000.0, 0.0, 0.0, 9600);
        a = amp(1000.0);
        printf("ALC peak %.4f: a tone 18 dB over at %.2f dB on it, top %+.1e over\n", p, db(a / p), top / p - 1.0);
        CHECK(fabs(db(a / p)) < 0.6);
        CHECK(top <= p * (1.0 + 1e-6));
        /* AM: the envelope within 0 .. peak, the carrier half of it */
        for (n = 0; n < 2; n++) {
            double g = n ? 8.0 : 0.5, lo = 1.0, hi = 0.0, mean = 0.0, q = 0.0;
            int t;

            tx_run(RX_AM, g / MIC_GAIN, 1000.0, 0.0, 0.0, 9600);
            for (t = 0; t < N_DFT; t++) {
                double m = zr[t];       /* AM: the carrier and audio on I, Q 0 */

                lo = m < lo ? m : lo;
                hi = m > hi ? m : hi;
                q = fabs(zj[t]) > q ? fabs(zj[t]) : q;
                mean += zr[t] / N_DFT;
            }
            printf("AM, peak %.4f, a tone at %.1f x full scale: envelope %.4f .. %.4f of the peak, carrier %.4f\n",
                   p, g, lo / p, hi / p, mean / p);
            CHECK(q < 1e-9);                /* nothing on Q */
            CHECK(hi <= p * (1.0 + 1e-6));
            CHECK(lo >= -1e-6 * p);         /* never past 100 % */
            CHECK(fabs(mean / p - 0.5) < 0.01);
            if (n)
                CHECK(hi > 0.95 * p);           /* the audio reaches 100 %, no further */
        }
    }
    tx_peak(0x6F000000);
}

/* ---------------------------------------------------------- wide SSB, the equaliser (#165) */

/* a microphone tone at @f (1/40 of full scale after MIC_GAIN), dB of its |z| */
static double mic_db(int mode, double f)
{
    tx_test(0x7E000000);
    tx_run(mode, 0.025 / MIC_GAIN, f, 0.0, 0.0, 9600);
    return db(amp(mode == RX_LSB ? -f : f));
}

static void wide(int byte, double hi)
{
    double ref, f, w = 0.0, opp, worst = -200.0, at = 0.0, inner = -200.0;
    int lsb;

    tx_tbw(0x22000000 | byte);
    for (lsb = 0; lsb < 2; lsb++) {
        int mode = lsb ? RX_LSB : RX_USB;

        ref = tone_at(mode, 1500.0, 0);
        for (f = 100.0; f <= hi + 1.0; f += 100.0) {
            double a = db(tone_at(mode, f, &opp) / ref), o = db(opp / ref);

            w = fmax(w, fabs(a));
            if (o > worst) {
                worst = o;
                at = f;
            }
            if (f >= 400.0)
                inner = fmax(inner, o);
        }
        CHECK(db(tone_at(mode, hi + 500.0, 0) / ref) < -60.0);
        CHECK(db(tone_at(mode, hi + 1000.0, 0) / ref) < -75.0);
    }
    printf("wide TBW %02X 100..%.0f Hz: flat to %.2f dB; opposite sideband worst %.1f dBc at %.0f Hz, %.1f from 400 Hz up; %.1f dB at %.0f Hz\n",
           byte, hi, w, worst, at, inner, db(tone_at(RX_USB, hi + 300.0, 0) / ref), hi + 300.0);
    CHECK(w < 1.2);
    CHECK(worst < -30.0);
    CHECK(inner < -60.0);
    /* DSB, the ARM's sound and a forced modulator: WIDE's 2900 Hz, no wider */
    ref = tone_at(RX_DSB, 1500.0, 0);
    CHECK(fabs(db(tone_at(RX_DSB, 2800.0, 0) / ref)) < 1.0);
    CHECK(db(tone_at(RX_DSB, 3500.0, 0) / ref) < -60.0);
    tx_source(4);
    ref = tone_at(RX_USB, 1500.0, 0);
    CHECK(db(tone_at(RX_USB, 3500.0, 0) / ref) < -60.0);
    tx_source(0);
    tx_force(0x74000000 | RX_LSB);      /* (USB's code is 0: not a force) */
    ref = tone_at(RX_LSB, 1500.0, 0);
    CHECK(db(tone_at(RX_LSB, 3500.0, 0) / ref) < -60.0);
    tx_force(0x74000000);
}

static double peak_want(double hz, double q, double dB, double f)
{
    double A = pow(10.0, dB / 40.0), w0 = 2 * M_PI * hz / 48000, al = sin(w0) / (2 * q), w = 2 * M_PI * f / 48000;
    double b0 = 1 + al * A, b1 = -2 * cos(w0), b2 = 1 - al * A, a0 = 1 + al / A, a2 = 1 - al / A;
    double nr = b0 + b1 * cos(w) + b2 * cos(2 * w), ni = b1 * sin(w) + b2 * sin(2 * w);
    double dr = a0 + b1 * cos(w) + a2 * cos(2 * w), di = b1 * sin(w) + a2 * sin(2 * w);

    return 10 * log10((nr * nr + ni * ni) / (dr * dr + di * di));
}

static double eq_want(int band, double dB, double f)
{
    return peak_want(txeq_hz[band], 1.4, dB, f);
}

/* the equaliser alone: its gain at @f, dB, by a correlation over @n samples
 * once settled (the lowest, narrowest band rings for about a second) */
static double eq_alone(double f)
{
    double c = 0.0, s = 0.0;
    int n = 48000, k;

    txeq_start();
    for (k = 0; k < 3 * n; k++) {
        double p = 2 * M_PI * f * k / 48000, y = txeq_run((float)(0.1 * sin(p)));

        if (k >= 2 * n)
            c += y * cos(p), s += y * sin(p);
    }
    return 10 * log10((c * c + s * s) * 4.0 / ((double)n * n) / 0.01);
}

/* Craig N6MUD's ten-band profile (705-ESSB-DSP, docs/default-eq.md, MIT) and
 * the ranges' corners, against the exact curve in double precision */
static void eq_profile(void)
{
    static const struct { int hz, g, q; } p[TXEQ_BANDS] = {     /* half dB, twentieths */
        { 46, 0, 76 }, { 50, 8, 120 }, { 105, 3, 120 }, { 160, -26, 40 }, { 320, -6, 40 },
        { 520, -4, 40 }, { 1600, 12, 20 }, { 3200, 8, 40 }, { 4500, 10, 40 }, { 6000, 10, 20 },
    };
    static const int fs[] = { 40, 46, 50, 54, 80, 105, 160, 200, 320, 520, 900, 1600, 2400, 3200, 4500, 5000, 6000 };
    static const int edge[][3] = { { 40, 36, 200 }, { 40, -36, 200 }, { 40, 36, 1 }, { 6000, 36, 200 }, { 6000, -36, 1 } };
    double worst = 0.0, corner = 0.0;

    for (int b = 0; b < TXEQ_BANDS; b++) {
        txeq_word(0x5E200000 | b << 16 | p[b].hz);
        txeq_word(0x5E300000 | b << 16 | p[b].q);
        txeq_word(0x5E010000 | b << 8 | (p[b].g & 0xFF));
    }
    /* refused: out of range, no such band */
    txeq_word(0x5E200000 | 39);
    txeq_word(0x5E200000 | 6001);
    txeq_word(0x5E2A0000 | 100);
    txeq_word(0x5E300000);
    txeq_word(0x5E300000 | 201);
    txeq_word(0x5E3F0000 | 20);
    txeq_word(0x5E400000 | 100);
    CHECK_EQ(want_hz[0], 46);
    CHECK_EQ(want_q[0], 76);
    txeq_word(0x5E000001);
    for (unsigned k = 0; k < sizeof fs / sizeof fs[0]; k++) {
        double want = 0.0;

        for (int b = 0; b < TXEQ_BANDS; b++)
            want += peak_want(p[b].hz, p[b].q / 20.0, p[b].g / 2.0, fs[k]);
        worst = fmax(worst, fabs(eq_alone(fs[k]) - want));
    }
    CHECK_EQ(run_n, 9);                 /* the 46 Hz band is at 0 dB: not run */
    for (int b = 0; b < TXEQ_BANDS; b++)
        txeq_word(0x5E010000 | b << 8);
    for (unsigned e = 0; e < sizeof edge / sizeof edge[0]; e++) {
        txeq_word(0x5E200000 | edge[e][0]);
        txeq_word(0x5E300000 | edge[e][2]);
        txeq_word(0x5E010000 | (edge[e][1] & 0xFF));
        for (int k = 0; k < 3; k++) {
            double f = edge[e][0] * (k == 0 ? 1.0 : k == 1 ? 1.05 : 0.9);

            corner = fmax(corner, fabs(eq_alone(f) - peak_want(edge[e][0], edge[e][2] / 20.0, edge[e][1] / 2.0, f)));
        }
    }
    printf("equaliser: N6MUD's profile within %.3f dB of the exact curve, the ranges' corners within %.3f dB\n", worst, corner);
    CHECK(worst < 0.1);
    CHECK(corner < 0.3);
    txeq_word(0x5E000000);
    for (int b = 0; b < TXEQ_BANDS; b++) {
        txeq_word(0x5E200000 | b << 16 | txeq_hz[b]);
        txeq_word(0x5E300000 | b << 16 | TXEQ_Q_DEF);
        txeq_word(0x5E010000 | b << 8);
    }
}

static void equaliser(void)
{
    static const double fs[] = { 160, 300, 500, 800, 1200, 1800, 2600, 3600, 4700 };
    double flat[9], worst = 0.0, peak;
    int k, b, g;

    tx_tbw(0x22000021);
    for (k = 0; k < 9; k++)
        flat[k] = mic_db(RX_USB, fs[k]);
    /* gains set but not on: nothing changes, no section runs */
    for (b = 0; b < TXEQ_BANDS; b++)
        txeq_word(0x5E010000 | b << 8 | 24);
    CHECK_EQ(run_n, 0);
    CHECK(fabs(mic_db(RX_USB, 800.0) - flat[3]) < 1e-4);   /* (the high-pass's old state) */
    /* refused: a band or a gain out of range, another op */
    txeq_word(0x5E010A18);
    txeq_word(0x5E010000 | 3 << 8 | 37);
    txeq_word(0x5E010000 | 3 << 8 | (-37 & 0xFF));
    txeq_word(0x5E020300);
    CHECK_EQ(want_g[3], 24);
    /* every band alone, at -12, +6 and +12 dB, against the exact curve */
    txeq_word(0x5E000001);
    for (b = 0; b < TXEQ_BANDS; b++)
        for (g = -24; g <= 24; g += g < 0 ? 36 : 12) {
            for (k = 0; k < TXEQ_BANDS; k++)
                txeq_word(0x5E010000 | k << 8 | (k == b ? g & 0xFF : 0));
            for (k = 0; k < 9; k++)
                worst = fmax(worst, fabs(mic_db(RX_USB, fs[k]) - flat[k] - eq_want(b, 0.5 * g, fs[k])));
        }
    printf("equaliser: every band at -12, +6, +12 dB: within %.3f dB of the exact curve\n", worst);
    CHECK(worst < 0.05);
    /* the ARM's sound never through it */
    tx_source(4);
    txeq_word(0x5E010000 | 4 << 8 | 24);
    peak = tx_run(RX_USB, 0.1, 1200.0, 0.0, 0.0, 9600);
    CHECK(fabs(db(amp(1200.0) / (0.1 * PEAK))) < 0.6);
    tx_source(0);
    /* everything at +12 dB, the microphone far over full scale: never over
     * the ceiling, nothing outside the passband that the limiter alone does not make */
    for (b = 0; b < TXEQ_BANDS; b++)
        txeq_word(0x5E010000 | b << 8 | 24);
    peak = tx_run(RX_USB, 4.0 / MIC_GAIN, 700.0, 4.0 / MIC_GAIN, 1900.0, 9600);
    CHECK(peak <= PEAK * (1.0 + 1e-6));
    {
        double ref = fmax(amp(700.0), amp(1900.0)), out = 0.0, f;

        for (f = 6000.0; f < 20000.0; f += 50.0)
            out = fmax(out, amp(f));
        for (f = 1500.0; f < 20000.0; f += 50.0)
            out = fmax(out, amp(-f));
        printf("equaliser: all +12 dB, two tones 12 dB over: peak / ceiling %.6f, outside the passband %.1f dBc\n",
               peak / PEAK, db(out / ref));
        CHECK(db(out / ref) < -55.0);
    }
    /* taken at a transmission's start only */
    tx_off();
    {
        float i, q;
        int n = run_n;

        tx_frame(1, RX_USB, 0.0f, &i, &q);
        txeq_word(0x5E000000);
        tx_frame(1, RX_USB, 0.0f, &i, &q);
        CHECK_EQ(run_n, n);
        tx_off();
        tx_frame(1, RX_USB, 0.0f, &i, &q);
        CHECK_EQ(run_n, 0);
    }
    for (b = 0; b < TXEQ_BANDS; b++)
        txeq_word(0x5E010000 | b << 8);
    tx_tbw(0x22000019);
}

int main(void)
{
    window_make();
    limiter_burst();
    limiter_random();
    two_tone(700.0, 1900.0, -100.0, -100.0);
    two_tone(1000.0, 1300.0, -45.0, -55.0);
    tbw();
    wide(0x20, 4000.0);
    wide(0x21, 5000.0);
    tx_tbw(0x22000019);
    equaliser();
    eq_profile();
    source_fades();
    source_tx();
    alc();
    return check_done("test_ssb_tx");
}
