/* The listening filters (src/dsp/rxf.c) and the auto notch (src/dsp/anf.c)
 * on the host, in float32 as the SHARC runs them, on made-up audio (#145,
 * #159).
 *
 * Checked:
 *   - the manual notch: a steady tone at its pitch 40 dB down or more, one
 *     an octave away within 1 dB, for each width and several pitches; only
 *     in SSB, DSB, ISB, CW and AM; a pitch out of range is off;
 *   - the CW peak: the pitch within 0.5 dB, 500 Hz off 7, 12 and 18 dB down
 *     or more by width; it follows CW PITCH; only in CW and CW-R;
 *   - bass and treble: 60 Hz and 12 kHz moved by the steps' dB within
 *     0.5 dB, 0 0 the audio bit for bit; past the ends held; three channels apart;
 *   - the auto notch: a steady tone 20 dB down or more after 3 s, a
 *     speech-like sound within 2 dB and a correlation above 0.9, both
 *     together: the tone goes, the voice stays; the 00 word's bit 12. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../dsp/filt.c"
#include "../dsp/tpf.c"
#include "../dsp/mon.c"
#include "../dsp/rxf.c"
#include "../dsp/anf.c"
#include "../dsp/rxopt.c"

#define LEN  (6 * 48000)

static float in[LEN], out[LEN];

void wfm_deemph(int us50)
{
    (void)us50;
}

static double db(double x)
{
    return 10.0 * log10(x + 1e-30);
}

static double power(const float *x, int from, int to)
{
    double p = 0.0;

    for (int n = from; n < to; n++)
        p += (double)x[n] * x[n];
    return p / (to - from);
}

/* a steady tone's gain, dB */
static double gain(double hz, int ch, int mode, float pitch)
{
    double p = 0.0, q = 0.0;

    for (int n = 0; n < 48000; n++) {
        float x = 0.3f * (float)sin(2.0 * M_PI * hz * n / 48000.0), y = rxf_frame(x, ch, mode, pitch);

        if (n >= 24000) {
            p += (double)x * x;
            q += (double)y * y;
        }
    }
    return db(q / p);
}

static void test_notch(void)
{
    static const int modes[] = { RX_USB, RX_LSB, RX_CW, RX_CWR, RX_AM, RX_DSB, RX_ISB };
    static const int none[] = { RX_FM, RX_FMN, RX_WFM, RX_RTTY, RX_RTTYR, RX_DMR, RX_FDV };

    for (int w = 0; w < 3; w++)
        for (int hz = 400; hz <= 2800; hz += 600) {
            rxopt_word((int)(0x5D040000u | 0x8000u | (unsigned)w << 12 | (unsigned)hz));
            CHECK(rxf_busy(RX_USB));
            CHECK(gain(hz, 0, RX_USB, 600.0f) < -40.0);
            CHECK(fabs(gain(hz / 2, 0, RX_USB, 600.0f)) < 1.0);
            CHECK(fabs(gain(hz * 2, 0, RX_USB, 600.0f)) < 1.0);
        }
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
        CHECK(rxf_busy(modes[i]));
    for (unsigned i = 0; i < sizeof none / sizeof none[0]; i++)
        CHECK(!rxf_busy(none[i]));
    rxopt_word(0x5D048000 | 99);
    CHECK(!rxf_busy(RX_USB));
    rxopt_word(0x5D048000 | 3501);
    CHECK(!rxf_busy(RX_USB));
    rxopt_word(0x5D048000 | 1000);
    CHECK(rxf_busy(RX_USB));
    rxopt_word(0x5D040000 | 1000);
    CHECK(!rxf_busy(RX_USB));
}

static void test_peak(void)
{
    static const double least[3] = { -7.0, -12.0, -18.0 };

    for (int w = 0; w < 3; w++)
        for (int pitch = 400; pitch <= 900; pitch += 250) {
            rxopt_word((int)(0x5D058000u | (unsigned)w << 12));
            CHECK(rxf_busy(RX_CW) && rxf_busy(RX_CWR));
            CHECK(!rxf_busy(RX_USB) && !rxf_busy(RX_RTTY));
            CHECK(fabs(gain(pitch, 0, RX_CW, (float)pitch)) < 0.5);
            CHECK(gain(pitch + 500, 0, RX_CW, (float)pitch) < least[w]);
            CHECK(fabs(gain(pitch + 100, 0, RX_CW, (float)pitch + 100.0f)) < 0.5);      /* CW PITCH turned */
        }
    rxopt_word(0x5D050000);
    CHECK(!rxf_busy(RX_CW));
}

