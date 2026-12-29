/* wfm_deemph: WFM's de-emphasis, 75 us or 50 us (src/dsp/wfm.c), chosen by
 * the ARM's word 5D 01 00 0v (src/dsp/rxopt.c), on the host in float32 as
 * the SHARC computes it.
 *
 * The whole WFM machine (stock FPGA's 48 kHz demodulated audio: the DC
 * blocker, the de-emphasis, the 15 kHz low-pass) is fed real tones; the
 * steady output's level over its level at 200 Hz is its response.
 * Checked, for each time constant tau, against the analog RC
 * 1 / (1 + j 2 pi f tau) that broadcast pre-emphasis assumes:
 *   - the -3 dB corner within 5 % of 1 / (2 pi tau) (2122 Hz, 3183 Hz);
 *     the one-pole filter is the RC's impulse response sampled (its own
 *     corner 0.6 % and 1.3 % high), and the low-pass's 0.1 dB ripple moves
 *     the whole chain's by about 2 % more (measured: +2.2 %, +3.2 %);
 *   - at 15 kHz, the end of broadcast audio, within 2 dB of the RC's
 *     -17.1 dB (75 us) and -13.7 dB (50 us); the sampled filter falls a
 *     little less steeply near half the sample rate (about 1.5 dB), and the
 *     elliptic low-pass's 0.1 dB ripple ends there;
 *   - 75 us at the start, before any word; 50 us after 5D 01 00 01; 75 us
 *     again after 5D 01 00 00; another option's word changes nothing, and
 *     neither does a reset (a mode change).
 * The figures are printed. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/rds.c"
#include "../dsp/wfm.c"
#include "../dsp/tpf.c"
#include "../dsp/mon.c"
#include "../dsp/rxf.c"
#include "../dsp/rxopt.c"

int rx_ours;                            /* main.c's: stock's FPGA formats */

#define RATE 48000.0
#define AMP 0.25

static double db(double x)
{
    return 20.0 * log10(x + 1e-30);
}

/* the machine's steady gain at f Hz, a real tone of AMP full scale */
static double gain(double f)
{
    struct rx_frame fr = { 0, 0, 0, 0 };
    struct rx_setup s = { RX_WFM, 0.0f, 0.0f, 0.0f, 0.0f, 0 };
    int settle = (int)(0.25 * RATE), len = (int)(0.2 * RATE), n;
    double e = 0.0;

    rx_wfm.reset(&s);
    for (n = 0; n < settle + len; n++) {
        float y;

        fr.fm = (int)(AMP * sin(2.0 * M_PI * f * n / RATE) * 2147483648.0);
        y = rx_wfm.frame(&fr);
        if (n >= settle)
            e += (double)y * y;
    }
    return sqrt(e / len) / (AMP / sqrt(2.0));
}

/* the frequency where the response is 3 dB under its level at 200 Hz */
static double corner(void)
{
    double ref = gain(200.0), lo = 500.0, hi = 8000.0;
    int k;

    for (k = 0; k < 30; k++) {
        double mid = 0.5 * (lo + hi);

        if (db(gain(mid) / ref) > -3.0103)
            lo = mid;
        else
            hi = mid;
    }
    return 0.5 * (lo + hi);
}

/* the RC's level at f Hz, dB */
static double rc_db(double tau, double f)
{
    double w = 2.0 * M_PI * f * tau;

    return -10.0 * log10(1.0 + w * w);
}

static void check_tau(const char *what, double tau)
{
    double c = corner(), want = 1.0 / (2.0 * M_PI * tau);
    double at15 = db(gain(15000.0) / gain(200.0)), rc15 = rc_db(tau, 15000.0);

    printf("%s: -3 dB at %.0f Hz (RC %.0f Hz, %+.2f %%); 15 kHz %.2f dB (RC %.2f dB)\n",
           what, c, want, 100.0 * (c - want) / want, at15, rc15);
    CHECK(fabs(c - want) < 0.05 * want);
    CHECK(fabs(at15 - rc15) < 2.0);
}

int main(void)
{
    check_tau("75 us at the start", 75e-6);
    rxopt_word(0x5D010001);             /* 50 us */
    check_tau("50 us (5D 01 00 01)", 50e-6);
    rxopt_word(0x5D020001);             /* another option: no change */
    check_tau("50 us after another option's word", 50e-6);
    rxopt_word(0x5D010000);             /* 75 us again */
    check_tau("75 us (5D 01 00 00)", 75e-6);
    /* the two are apart: 50 us lets more of 5 kHz through (by 2.8 dB) */
    {
        double g75 = db(gain(5000.0) / gain(200.0)), g50;

        rxopt_word(0x5D010001);
        g50 = db(gain(5000.0) / gain(200.0));
        printf("5 kHz: 75 us %.2f dB, 50 us %.2f dB\n", g75, g50);
        CHECK(g50 - g75 > 2.0);
    }
    return check_done("test_wfm_deemph");
}
