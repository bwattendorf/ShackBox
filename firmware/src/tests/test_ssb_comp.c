/* ssb_comp: SSB's speech compressor (COMP, upstream's: src/dsp/tx.c
 * compress(), the 6A word 6A 00 0E LL) in the SHARC's SSB transmitter, on
 * the PC: tx.c with its Weaver stage and the peak limiter (txlim.c), fed
 * with tones, its complex baseband measured. The SHARC's other parts stay
 * out, as in test_ssb_tx.
 *
 * What must hold (ShackBox's guarantees, kept from its own COMP): off
 * changes nothing; a quiet voice is brought up by at most the level's gain
 * (2 dB a level), towards full scale; the peak never goes over the
 * limiter's ceiling, the ALC's peak (COMP raises the average, not the
 * peak), so the power ceiling (the drive DAC, tx_guard) is all that sets
 * the power; nothing new outside the TX bandwidth; the ARM's sound and the
 * bench's test tones are not compressed (the microphone only); USB and
 * LSB only: AM and FM as without it; its meter only while it works. */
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

void link_tx_start(void) {}
int link_tx_on;
float link_tx(float mic) { return 0.0f; }
float link_tx_audio(float mic) { return 0.0f; }   /* FreeDV's (armlink.c) */

#define N_RUN 48000                     /* 1 s a measurement */
#define N_DFT 24000                     /* its last 0.5 s: 2 Hz bins */
static double zr[N_RUN], zj[N_RUN], win[N_DFT];
static double win_sum;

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

