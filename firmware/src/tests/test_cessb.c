/* cessb: controlled-envelope SSB (dsp/cessb.c) in the SHARC's transmitter
 * (dsp/tx.c), on the PC, a made-up voice through the microphone's way.
 *
 * What must hold: off, not a bit is different; on, the peak is still the
 * limiter's ceiling (the ALC's peak), the average is higher at that peak,
 * nothing new comes outside the TX bandwidth nor on the other sideband, a
 * signal that is not over full scale goes through as it is, and the data
 * modes' sound, DSB, AM and FM never go through it. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/fmath.c"
#include "../dsp/txlim.c"
#include "../dsp/txsrc.c"
#include "../dsp/cwkey.c"
#include "../dsp/txeq.c"
#include "../dsp/tx.c"
#undef PI
#include "../dsp/cessb.c"

void link_tx_start(void) {}
int link_tx_on;
float link_tx(float mic) { return 0.0f; }
float link_tx_audio(float mic) { return mic; }

#define N 192000                        /* 4 s */
#define LATE 9600                       /* measured from here */
static double zr[N], zj[N];
static float voice[N];
#define CEIL_ 0.1

/* pulses at a wandering pitch through three formants, in syllables; its
 * peak 1 after MIC_GAIN */
static void voice_make(void)
{
    double ph = 0, y1[3] = { 0 }, y2[3] = { 0 }, top = 0;
    static const double fmt[3] = { 600, 1300, 2400 }, bw[3] = { 90, 120, 180 }, lvl[3] = { 1, 0.6, 0.4 };

    for (int n = 0; n < N; n++) {
        double t = n / 48000.0, x = 0, s = 0, syl = sin(M_PI * t * 3.1);

        ph += (120 + 25 * sin(2 * M_PI * 0.7 * t) + 8 * sin(2 * M_PI * 5 * t)) / 48000.0;
        if (ph >= 1) {
            ph -= 1;
            x = 1;
        }
        for (int k = 0; k < 3; k++) {
            double r = exp(-M_PI * bw[k] / 48000), f = fmt[k] * (1 + 0.25 * sin(2 * M_PI * (0.9 + 0.4 * k) * t));
            double y = x + 2 * r * cos(2 * M_PI * f / 48000) * y1[k] - r * r * y2[k];

            y2[k] = y1[k];
            y1[k] = y;
            s += lvl[k] * y;
        }
        voice[n] = (float)(s * syl * syl);
        if (fabs(voice[n]) > top)
            top = fabs(voice[n]);
    }
    for (int n = 0; n < N; n++)
        voice[n] /= (float)top;
}

/* @a the sound's level after MIC_GAIN; @w the 6A word's low bits; @f 0 the
 * voice, else a tone; the peak and the mean power */
static double run(int mode, int w, double a, double f, double *mean)
{
    double top = 0, sum = 0;
    float i0, q0;

    tx_peak((int)(CEIL_ * 32768));
    tx_comp(0x6A000000 | w);
    for (int n = 0; n < 480; n++)       /* the last one's end */
        tx_frame(0, mode, 0.0f, &i0, &q0);
    for (int n = 0; n < N; n++) {
        double x = f ? sin(2 * M_PI * f * n / 48000) : voice[n];

        tx_frame(1, mode, (float)(a * x / 10), &i0, &q0);
        zr[n] = i0;
        zj[n] = -q0;
        if (n >= LATE) {
            double p = zr[n] * zr[n] + zj[n] * zj[n];

            sum += p;
            if (p > top)
                top = p;
        }
    }
    *mean = sum / (N - LATE);
    return sqrt(top);
}

