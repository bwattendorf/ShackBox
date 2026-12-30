/* fm_tx: the SHARC's FM transmitter on the host (src/dsp/tx.c, with
 * filt.c and the parts tx.c calls, as test_ssb_tx builds it), its peak
 * deviation measured from the transmit IF it makes.
 *
 * Found 2026-12-23 (review of the FM path, a model of tx.c): FM's audio
 * is pre-emphasised (x3, a zero at 806 Hz), clipped to +-1, then goes
 * through the 3 kHz elliptic low-pass, whose ringing on a clipped wave
 * took the peak deviation past 5 kHz, the design's most (FM-N 2.5 kHz):
 * 8.4 kHz here with the 7E 04 test at 7FFF (a 1 kHz tone at 8 x full
 * scale; the model's 7.6 kHz was at 4 x). Loud speech into the
 * microphone clips the same way. The fix: the filter's output held to
 * +-1 as well (tx.c).
 *
 * Measured: the instantaneous frequency, the angle of z[n] conj(z[n-1])
 * of the true baseband z (the FPGA gets its conjugate), after the
 * ramp-up and the filters settled, over 0.5 s; and the share of the
 * power outside +-12.5 kHz (a 25 kHz channel's edge). The clamp clips
 * the filter's overshoot, which makes products of its own: for some
 * tones that share rises (2 kHz at 8 x: -42.6 dB before, -38.1 after;
 * FM-N 3 kHz at 4 x: -66.7, -42.8), for the worst it falls with the
 * deviation (1 kHz at 8 x: -32.3, -44.5; 2.5 kHz at 8 x: -31.2,
 * -35.9). Checked: every case below -35 dB, which the worst two were
 * not before. */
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

#define N_SETTLE 4800                   /* 100 ms: the ramp and the filters */
#define N_MEAS 24000                    /* then 0.5 s */
#define N_DFT 4096                      /* 11.7 Hz bins for the spectrum */

static double zr[N_MEAS], zj[N_MEAS];

static void tx_off(int mode)
{
    float i, q;
    int k;

    for (k = 0; k < 2 * RAMP_N; k++)
        tx_frame(0, mode, 0.0f, &i, &q);
}

/* @mode keyed with the test word @test (7E tt LLLL) and the tone @hz
 * (7D); z into zr, zj. Returns the largest |instantaneous frequency|,
 * Hz. */
static double run(int mode, int test, int hz)
{
    double top = 0.0;
    float i, q;
    int t;

    tx_off(mode);
    tx_test(test);
    tx_tone(hz);
    for (t = 0; t < N_SETTLE + N_MEAS; t++) {
        tx_frame(1, mode, 0.0f, &i, &q);
        if (t >= N_SETTLE) {
            zr[t - N_SETTLE] = i;
            zj[t - N_SETTLE] = -q;      /* the true baseband */
        }
    }
    for (t = 1; t < N_MEAS; t++) {
        double re = zr[t] * zr[t - 1] + zj[t] * zj[t - 1];
        double im = zj[t] * zr[t - 1] - zr[t] * zj[t - 1];
        double f = fabs(atan2(im, re)) * 48000.0 / (2.0 * M_PI);

        if (f > top)
            top = f;
    }
    tx_off(mode);
    tx_test(0x7E000000);
    return top;
}

