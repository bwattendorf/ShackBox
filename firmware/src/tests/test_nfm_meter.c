/* nfm_meter: what the FM S-meter measures, on the host in float32 as the
 * SHARC computes it (src/dsp/nfm.c, ssb.c, status.c).
 *
 * Fix 2026-12-22 (CLAUDE.md "Fix: V/UHF S-meter in FM", 2026-12-19:
 * 144.390, field 0x102-0x116 in FM against 0x99 in CW, no signal): nfm.c's
 * meter was the IQ's power after its channel low-pass (FIL1 15 kHz), the
 * carrier's and all the noise in 15 kHz, so the same noise read
 * 10 log10(15000 / 500) = 14.8 dB higher in FM than in CW (500 Hz), an
 * empty channel S9 and more. Now it is the carrier's power, from the
 * second and fourth moments of |y|^2 (an FM signal's envelope is
 * constant), plus the noise as CW's 500 Hz would pass it: an empty
 * channel reads as the same noise does in CW, and a carrier its power.
 * The rest the radio showed (4 .. 9 dB more than 14.8) came from ahead of
 * the SHARC, which only the radio can tell. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/fmath.c"          /* nfm.c's noise squelch reading (log2f_) */
#include "../dsp/ssb.c"
#include "../dsp/nfm.c"

#define N_SKIP 4800                     /* the filters settle: 100 ms */
#define N_MEAS 96000                    /* then 2 s measured */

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

/* one frame: noise of @sigma (of full scale, I and Q each) and a carrier
 * of @amp at @hz from the tuned frequency */
static struct rx_frame frame(int n, double sigma, double amp, double hz)
{
    struct rx_frame f = { 0, 0, 0, 0 };
    double ph = 2.0 * M_PI * hz * n / 48000.0;
    /* rx_iq takes I - jQ: Q of the opposite sign makes +hz */
    double i = sigma * gauss() + amp * cos(ph), q = sigma * gauss() - amp * sin(ph);

    f.i = (int)(i * 2147483647.0);
    f.q = (int)(q * 2147483647.0);
    return f;
}

/* a machine's readings as status.c makes them (the mean of power() over
 * 480 frames, 10 ms), over N_MEAS frames: their mean in dB, and the
 * highest one in @max_db. @dev: an FM signal's deviation (1 kHz tone) */
static double meter_db_dev(const struct rx_machine *m, const struct rx_setup *s, double sigma, double amp,
                           double hz, double dev, double *max_db)
{
    double sum = 0.0, part = 0.0, top = 0.0, phase = 0.0;
    int k = 0;

    m->reset(s);
    for (int n = 0; n < N_SKIP + N_MEAS; n++) {
        struct rx_frame f = frame(n, sigma, 0.0, 0.0);

        if (amp > 0.0) {                /* the carrier, its own phase: deviated */
            double i, q;

            phase += 2.0 * M_PI * (hz + dev * sin(2.0 * M_PI * 1000.0 * n / 48000.0)) / 48000.0;
            i = (double)f.i / 2147483647.0 + amp * cos(phase);
            q = (double)f.q / 2147483647.0 - amp * sin(phase);
            f.i = (int)(i * 2147483647.0);
            f.q = (int)(q * 2147483647.0);
        }
        m->frame(&f);
        if (n < N_SKIP)
            continue;
        sum += m->power();
        part += m->power();
        if (++k == 480) {
            if (part / 480.0 > top)
                top = part / 480.0;
            part = 0.0;
            k = 0;
        }
    }
    if (max_db)
        *max_db = 10.0 * log10(top + 1e-30);
    return 10.0 * log10(sum / N_MEAS + 1e-30);
}

static double meter_db(const struct rx_machine *m, const struct rx_setup *s, double sigma, double amp, double hz)
{
    return meter_db_dev(m, s, sigma, amp, hz, 0.0, 0);
}

