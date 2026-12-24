/* nfm_voice: FM's speech high-pass for the speaker, the headphones and
 * the headset (src/dsp/nfm.c nfm_voice(), called by main.c in FM and
 * FM-N), on the host in float32 as the SHARC runs it.
 *
 * Found 2026-12-23 (review of the FM path): nothing took a repeater's
 * CTCSS tone out of FM's audio. The de-emphasis lifts the low tones over
 * the speech (-0.9 dB at 100 Hz, -14 dB at 1 kHz), so a 100 Hz tone at
 * 600 Hz deviation came out only 1.5 dB under a 1 kHz tone at 3 kHz
 * deviation: a loud hum under every repeater. The fix: a 4th-order
 * elliptic high-pass, 0.5 dB ripple from 320 Hz, 40 dB down below about
 * 200 Hz, on the audio to the speaker, the headphones and the headset
 * only. The PC's USB slot and the ARM's feed (APRS, the decoders, the
 * web page) keep nfm.c's audio as it was: rx_nfm.frame() is unchanged,
 * checked below with the tone still in it.
 *
 * Measured: the tones' amplitudes, least-squares fits over whole cycles
 * of both, after the filters settled. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/fmath.c"          /* nfm.c's noise squelch reading (log2f_) */
#include "../dsp/nfm.c"

#define N_SKIP 9600                     /* 200 ms */
#define N_MEAS 48000                    /* 1 s: whole cycles of 100 Hz .. 1 kHz */

static double feed[N_MEAS], voice[N_MEAS];

/* the amplitude of @hz in x[] */
static double amp(const double *x, double hz)
{
    double c = 0.0, s = 0.0;
    int n;

    for (n = 0; n < N_MEAS; n++) {
        double w = 2.0 * M_PI * hz * n / 48000.0;

        c += x[n] * cos(w);
        s += x[n] * sin(w);
    }
    return 2.0 / N_MEAS * sqrt(c * c + s * s);
}

/* FM (FIL1) on a 1 kHz tone at @dev1 Hz deviation plus a tone of @lo Hz
 * at @dev0: the machine's audio into feed[], nfm_voice() of it into
 * voice[] */
static void receive(int mode, double dev1, double lo, double dev0)
{
    struct rx_setup s = { RX_FM, -7500.0f, 7500.0f, 0.0f, 0.0f, LP_SHARP };
    double ph = 0.0;
    int n;

    s.mode = mode;
    rx_nfm.reset(&s);
    for (n = 0; n < N_SKIP + N_MEAS; n++) {
        struct rx_frame f = { 0, 0, 0, 0 };
        double t = n / 48000.0;
        float a, v;

        ph += 2.0 * M_PI * (dev1 * cos(2.0 * M_PI * 1000.0 * t) + dev0 * cos(2.0 * M_PI * lo * t)) / 48000.0;
        if (ph > M_PI)
            ph -= 2.0 * M_PI;
        if (ph < -M_PI)
            ph += 2.0 * M_PI;
        f.i = (int)(0.25 * cos(ph) * 2147483647.0);
        f.q = (int)(-0.25 * sin(ph) * 2147483647.0);
        a = rx_nfm.frame(&f);
        v = nfm_voice(a);
        if (n >= N_SKIP) {
            feed[n - N_SKIP] = a;
            voice[n - N_SKIP] = v;
        }
    }
}

int main(void)
{
    /* CTCSS tones, each at 600 Hz deviation under 1 kHz at 3 kHz: at
     * least 30 dB under the speech for 100 Hz (the request), and by
     * the filter's own response for the rest: 67..203.5 Hz, 35 dB;
     * 250.3 Hz, 13 dB (the 4th order's limit, 0.78 of its edge) */
    static const struct { double hz, under; } t[] = {
        { 100.0, 30.0 }, { 67.0, 35.0 }, { 88.5, 35.0 }, { 123.0, 35.0 },
        { 151.4, 35.0 }, { 179.9, 35.0 }, { 203.5, 35.0 }, { 250.3, 13.0 },
    };
    double tone, speech, fed;
    unsigned k;

    for (k = 0; k < sizeof t / sizeof t[0]; k++) {
        receive(RX_FM, 3000.0, t[k].hz, 600.0);
        tone = 20.0 * log10(amp(voice, t[k].hz) / amp(voice, 1000.0));
        fed = 20.0 * log10(amp(feed, t[k].hz) / amp(feed, 1000.0));
        printf("CTCSS %.1f Hz at 600 Hz deviation, 1 kHz at 3 kHz: the speaker's %.1f dB under the tone,"
               " the feed's %.1f dB\n", t[k].hz, -tone, -fed);
        CHECK(tone < -t[k].under);
        /* the feed (PC, decoders) keeps it, as before: the deviations'
         * 14 dB less the de-emphasis' lift (100 Hz 1.5 dB under, 250 Hz
         * about 4.5), not filtered */
        CHECK(fed > -8.0);
    }

    /* the speech itself: 1 kHz as it was (the ripple, at most 0.5 dB),
     * and 300 Hz .. 3 kHz within 3 dB */
    receive(RX_FM, 3000.0, 0.0, 0.0);
    speech = 20.0 * log10(amp(voice, 1000.0) / amp(feed, 1000.0));
    printf("1 kHz through the high-pass: %+.2f dB\n", speech);
    CHECK(fabs(speech) < 0.5);
    for (k = 0; k < 5; k++) {
        static const double hz[] = { 300.0, 400.0, 600.0, 2000.0, 3000.0 };

        receive(RX_FM, 0.0, hz[k], 1500.0);
        speech = 20.0 * log10(amp(voice, hz[k]) / amp(feed, hz[k]));
        printf("%.0f Hz through the high-pass: %+.2f dB\n", hz[k], speech);
        CHECK(speech > -3.0 && speech < 0.1);
    }
    /* FM-N the same */
    receive(RX_FMN, 3000.0, 100.0, 600.0);
    tone = 20.0 * log10(amp(voice, 100.0) / amp(voice, 1000.0));
    printf("FM-N: CTCSS 100 Hz %.1f dB under the tone\n", -tone);
    CHECK(tone < -30.0);
    return check_done("test_nfm_voice");
}
