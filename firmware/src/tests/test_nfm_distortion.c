/* nfm_distortion: the FM receiver's distortion (src/dsp/nfm.c, with
 * filt.c and agc.c's rx_iq), on the host in float32 as the SHARC runs it,
 * fed with synthetic IQ: an FM signal, a 1 kHz tone at a deviation, on
 * or off the tuned frequency.
 *
 * Found 2026-12-23 (review of the FM path; Bruce: "2 meter fm sucks on
 * this radio"): nfm.c's channel filter was lp_design(), the SHARP
 * elliptic of order 8 made for SSB, cut at half the 21 word's width
 * (FIL1 15 kHz: 7.5 kHz). An FM signal at 5 kHz deviation fills about
 * +-8 kHz (Carson), so the filter's edge and its group delay there cut
 * into the signal: THD+N of a 1 kHz tone at 5 kHz deviation -29.5 dB on
 * frequency, -23 dB 1.5 kHz off (a model, and this test). The fix
 * (nfm.c): the SOFT shape, cut at 0.57 of the width, about as much
 * noise let through.
 *
 * Measured: THD+N, the audio's power after the 1 kHz tone (and DC) are
 * fitted out by least squares over a whole number of its cycles, against
 * the tone's; and the channel filter's noise bandwidth, white noise
 * through it (the weak-signal noise: it must stay about the width). */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/fmath.c"          /* nfm.c's noise squelch reading (log2f_) */
#include "../dsp/nfm.c"

#define N_SKIP 9600                     /* 200 ms: the filters, the DC blocker */
#define N_MEAS 24000                    /* 0.5 s: 500 cycles of 1 kHz */

static double out[N_MEAS];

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
    double a = uni(), b = uni();

    return sqrt(-2.0 * log(a)) * cos(2.0 * M_PI * b);
}

/* rx_nfm with @bw (the 21 word's width) on an FM signal: a 1 kHz tone at
 * @dev Hz, the carrier @off Hz from the tuned frequency, amplitude 0.25,
 * and complex noise of @sigma (I and Q each); its audio into out[] */
static void receive(double bw, double dev, double off, double sigma)
{
    struct rx_setup s = { RX_FM, 0.0f, 0.0f, 0.0f, 0.0f, LP_SHARP };
    double ph = 0.0;
    int n;

    s.lo = (float)(-0.5 * bw);
    s.hi = (float)(0.5 * bw);
    rx_nfm.reset(&s);
    for (n = 0; n < N_SKIP + N_MEAS; n++) {
        struct rx_frame f = { 0, 0, 0, 0 };
        double i, q;
        float a;

        ph += 2.0 * M_PI * (off + dev * cos(2.0 * M_PI * 1000.0 * n / 48000.0)) / 48000.0;
        if (ph > M_PI)
            ph -= 2.0 * M_PI;
        /* rx_iq takes I - jQ: Q of the opposite sign makes +off */
        i = 0.25 * cos(ph) + sigma * gauss();
        q = -0.25 * sin(ph) + sigma * gauss();
        f.i = (int)(i * 2147483647.0);
        f.q = (int)(q * 2147483647.0);
        a = rx_nfm.frame(&f);
        if (n >= N_SKIP)
            out[n - N_SKIP] = a;
    }
}

/* out[]'s 1 kHz tone fitted (with DC) by least squares; the rest's power
 * against the tone's, dB */
static double thd_n_db(void)
{
    double c = 0.0, s = 0.0, m = 0.0, rest = 0.0;
    int n;

    for (n = 0; n < N_MEAS; n++) {
        double w = 2.0 * M_PI * 1000.0 * n / 48000.0;

        c += out[n] * cos(w);
        s += out[n] * sin(w);
        m += out[n];
    }
    c *= 2.0 / N_MEAS;                  /* whole cycles: the sums are orthogonal */
    s *= 2.0 / N_MEAS;
    m /= N_MEAS;
    for (n = 0; n < N_MEAS; n++) {
        double w = 2.0 * M_PI * 1000.0 * n / 48000.0;
        double e = out[n] - m - c * cos(w) - s * sin(w);

        rest += e * e;
    }
    rest /= N_MEAS;
    return 10.0 * log10(rest / (0.5 * (c * c + s * s)) + 1e-30);
}

/* the channel filter's noise bandwidth for width @bw, Hz: complex white
 * noise through nfm.c's own lp_i (as reset() made it) */