int main(void)
{
    struct rx_setup fm = { RX_FM, -7500.0f, 7500.0f, 0.0f, 0.0f, LP_SHARP };
    struct rx_setup fm7 = { RX_FMN, -3500.0f, 3500.0f, 0.0f, 0.0f, LP_SHARP };
    struct rx_setup cw = { RX_CW, 350.0f, 850.0f, 600.0f, 0.0f, LP_SHARP };
    double fm_n, cw_n, fm_c, cw_c, top, c_db;

    /* noise alone, an empty channel: FM reads as the same noise does in
     * CW (it read 14.8 dB higher), and no 10 ms reading counts the noise
     * as a carrier */
    fm_n = meter_db_dev(&rx_nfm, &fm, 1e-4, 0.0, 0.0, 0.0, &top);
    cw_n = meter_db(&rx_ssb, &cw, 1e-4, 0.0, 0.0);
    printf("noise alone: FM %.1f dB (highest 10 ms %.1f), CW %.1f dB, FM - CW %.1f dB (%.0f field units)\n",
           fm_n, top, cw_n, fm_n - cw_n, 5.184 * (fm_n - cw_n));
    CHECK(fabs(fm_n - cw_n) < 1.5);
    CHECK(top - cw_n < 3.0);
    /* FM-N's narrower filter (FIL3, 7 kHz) the same */
    fm_n = meter_db_dev(&rx_nfm, &fm7, 1e-4, 0.0, 0.0, 0.0, &top);
    printf("noise alone, 7 kHz: FM %.1f dB (highest %.1f)\n", fm_n, top);
    CHECK(fabs(fm_n - cw_n) < 1.5);
    CHECK(top - cw_n < 3.0);

    /* a carrier well above that noise, on the tuned frequency: its power,
     * the same in both */
    fm_c = meter_db(&rx_nfm, &fm, 1e-6, 0.01, 0.0);
    cw_c = meter_db(&rx_ssb, &cw, 1e-6, 0.01, 0.0);
    printf("a carrier: FM %.1f dB, CW %.1f dB\n", fm_c, cw_c);
    CHECK(fabs(fm_c - cw_c) < 0.5);
    CHECK(fabs(fm_c - 10.0 * log10(0.01 * 0.01)) < 0.5);

    /* an FM signal (3 kHz deviation at 1 kHz, 2 kHz off the tuned
     * frequency) reads as its power: the meter does not look at the
     * discriminator */
    c_db = meter_db_dev(&rx_nfm, &fm, 1e-6, 0.01, 2000.0, 3000.0, 0);
    printf("an FM signal, 3 kHz deviation: %.1f dB\n", c_db);
    CHECK(fabs(c_db - fm_c) < 0.5);

    /* carrier and noise: an FM signal 6 dB over the channel's noise (the
     * noise in 15 kHz is 1e-8 x 2 x 15/48) reads as the carrier, within
     * 1.5 dB, not carrier plus noise; at 20 dB within 0.5 dB */
    {
        double n_chan = 2.0 * 1e-4 * 1e-4 * 15000.0 / 48000.0;
        double a6 = sqrt(n_chan * 4.0), a20 = sqrt(n_chan * 100.0);

        c_db = meter_db_dev(&rx_nfm, &fm, 1e-4, a6, 0.0, 3000.0, 0);
        printf("an FM signal 6 dB over the noise: %.1f dB, its power %.1f dB\n", c_db, 20.0 * log10(a6));
        CHECK(fabs(c_db - 20.0 * log10(a6)) < 1.5);
        c_db = meter_db_dev(&rx_nfm, &fm, 1e-4, a20, 0.0, 3000.0, 0);
        printf("an FM signal 20 dB over the noise: %.1f dB, its power %.1f dB\n", c_db, 20.0 * log10(a20));
        CHECK(fabs(c_db - 20.0 * log10(a20)) < 0.5);
        /* and a carrier reads well above the empty channel */
        CHECK(c_db - cw_n > 20.0);
    }
    return check_done("test_nfm_meter");
}
