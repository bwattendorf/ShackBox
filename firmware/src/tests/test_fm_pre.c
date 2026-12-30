/* fm_pre: FM's transmit audio response (#117), src/dsp/tx.c on the host
 * (as test_fm_tx builds it): the 750 us pre-emphasis and the microphone
 * high-pass, measured as deviation from the transmit IF.
 *
 * Before (bench-1223): p = 3 (a - 0.9 a[n-1]), a zero at 806 Hz: about
 * +5.4 dB off the 750 us curve at 300 Hz (against 1 kHz), nothing under
 * the voice band cut (100 Hz only the curve's own 12.8 dB under 1 kHz),
 * and a full-scale 1 kHz tone 2.39 kHz deviation.
 *
 * Checked:
 * - the deviation's fundamental for a quiet tone (1/32 full scale: no
 *   clipping) from 300 to 3000 Hz, against 1 kHz, within 1 dB of the
 *   750 us curve, sqrt(1 + (f / 212.2)^2), FM and FM-N alike;
 * - 100 Hz at least 15 dB under 1 kHz, and at least 15 dB under the
 *   curve there (the high-pass's own share: CTCSS's room); 200 Hz
 *   under the curve too;
 * - a full-scale 1 kHz tone (7E 01 7FFF): 3 kHz deviation (FM-N 1.5),
 *   -0.1 .. +0.6 dB (the 3 kHz low-pass's ripple);
 * - overdrive (7E 04 7FFF, 8 x full scale) from 100 Hz to 5 kHz: the
 *   peak deviation never past 5 kHz (FM-N 2.5 kHz). */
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

/* the seams: the digital voice modes' transmitter (armlink.c) */
void link_tx_start(void) {}
int link_tx_on;
float link_tx(float mic) { return 0.0f; }
float link_tx_audio(float mic) { return 0.0f; }

#define N_SETTLE 9600                   /* 200 ms: the ramp, the filters */
#define N_MEAS 48000                    /* then 1 s: whole cycles of every tone */

static double fr[N_MEAS];               /* the instantaneous frequency, Hz */

static void tx_off(int mode)
{
    float i, q;
    int k;

    for (k = 0; k < 2 * RAMP_N; k++)
        tx_frame(0, mode, 0.0f, &i, &q);
}

/* @mode keyed with 7E tt LLLL = @test and the tone @hz; the deviation's
 * fundamental at @hz into *fund (Hz, peak), the largest |deviation| back */
static double run(int mode, int test, int hz, double *fund)
{
    double top = 0.0, pr = 0.0, pj = 0.0, c = 0.0, s = 0.0;
    float i, q;
    int t;

    tx_off(mode);
    tx_test(test);
    tx_tone(hz);
    for (t = 0; t < N_SETTLE + N_MEAS; t++) {
        tx_frame(1, mode, 0.0f, &i, &q);
        if (t >= N_SETTLE) {
            double re = i, im = -q;     /* the true baseband */

            if (t > N_SETTLE) {
                double xr = re * pr + im * pj, xi = im * pr - re * pj;

                fr[t - N_SETTLE] = atan2(xi, xr) * 48000.0 / (2.0 * M_PI);
            }
            pr = re;
            pj = im;
        }
    }
    fr[0] = fr[1];
    for (t = 0; t < N_MEAS; t++) {
        double w = 2.0 * M_PI * hz * t / 48000.0;

        c += fr[t] * cos(w);
        s += fr[t] * sin(w);
        if (fabs(fr[t]) > top)
            top = fabs(fr[t]);
    }
    *fund = 2.0 * sqrt(c * c + s * s) / N_MEAS;
    tx_off(mode);
    tx_test(0x7E000000);
    return top;
}

static double curve_db(double f)
{
    return 10.0 * log10(1.0 + (f / 212.2) * (f / 212.2));
}

int main(void)
{
    static const int hz[] = { 300, 400, 500, 700, 1000, 1500, 2000, 2500, 2700, 3000 };
    static const int over[] = { 100, 200, 300, 500, 700, 1000, 1500, 2000, 2500, 3000, 3500, 4000, 5000 };
    int modes[2] = { RX_FM, RX_FMN };
    double most[2] = { 5000.0, 2500.0 };
    double ref, f, top, d, d100;
    unsigned m, k;

    for (m = 0; m < 2; m++) {
        const char *name = modes[m] == RX_FM ? "FM" : "FM-N";

        run(modes[m], 0x7E010400, 1000, &ref);       /* 1/32 full scale */
        for (k = 0; k < sizeof hz / sizeof hz[0]; k++) {
            run(modes[m], 0x7E010400, hz[k], &f);
            d = 20.0 * log10(f / ref) - (curve_db(hz[k]) - curve_db(1000.0));
            printf("%s %4d Hz: %.1f dB against 1 kHz, %+.2f dB off the 750 us curve\n",
                   name, hz[k], 20.0 * log10(f / ref), d);
            CHECK(fabs(d) <= 1.0);
        }
        run(modes[m], 0x7E010400, 100, &f);
        d100 = 20.0 * log10(f / ref);
        d = d100 - (curve_db(100.0) - curve_db(1000.0));
        printf("%s  100 Hz: %.1f dB against 1 kHz, %.1f dB under the curve\n", name, d100, -d);
        CHECK(d100 <= -15.0);
        CHECK(d <= -15.0);
        run(modes[m], 0x7E010400, 200, &f);
        d = 20.0 * log10(f / ref) - (curve_db(200.0) - curve_db(1000.0));
        printf("%s  200 Hz: %.1f dB under the curve\n", name, -d);
        CHECK(d < -1.0);

        /* full scale, 1 kHz: 0.6 of the most, 3 kHz (FM-N 1.5 kHz) */
        top = run(modes[m], 0x7E017FFF, 1000, &f);
        printf("%s 1 kHz at full scale: deviation %.0f Hz (peak %.0f)\n", name, f, top);
        CHECK(f > 0.99 * 0.6 * most[m] && f < 1.07 * 0.6 * most[m]);

        /* overdrive: never past the most */
        for (k = 0; k < sizeof over / sizeof over[0]; k++) {
            top = run(modes[m], 0x7E047FFF, over[k], &f);
            printf("%s %4d Hz at 8 x full scale: peak deviation %.0f Hz (most %.0f)\n",
                   name, over[k], top, most[m]);
            CHECK(top <= most[m] + 1.0);
        }
    }
    return check_done("test_fm_pre");
}