/* an in-place radix-2 FFT of N_DFT points */
static void fft(double *re, double *im)
{
    int i, j, k, len;

    for (i = 1, j = 0; i < N_DFT; i++) {
        int bit = N_DFT >> 1;

        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            double t = re[i];

            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (len = 2; len <= N_DFT; len <<= 1)
        for (i = 0; i < N_DFT; i += len)
            for (k = 0; k < len / 2; k++) {
                double a = -2.0 * M_PI * k / len, c = cos(a), s = sin(a);
                double *ur = re + i + k, *ui = im + i + k;
                double *vr = ur + len / 2, *vi = ui + len / 2;
                double tr = *vr * c - *vi * s, ti = *vr * s + *vi * c;

                *vr = *ur - tr;
                *vi = *ui - ti;
                *ur += tr;
                *ui += ti;
            }
}

/* the share of z's power more than @hz from the carrier, dB: averaged
 * Hann-windowed FFTs of N_DFT, from the last run() */
static double outside_db(double hz)
{
    static double re[N_DFT], im[N_DFT];
    double out = 0.0, all = 0.0;
    int blk, k, n;

    for (blk = 0; blk + N_DFT <= N_MEAS; blk += N_DFT) {
        for (n = 0; n < N_DFT; n++) {
            double w = 0.5 - 0.5 * cos(2.0 * M_PI * n / N_DFT);

            re[n] = w * zr[blk + n];
            im[n] = w * zj[blk + n];
        }
        fft(re, im);
        for (k = 0; k < N_DFT; k++) {
            double f = (k < N_DFT / 2 ? k : k - N_DFT) * 48000.0 / N_DFT;
            double p = re[k] * re[k] + im[k] * im[k];

            all += p;
            if (fabs(f) > hz)
                out += p;
        }
    }
    return 10.0 * log10(out / all + 1e-30);
}

int main(void)
{
    static const struct { int mode, test, hz; double dev; const char *what; } c[] = {
        { RX_FM, 0x7E047FFF, 1000, 5000.0, "FM, 1 kHz at 8 x full scale (7E 04 7FFF)" },
        { RX_FM, 0x7E044000, 3000, 5000.0, "FM, 3 kHz at 4 x full scale (7E 04 4000)" },
        { RX_FM, 0x7E047FFF, 300, 5000.0, "FM, 300 Hz at 8 x full scale" },
        { RX_FM, 0x7E047FFF, 2000, 5000.0, "FM, 2 kHz at 8 x full scale" },
        { RX_FM, 0x7E047FFF, 2500, 5000.0, "FM, 2.5 kHz at 8 x full scale" },
        { RX_FM, 0x7E044000, 1500, 5000.0, "FM, 1.5 kHz at 4 x full scale" },
        { RX_FMN, 0x7E047FFF, 1000, 2500.0, "FM-N, 1 kHz at 8 x full scale" },
        { RX_FMN, 0x7E044000, 3000, 2500.0, "FM-N, 3 kHz at 4 x full scale" },
    };
    double f, acp;
    unsigned k;

    for (k = 0; k < sizeof c / sizeof c[0]; k++) {
        f = run(c[k].mode, c[k].test, c[k].hz);
        acp = outside_db(12500.0);
        printf("%s: peak deviation %.0f Hz (most %.0f), power beyond 12.5 kHz %.1f dB\n",
               c[k].what, f, c[k].dev, acp);
        /* never past the design's deviation (1 Hz for the float32 phase) */
        CHECK(f <= c[k].dev + 1.0);
        /* off a 25 kHz channel's edge, 12.5 kHz out, at most 1/3000 of
         * the power (FM 5 kHz at 3 kHz audio: Carson's 16 kHz, +-8 kHz;
         * see the top for the figures before and after the clamp) */
        CHECK(acp < -35.0);
    }

    /* at full scale nothing is clipped: a 1 kHz tone (7E 01 7FFF)
     * deviates by the pre-emphasis' gain there times the low-pass's, 0
     * to +0.5 dB (its ripple; filt.c sets 1 at DC): -0.1 .. +0.6 dB.
     * The gain was 0.478 (x 3, a zero at 806 Hz: 2.39 kHz); since the
     * 750 us pre-emphasis (#117, tx.c fm_pre) 0.6: 3 kHz
     * (tests/test_fm_pre.c has the curve) */
    f = run(RX_FM, 0x7E017FFF, 1000);
    printf("FM, 1 kHz at full scale (7E 01 7FFF): peak deviation %.0f Hz\n", f);
    CHECK(f > 0.99 * 5000.0 * 0.6 && f < 1.07 * 5000.0 * 0.6);
    return check_done("test_fm_tx");
}
