/* nfm_meter: what the FM S-meter measures, on the host in float32 as the
 * SHARC computes it (src/dsp/nfm.c, ssb.c, status.c). A model, not a fix:
 * it pins down why an empty V/UHF FM channel reads far higher than the
 * same frequency in CW (CLAUDE.md "Fix: V/UHF S-meter in FM", 2026-12-19:
 * 144.390, field 0x102-0x116 in FM against 0x99 in CW, no signal).
 *
 * nfm.c's meter is the IQ's power after its channel low-pass (half the 21
 * word's width: FIL1 15 kHz, so +-7.5 kHz), before the discriminator;
 * ssb.c's is the power in its passband (CW: 500 Hz). The same noise
 * therefore reads 10 log10(15000 / 500) = 14.8 dB higher in FM, 77 field
 * units at status.c's 5.184 a dB, while a carrier reads the same in both.
 * The radio showed about 105 .. 125 units: the rest, 4 .. 9 dB, comes
 * from ahead of the SHARC (the IF's noise is not flat, or a steady
 * in-channel spur), which only the radio can tell. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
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

/* the mean of a machine's power() over N_MEAS frames, dB */
static double meter_db(const struct rx_machine *m, const struct rx_setup *s, double sigma, double amp, double hz)
{
    double sum = 0.0;

    m->reset(s);
    for (int n = 0; n < N_SKIP + N_MEAS; n++) {
        struct rx_frame f = frame(n, sigma, amp, hz);

        m->frame(&f);
        if (n >= N_SKIP)
            sum += m->power();
    }
    return 10.0 * log10(sum / N_MEAS + 1e-30);
}

int main(void)
{
    struct rx_setup fm = { RX_FM, -7500.0f, 7500.0f, 0.0f, 0.0f, LP_SHARP };
    struct rx_setup cw = { RX_CW, 350.0f, 850.0f, 600.0f, 0.0f, LP_SHARP };
    double fm_n, cw_n, fm_c, cw_c;

    /* noise alone: a quiet channel */
    fm_n = meter_db(&rx_nfm, &fm, 1e-4, 0.0, 0.0);
    cw_n = meter_db(&rx_ssb, &cw, 1e-4, 0.0, 0.0);
    printf("noise alone: FM %.1f dB, CW %.1f dB, FM - CW %.1f dB (%.0f field units)\n",
           fm_n, cw_n, fm_n - cw_n, 5.184 * (fm_n - cw_n));
    CHECK(fabs((fm_n - cw_n) - 10.0 * log10(15000.0 / 500.0)) < 0.7);

    /* a carrier well above that noise, on the tuned frequency: the same in both */
    fm_c = meter_db(&rx_nfm, &fm, 1e-6, 0.01, 0.0);
    cw_c = meter_db(&rx_ssb, &cw, 1e-6, 0.01, 0.0);
    printf("a carrier: FM %.1f dB, CW %.1f dB\n", fm_c, cw_c);
    CHECK(fabs(fm_c - cw_c) < 0.5);
    CHECK(fabs(fm_c - 10.0 * log10(0.01 * 0.01)) < 0.5);

    /* the FM meter does not look at the discriminator: a deviated carrier
     * (an FM signal, +-3 kHz at 1 kHz) reads as its power */
    {
        double sum = 0.0, phase = 0.0;

        rx_nfm.reset(&fm);
        for (int n = 0; n < N_SKIP + N_MEAS; n++) {
            struct rx_frame f = { 0, 0, 0, 0 };

            phase += 2.0 * M_PI * 3000.0 * sin(2.0 * M_PI * 1000.0 * n / 48000.0) / 48000.0;
            f.i = (int)(0.01 * cos(phase) * 2147483647.0);
            f.q = (int)(-0.01 * sin(phase) * 2147483647.0);
            rx_nfm.frame(&f);
            if (n >= N_SKIP)
                sum += rx_nfm.power();
        }
        printf("an FM signal, 3 kHz deviation: %.1f dB\n", 10.0 * log10(sum / N_MEAS));
        CHECK(fabs(10.0 * log10(sum / N_MEAS) - fm_c) < 0.5);
    }
    return check_done("test_nfm_meter");
}