/* the power from @lo to @hi Hz, of the mean power, dB (Welch, 8192 points, Hann^2) */
static double band(double lo, double hi)
{
    enum { M = 8192 };
    static double c[M], s[M], w[M];
    double in = 0, all = 0;

    for (int k = 0; k < M; k++) {
        c[k] = cos(2 * M_PI * k / M);
        s[k] = sin(2 * M_PI * k / M);
        w[k] = 0.35875 - 0.48829 * c[k] + 0.14128 * cos(4 * M_PI * k / M) - 0.01168 * cos(6 * M_PI * k / M);
    }
    for (int b = (int)(lo / 48000 * M); b <= (int)(hi / 48000 * M); b++)
        for (int o = LATE; o + M <= N; o += M * 4) {
            double r = 0, j = 0;

            for (int n = 0; n < M; n++) {
                int k = (int)(((long)b * n % M + M) % M);
                double x = zr[o + n] * w[n], y = zj[o + n] * w[n];

                r += x * c[k] + y * s[k];
                j += y * c[k] - x * s[k];
            }
            in += r * r + j * j;
        }
    for (int o = LATE; o + M <= N; o += M * 4)
        for (int n = 0; n < M; n++)
            all += (zr[o + n] * zr[o + n] + zj[o + n] * zj[o + n]) * w[n] * w[n];
    return 10 * log10(in / (all * M) + 1e-30);
}

int main(void)
{
    double off, on, p, gain[2];

    voice_make();
    tx_tbw(0x19);
    for (int m = 0; m < 2; m++) {       /* USB, and LSB the other way round */
        int mode = m ? RX_LSB : RX_USB, sg = m ? -1 : 1;

        for (int l = 0; l < 2; l++) {   /* COMP off, speech at full scale and 6 dB over; then COMP 5 */
            int c = l ? 0x105 : 0;
            double a = 2.0, was, out[2];

            p = run(mode, c, a, 0, &off);
            CHECK(p <= CEIL_ * 1.0001);
            out[0] = m ? band(-6000, -3100) : band(3100, 6000);
            p = run(mode, c | 0x200, a, 0, &on);
            CHECK(p <= CEIL_ * 1.0001);
            CHECK(p > CEIL_ * 0.98);
            out[1] = m ? band(-6000, -3100) : band(3100, 6000);
            was = 10 * log10(on / off);
            gain[l] = was;
            printf("%s COMP %s: average %+.2f dB at the same peak (%.1f -> %.1f dB under it); 3.1-6 kHz %.1f -> %.1f dB, other sideband %.1f dB\n",
                   m ? "LSB" : "USB", l ? "5" : "off", was, -10 * log10(off / CEIL_ / CEIL_), -10 * log10(on / CEIL_ / CEIL_), out[0], out[1],
                   sg > 0 ? band(-4000, -150) : band(150, 4000));
            CHECK(out[1] < -55 && out[1] < out[0] + 3);
            CHECK((sg > 0 ? band(-4000, -150) : band(150, 4000)) < -50);
        }
        CHECK(gain[0] > 1.0 && gain[1] > 1.0);
    }
    /* under full scale: the same signal, later */
    p = run(RX_USB, 0, 0.5, 1000, &off);
    p = run(RX_USB, 0x200, 0.5, 1000, &on);
    CHECK(fabs(10 * log10(on / off)) < 0.05);
    CHECK(band(1100, 4000) < -70 && band(-4000, 900) < -70);
    for (int f = 350; f <= 2650; f += 460) {    /* the passband flat */
        run(RX_USB, 0, 0.5, f, &off);
        run(RX_USB, 0x200, 0.5, f, &on);
        CHECK(fabs(10 * log10(on / off)) < 0.2);
    }
    /* never: DSB, AM, FM, and the ARM's sound */
    static const int other[] = { RX_DSB, RX_AM, RX_FM };
    for (int k = 0; k < 3; k++) {
        run(other[k], 0, 2, 0, &off);      /* twice: the high-pass starts the same */
        run(other[k], 0, 2, 0, &off);
        run(other[k], 0x200, 2, 0, &on);
        CHECK(off == on);
    }
    data_src = 1;
    run(RX_USB, 0, 20, 0, &off);
    run(RX_USB, 0, 20, 0, &off);
    run(RX_USB, 0x200, 20, 0, &on);
    CHECK(off == on);
    CHECK_EQ(lim_guard_hits, 0);
    return check_done("test_cessb");
}