static void test_tone(void)
{
    for (int s = -5; s <= 5; s++) {
        rxopt_word((int)(0x5D060000u | ((unsigned)s & 0xFFu) << 8));
        CHECK_EQ(rxf_busy(RX_WFM), s != 0);
        CHECK(fabs(gain(60.0, 0, RX_FM, 0.0f) - 2.0 * s) < 0.5);
        CHECK(fabs(gain(6000.0, 1, RX_FM, 0.0f)) < 1.0);
        rxopt_word((int)(0x5D060000u | ((unsigned)s & 0xFFu)));
        CHECK(fabs(gain(12000.0, 0, RX_DMR, 0.0f) - 2.0 * s) < 0.5);
        CHECK(fabs(gain(100.0, 2, RX_DMR, 0.0f)) < 0.6);
    }
    rxopt_word(0x5D067F80);                     /* held to +5, -5 */
    CHECK(fabs(gain(60.0, 0, RX_AM, 0.0f) - 10.0) < 0.5);
    CHECK(fabs(gain(12000.0, 0, RX_AM, 0.0f) + 10.0) < 0.5);
    rxopt_word(0x5D060000);
    CHECK_EQ(rxf_busy(RX_AM), 0);
    CHECK(rxf_frame(0.123f, 0, RX_AM, 0.0f) == 0.123f);
}

static void anf_run(void)
{
    anf_funcs(0);
    anf_funcs(0x00401106);
    for (int n = 0; n < LEN; n++)
        out[n] = anf_frame(in[n]);
}

static double fit(const double *c, int lag)
{
    double xy = 0.0, xx = 0.0, yy = 0.0;

    for (int n = LEN / 2; n < LEN; n++) {
        xy += c[n - lag] * out[n];
        xx += c[n - lag] * c[n - lag];
        yy += (double)out[n] * out[n];
    }
    return xy / sqrt(xx * yy + 1e-30);
}

static void test_anf(void)
{
    static double voice[LEN];
    double ph = 0.0, best = 0.0, both = 0.0, p, d;

    for (int n = 0; n < LEN; n++)
        in[n] = 0.1f * (float)sin(2.0 * M_PI * 1130.0 * n / 48000.0);
    anf_run();
    d = db(power(out, LEN / 2, LEN) / power(in, LEN / 2, LEN));
    for (int n = 0; n < LEN; n++) {
        double t = n / 48000.0, f0 = 130.0 + 20.0 * sin(2.0 * M_PI * 1.3 * t), s = 0.0, y = 0.5 + 0.5 * sin(2.0 * M_PI * 4.0 * t);

        ph += 2.0 * M_PI * f0 / 48000.0;
        for (int k = 1; k <= 20; k++) {
            double f = k * f0;

            s += 1.0 / k * (1.0 + 3.0 * exp(-pow((f - 500.0) / 150.0, 2)) + 2.0 * exp(-pow((f - 1500.0) / 200.0, 2)) +
                            exp(-pow((f - 2500.0) / 250.0, 2))) * sin(k * ph);
        }
        voice[n] = 0.05 * y * y * s;
        in[n] = (float)voice[n];
    }
    anf_run();
    p = db(power(out, LEN / 2, LEN) / power(in, LEN / 2, LEN));
    for (int lag = 0; lag < 120; lag++)
        best = fit(voice, lag) > best ? fit(voice, lag) : best;
    for (int n = 0; n < LEN; n++)
        in[n] += 0.1f * (float)sin(2.0 * M_PI * 1130.0 * n / 48000.0);
    anf_run();
    for (int lag = 0; lag < 120; lag++)
        both = fit(voice, lag) > both ? fit(voice, lag) : both;
    printf("auto notch: tone %.1f dB; voice %+.2f dB, correlation %.3f; with the tone %.3f\n", d, p, best, both);
    CHECK(d < -20.0);
    CHECK(fabs(p) < 2.0);
    CHECK(best > 0.9);
    CHECK(both > 0.85);
    CHECK_EQ(anf_on, 1);
    anf_funcs(0x00400106);
    CHECK_EQ(anf_on, 0);
}

int main(void)
{
    test_notch();
    test_peak();
    test_tone();
    test_anf();
    return check_done("test_rxf");
}