static double noise_bw(double bw)
{
    struct rx_setup s = { RX_FM, 0.0f, 0.0f, 0.0f, 0.0f, LP_SHARP };
    double in = 0.0, got = 0.0;
    int n;

    s.lo = (float)(-0.5 * bw);
    s.hi = (float)(0.5 * bw);
    rx_nfm.reset(&s);
    for (n = 0; n < 4800 + 192000; n++) {
        double x = gauss(), y = gauss();
        float a = lp_run(&lp_i, (float)x), b = lp_run(&lp_q, (float)y);

        if (n < 4800)
            continue;
        in += x * x + y * y;
        got += (double)a * a + (double)b * b;
    }
    return got / in * 48000.0;
}

int main(void)
{
    static const double widths[] = { 15000.0, 10000.0, 7000.0 };
    double d0, d15, nb;
    unsigned k;

    /* FIL1 (15 kHz), FM at 5 kHz deviation: on frequency, and 1.5 kHz
     * off (a station off frequency, or the radio's own error). The old
     * filter: -29.5 and -23 dB; the soft one -35 and -28 */
    receive(15000.0, 5000.0, 0.0, 0.0);
    d0 = thd_n_db();
    receive(15000.0, 5000.0, 1500.0, 0.0);
    d15 = thd_n_db();
    printf("FIL1 15 kHz, 1 kHz at 5 kHz deviation: THD+N %.1f dB on frequency, %.1f dB 1.5 kHz off\n", d0, d15);
    CHECK(d0 < -34.0);
    CHECK(d15 < -27.0);

    /* the speech-level deviation, 3 kHz: no worse than the old filter's
     * -40.5 and -28 dB (the new: -43, -34) */
    receive(15000.0, 3000.0, 0.0, 0.0);
    d0 = thd_n_db();
    receive(15000.0, 3000.0, 1500.0, 0.0);
    d15 = thd_n_db();
    printf("FIL1 15 kHz, 1 kHz at 3 kHz deviation: THD+N %.1f dB on frequency, %.1f dB 1.5 kHz off\n", d0, d15);
    CHECK(d0 < -40.0);
    CHECK(d15 < -30.0);

    /* FIL2 (10 kHz), FM-N's 2.5 kHz deviation */
    receive(10000.0, 2500.0, 0.0, 0.0);
    d0 = thd_n_db();
    receive(10000.0, 2500.0, 1500.0, 0.0);
    d15 = thd_n_db();
    printf("FIL2 10 kHz, 1 kHz at 2.5 kHz deviation: THD+N %.1f dB on frequency, %.1f dB 1.5 kHz off\n", d0, d15);

    /* shown, not checked: a weak signal at 6, 8 and 12 dB carrier to
     * noise in 15 kHz (noise 2 sigma^2 x 15/48 of the carrier's 0.0625),
     * 3 kHz deviation; the tone against all the rest (SINAD), the rest's
     * power averaged over 8 runs of 0.5 s. Near the threshold the soft
     * filter's slightly wider noise costs a little: the old filter gave
     * 9.0, 18.5 and 25.6 dB here, the soft one 7.0, 17.1 and 25.6, about
     * 0.4 dB more C/N for the same 12 dB SINAD. FIL2 at FM-N's 2.5 kHz
     * deviation, above: -34.8 and -20.5 dB before, -36.6 and -25.1 now */
    {
        static const double cn[] = { 6.0, 8.0, 12.0 };
        unsigned j;
        int r;

        for (j = 0; j < sizeof cn / sizeof cn[0]; j++) {
            double rest = 0.0;

            for (r = 0; r < 8; r++) {
                receive(15000.0, 3000.0, 0.0, sqrt(0.0625 / pow(10.0, cn[j] / 10.0) / (2.0 * 15000.0 / 48000.0)));
                rest += pow(10.0, thd_n_db() / 10.0);
            }
            printf("FIL1, 3 kHz deviation, %.0f dB C/N: SINAD %.1f dB\n", cn[j], -10.0 * log10(rest / 8.0));
        }
    }

    /* the weak signal: the filter lets through about the width's noise,
     * as before (the old one +0.3 dB, the soft one +0.5 dB), so the
     * threshold and the empty channel's hiss stay where they were */
    for (k = 0; k < sizeof widths / sizeof widths[0]; k++) {
        nb = noise_bw(widths[k]);
        printf("width %.0f Hz: the channel filter's noise bandwidth %.0f Hz (%+.2f dB)\n",
               widths[k], nb, 10.0 * log10(nb / widths[k]));
        CHECK(fabs(10.0 * log10(nb / widths[k])) < 0.75);
    }
    return check_done("test_nfm_distortion");
}