/* the amplitude of e^(j 2 pi f t) over the last N_DFT samples */
static double amp(double f)
{
    double c = 1.0, s = 0.0, dc = cos(-2.0 * M_PI * f / 48000.0), ds = sin(-2.0 * M_PI * f / 48000.0);
    double ar = 0.0, aj = 0.0;
    int n, o = N_RUN - N_DFT;

    for (n = 0; n < N_DFT; n++) {
        double t;

        ar += win[n] * (zr[o + n] * c - zj[o + n] * s);
        aj += win[n] * (zr[o + n] * s + zj[o + n] * c);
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

/* the 6A word: COMP off (@level < 0), or on at @level */
static void comp(int level)
{
    tx_comp(0x6A000000 | (level < 0 ? 0 : 0x100 | level));
}

/* the microphone's sample that comes out at |a| after tx.c's high-pass and
 * MIC_GAIN: a tone of @a at @f1 (and @a at @f2, if not 0); @mode, COMP
 * @level (-1 off; -2 as last sent); the transmit IF into zr, zj (the transmitter's conjugate
 * undone); the highest |z| returned */
static double run_mode(int mode, int level, double a, double f1, double f2)
{
    double peak = 0.0;
    int n;
    float i0, q0;

    if (level >= -1)
        comp(level);                    /* -2 and lower: the word as it was */
    for (n = 0; n < 2 * RAMP_N; n++)    /* the transmit bit off: the next on a fresh start */
        tx_frame(0, mode, 0.0f, &i0, &q0);
    for (n = 0; n < N_RUN; n++) {
        double t = n / 48000.0, m;
        float x = (float)(a / MIC_GAIN * (sin(2 * M_PI * f1 * t) + (f2 > 0.0 ? sin(2 * M_PI * f2 * t) : 0.0)));
        float i, q;

        tx_frame(1, mode, x, &i, &q);
        zr[n] = i;
        zj[n] = -q;
        m = sqrt((double)i * i + (double)q * q);
        if (n > N_RUN / 4 && m > peak)
            peak = m;
    }
    return peak;
}

static double run(int level, double a, double f1, double f2)
{
    return run_mode(RX_USB, level, a, f1, f2);
}

/* off (bit 8 clear, whatever the level): as before COMP existed; level 0
 * on: no gain; a level over 10 taken as 10; the meter -1 while off */
static void level_zero(void)
{
    double a, a10;

    run(-1, 0.1, 1000.0, 0.0);
    a = amp(1000.0);
    printf("COMP off: a 1 kHz tone at -20 dB comes out at %.2f dB on PEAK\n", db(a / PEAK));
    CHECK(fabs(db(a / PEAK) + 20.0) < 0.6);
    CHECK_EQ(tx_comp_meter(), -1);
    tx_comp(0x6A00000A);                /* level 10, but off */
    run_mode(RX_USB, -2, 0.1, 1000.0, 0.0);
    CHECK(fabs(db(amp(1000.0) / PEAK) + 20.0) < 0.6);
    run(0, 0.1, 1000.0, 0.0);
    CHECK(fabs(db(amp(1000.0) / PEAK) + 20.0) < 0.6);
    run(10, 0.01, 1000.0, 0.0);
    a10 = amp(1000.0);
    run(0xFF, 0.01, 1000.0, 0.0);       /* 6A 00 01 FF: 10 */
    a = amp(1000.0);
    CHECK(fabs(db(a / a10)) < 0.05);
}

/* A quiet tone brought up: by the level's gain at most, to full scale
 * at most; a loud one left alone (the limiter's ceiling as before) */
static void gain(void)
{
    static const int levels[] = { 1, 5, 10 };
    double a, peak;
    int k;

    for (k = 0; k < 3; k++) {
        int l = levels[k];
        double want = -20.0 + 2.0 * l;

        if (want > 0.0)
            want = 0.0;                 /* full scale at most */
        run(l, 0.1, 1000.0, 0.0);
        a = amp(1000.0);
        printf("COMP %2d: the -20 dB tone at %.2f dB (expected %.2f)\n", l, db(a / PEAK), want);
        CHECK(fabs(db(a / PEAK) - want) < 0.6);
        CHECK(tx_comp_meter() >= 0 && tx_comp_meter() <= 200);   /* working: its meter */
    }
    peak = run(10, 1.0, 1000.0, 0.0);
    a = amp(1000.0);
    printf("COMP 10: a full-scale tone at %.2f dB, peak |z| / ceiling - 1 %+.1e\n", db(a / PEAK),
           peak / LIM_CEIL - 1.0);
    CHECK(fabs(db(a / PEAK)) < 0.6);
    CHECK(peak <= LIM_CEIL * (1.0 + 1e-6));
}

/* bursts at random levels and frequencies, COMP 10: never above the
 * ceiling */
static void never_over(void)
{
    uint32_t r = 1;
    double worst = 0.0;
    int n, burst = 0;
    float i, q, x = 0.0f, f = 500.0f, lvl = 0.0f;

    comp(10);
    tx_frame(0, RX_USB, 0.0f, &i, &q);
    for (n = 0; n < 10 * 48000; n++) {
        double m;

        if (n >= burst) {               /* a new burst: 20..200 ms, -40..+10 dB */
            r = r * 1103515245u + 12345u;
            burst = n + 960 + (int)((r >> 8) % 8640);
            lvl = (float)pow(10.0, (-40.0 + (double)((r >> 4) % 50)) / 20.0);
            f = 300.0f + (float)((r >> 12) % 2400);
        }
        x = (float)(lvl / MIC_GAIN * sin(2 * M_PI * f * n / 48000.0));
        tx_frame(1, RX_USB, x, &i, &q);
        m = sqrt((double)i * i + (double)q * q) / LIM_CEIL - 1.0;
        if (m > worst)
            worst = m;
    }
    printf("COMP 10, random bursts -40..+10 dB: worst |z| / ceiling - 1 %+.1e\n", worst);
    CHECK(worst <= 1e-6);
}

/* two tones in the passband, COMP 10: nothing new outside it (the
 * Weaver filter is after COMP) */
static void bandwidth(void)
{
    double ref, worst = 0.0, at = 0.0, f;

    run(10, 0.05, 700.0, 1900.0);
    ref = amp(700.0);
    for (f = -24000.0; f < 24000.0; f += 50.0) {
        double a;

        if (f > 250.0 && f < 2750.0)
            continue;                   /* MID's passband, 300..2700 Hz, and its edges */
        a = amp(f);
        if (a > worst) {
            worst = a;
            at = f;
        }
    }
    printf("COMP 10, two tones: the worst outside 300..2700 Hz %.1f dBc at %+.0f Hz\n", db(worst / ref), at);
    CHECK(db(worst / ref) < -50.0);
}

/* the ARM's sound (source 4) and the bench's test tone: as they were */
static void not_compressed(void)
{
    double a;

    comp(10);
    tx_test(0x7E010000 | (int)(0.1 * 32768));      /* a 1 kHz test tone at -20 dB */
    nco_set(&tone_a, 1000.0f);
    run(10, 0.0, 1000.0, 0.0);
    a = amp(1000.0);
    printf("COMP 10, the bench's test tone at -20 dB: %.2f dB\n", db(a / PEAK));
    CHECK(fabs(db(a / PEAK) + 20.0) < 0.6);
    tx_test(0x7E000000);
    tx_source(4);
    run(10, 0.1 * MIC_GAIN, 1000.0, 0.0);           /* DATA_GAIN 1, no MIC_GAIN */
    a = amp(1000.0);
    printf("COMP 10, the ARM's sound at -20 dB: %.2f dB\n", db(a / PEAK));
    CHECK(fabs(db(a / PEAK) + 20.0) < 0.6);
    tx_source(0);
}

/* USB and LSB only: AM and FM come out as without COMP, and its meter
 * says nothing there; LSB is compressed as USB */
static void ssb_only(void)
{
    static const int modes[] = { RX_AM, RX_FM };
    double off, on;
    int k;

    for (k = 0; k < 2; k++) {
        run_mode(modes[k], -1, 0.05, 1000.0, 0.0);
        off = amp(1000.0) + amp(0.0);
        run_mode(modes[k], 10, 0.05, 1000.0, 0.0);
        on = amp(1000.0) + amp(0.0);
        printf("COMP 10 in %s: %.3f dB from off; meter %d\n", k ? "FM" : "AM", db(on / off), tx_comp_meter());
        CHECK(fabs(db(on / off)) < 0.01);
        CHECK_EQ(tx_comp_meter(), -1);
    }
    run_mode(RX_LSB, 10, 0.1, 1000.0, 0.0);
    on = amp(-1000.0);
    printf("COMP 10 in LSB: the -20 dB tone at %.2f dB\n", db(on / PEAK));
    CHECK(fabs(db(on / PEAK)) < 0.6);
}

int main(void)
{
    window_make();
    level_zero();
    gain();
    never_over();
    bandwidth();
    not_compressed();
    ssb_only();
    comp(-1);
    return check_done("test_ssb_comp");
}
