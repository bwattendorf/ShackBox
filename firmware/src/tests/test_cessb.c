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

/* like speech, with a hole at 1400..1600 Hz: tones 10 Hz apart in random
 * phases, in syllables, its peak 1. What fills the hole is distortion */
static void comb_make(void)
{
    static const double phase[230] = {
        0.6229, 0.7418, 0.7952, 0.9425, 0.7399, 0.9223, 0.0290, 0.4656, 0.9434, 0.6490, 0.9009, 0.1132,
        0.4691, 0.2466, 0.5438, 0.5739, 0.0131, 0.2167, 0.2795, 0.9163, 0.7657, 0.1596, 0.7971, 0.1388,
        0.6175, 0.1267, 0.0018, 0.8714, 0.2095, 0.2155, 0.9824, 0.8724, 0.2893, 0.9615, 0.5392, 0.6778,
        0.2048, 0.9410, 0.6906, 0.9666, 0.8937, 0.2988, 0.3612, 0.1660, 0.1457, 0.0651, 0.3014, 0.6031,
        0.0034, 0.6779, 0.3379, 0.3100, 0.8185, 0.4807, 0.3158, 0.4812, 0.7047, 0.0570, 0.9751, 0.0229,
        0.7498, 0.8449, 0.0181, 0.7877, 0.3662, 0.5785, 0.0091, 0.0467, 0.1809, 0.9552, 0.1965, 0.7557,
        0.9297, 0.9420, 0.3444, 0.3548, 0.5247, 0.7756, 0.1081, 0.7484, 0.7972, 0.8597, 0.0366, 0.9458,
        0.0912, 0.3407, 0.6108, 0.9181, 0.3400, 0.9242, 0.5451, 0.3125, 0.3168, 0.1775, 0.0782, 0.1489,
        0.6892, 0.9967, 0.1615, 0.0486, 0.9867, 0.5335, 0.4059, 0.2373, 0.5940, 0.8263, 0.4557, 0.4218,
        0.0557, 0.9161, 0.0327, 0.4936, 0.8384, 0.1306, 0.7317, 0.9498, 0.6304, 0.7880, 0.1066, 0.4346,
        0.1492, 0.8447, 0.2948, 0.4532, 0.9993, 0.8523, 0.9760, 0.4535, 0.4882, 0.7295, 0.4790, 0.2910,
        0.4038, 0.1465, 0.3770, 0.9884, 0.9598, 0.6270, 0.4993, 0.3385, 0.0891, 0.2723, 0.7820, 0.8674,
        0.3613, 0.7860, 0.7749, 0.6946, 0.6640, 0.7596, 0.3634, 0.7045, 0.2809, 0.4857, 0.7697, 0.6909,
        0.2939, 0.9455, 0.6497, 0.5807, 0.0116, 0.5470, 0.2507, 0.6716, 0.4629, 0.8167, 0.6474, 0.7976,
        0.3479, 0.6441, 0.7378, 0.8282, 0.3500, 0.8429, 0.8699, 0.6883, 0.9761, 0.9565, 0.5181, 0.5293,
        0.1662, 0.8366, 0.9374, 0.4772, 0.6914, 0.7197, 0.7304, 0.1718, 0.7804, 0.5808, 0.6656, 0.4208,
        0.6237, 0.7747, 0.6369, 0.7204, 0.0276, 0.1600, 0.4411, 0.6501, 0.2190, 0.6860, 0.6309, 0.0419,
        0.4716, 0.2262, 0.0541, 0.1335, 0.3174, 0.1815, 0.1934, 0.0357, 0.4653, 0.3803, 0.6118, 0.5902,
        0.2378, 0.9032, 0.0007, 0.4054, 0.2785, 0.4100, 0.1151, 0.8314, 0.3739, 0.0361, 0.6136, 0.0948,
        0.5452, 0.3394,
    };
    double top = 0;

    for (int n = 0; n < N; n++) {
        double x = 0, s = sin(M_PI * 3.1 * n / 48000);

        for (int k = 0; k < 230; k++)
            if (k < 100 || k > 120)
                x += sin(2 * M_PI * ((400 + 10.0 * k) * n / 48000 + phase[k]));
        voice[n] = (float)(x * s * s);
        if (fabs(voice[n]) > top)
            top = fabs(voice[n]);
    }
    for (int n = 0; n < N; n++)
        voice[n] /= (float)top;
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
    /* loud sound (#217): the level is held ahead of the clipping, so the
     * distortion stays where it is and speech keeps its gain */
    for (int db = 12; db <= 30; db += 6) {
        double a = pow(10, db / 20.0);

        run(RX_USB, 0, a, 0, &off);
        p = run(RX_USB, 0x200, a, 0, &on);
        printf("voice %+d dB: average %+.2f dB\n", db, 10 * log10(on / off));
        CHECK(p <= CEIL_ * 1.0001);
        CHECK(on > off);
        gain[0] = 10 * log10(on / off);
        if (db == 12)
            CHECK(gain[0] > 1.0);
    }
    comb_make();
    for (int db = 12; db <= 30; db += 6) {
        double hole;

        p = run(RX_USB, 0x200, pow(10, db / 20.0), 0, &on);
        hole = band(1430, 1570);
        printf("speech-like %+d dB: the hole %.1f dB\n", db, hole);
        CHECK(p <= CEIL_ * 1.0001);
        CHECK(hole < -23);
        CHECK(band(3100, 6000) < -55);
    }
    voice_make();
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
