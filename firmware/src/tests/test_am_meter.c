/* am_meter: what the S-meter measures in AM, on the host in float32 as the
 * SHARC computes it (src/dsp/am.c, ssb.c, nfm.c, status.c).
 *
 * #276: an empty channel read about S9 in AM, S6 to S7 in USB and S4 in FM,
 * a real carrier the same in all three. am.c's meter was all the noise in
 * the AM filter (9 kHz at FIL1): with the same white noise this test's
 * machines gave 12.6 dB more in AM than in CW or FM (whose meters show 500
 * Hz of it) and 5 dB more than in USB, and through the radio's calibration
 * (S0 to S9 only 110 units of the field, 21 dB) that is the report's table
 * within about 2 dB of field. Now am.c asks whether there is a carrier, and shows
 * the noise as CW's 500 Hz would pass it when there is none.
 * The figures are printed, also as the screen has them (dB over S9, the
 * noise set so that FM reads -30). */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/fmath.c"
#include "../dsp/ssb.c"
#define gate nfm_gate                   /* nfm.c's and am.c's own statics of one name */
#define noise_k nfm_noise_k
#define sm_n nfm_sm_n
#define pwr nfm_pwr
#define h nfm_h
#define lp_i nfm_lp_i
#define lp_q nfm_lp_q
#define d nfm_d
#include "../dsp/nfm.c"
#undef gate
#undef noise_k
#undef sm_n
#undef pwr
#undef h
#undef lp_i
#undef lp_q
#undef d
#undef K_DC
#undef NOISE_REF_HZ
#undef SM_EVERY
#define pwr am_pwr
#define lp_i am_lp_i
#define lp_q am_lp_q
#include "../dsp/am.c"
#undef pwr
#undef lp_i
#undef lp_q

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

/* what is on the air: noise of @sigma (I and Q each, of full scale), a
 * carrier of @amp, @hz off, its audio @depth at @tone Hz */
struct air {
    double sigma, amp, hz, depth, tone;
};

static struct rx_frame frame(const struct air *x, long n)
{
    struct rx_frame f = { 0, 0, 0, 0 };
    double ph = 2.0 * M_PI * x->hz * (double)n / 48000.0;
    double a = x->amp * (1.0 + x->depth * sin(2.0 * M_PI * x->tone * (double)n / 48000.0));

    f.i = (int)((x->sigma * gauss() + a * cos(ph)) * 2147483647.0);
    f.q = (int)((x->sigma * gauss() - a * sin(ph)) * 2147483647.0);
    return f;
}

struct reading {
    double db, top, low;                /* the mean, the highest and lowest 10 ms, dB */
};

/* the readings as status.c takes them (10 ms each), @secs of them after
 * the first 300 ms */
static struct reading measure(const struct rx_machine *m, const struct rx_setup *s, const struct air *x, double secs)
{
    struct reading r = { 0.0, -400.0, 400.0 };
    long n = 0, skip = 14400, len = (long)(secs * 48000.0);
    double sum = 0.0, part = 0.0;

    m->reset(s);
    for (; n < skip + len; n++) {
        struct rx_frame f = frame(x, n);

        m->frame(&f);
        if (n < skip)
            continue;
        sum += m->power();
        part += m->power();
        if ((n - skip) % 480 == 479) {
            double v = 10.0 * log10(part / 480.0 + 1e-30);

            r.top = v > r.top ? v : r.top;
            r.low = v < r.low ? v : r.low;
            part = 0.0;
        }
    }
    r.db = 10.0 * log10(sum / (double)len + 1e-30);
    return r;
}

/* a dB of the field on the screen, dB over S9: the calibration of the
 * radio DSP.md has (2 m: S0 05F, S9 0CD, S9+60 1FD), radio.c's lines */
static double screen(double field)
{
    return field < 0xCD ? (field - 0x5F) * 54.0 / (0xCD - 0x5F) - 54.0 : (field - 0xCD) * 60.0 / (0x1FD - 0xCD);
}

int main(void)
{
    struct rx_setup fm = { RX_FM, -7500.0f, 7500.0f, 0.0f, 0.0f, LP_SHARP };
    struct rx_setup cw = { RX_CW, 350.0f, 850.0f, 600.0f, 0.0f, LP_SHARP };
    struct rx_setup usb = { RX_USB, 100.0f, 3100.0f, 0.0f, 0.0f, LP_SHARP };
    static const float his[] = { 4500.0f, 3000.0f, 1500.0f, 5000.0f, 1000.0f, 400.0f, 250.0f };
    struct air noise = { 1e-4, 0.0, 0.0, 0.0, 0.0 };
    double cw_n = measure(&rx_ssb, &cw, &noise, 4.0).db, usb_n = measure(&rx_ssb, &usb, &noise, 4.0).db;
    double fm_n = measure(&rx_nfm, &fm, &noise, 4.0).db;
    double at30 = 0x5F + 24.0 / 54.0 * (0xCD - 0x5F);   /* the field where the screen has -30 */
    unsigned k;

    /* an empty channel: as the same noise in CW and FM, in every filter and
     * shape, and no 10 ms reading near what it was */
    for (k = 0; k < 2 * sizeof his / sizeof his[0]; k++) {
        struct rx_setup am = { RX_AM, -his[k / 2], his[k / 2], 0.0f, 0.0f, k & 1 ? LP_SOFT : LP_SHARP };
        struct reading r = measure(&rx_am, &am, &noise, 20.0);

        printf("noise alone, AM %5.0f Hz %s: %.1f dB over CW's (highest 10 ms %.1f); the screen AM %.0f, USB %.0f, FM -30\n",
               2.0 * his[k / 2], k & 1 ? "soft " : "sharp", r.db - cw_n, r.top - cw_n,
               screen(at30 + 5.184 * (r.db - fm_n)), screen(at30 + 5.184 * (usb_n - fm_n)));
        CHECK(fabs(r.db - cw_n) < 1.5);
        CHECK(fabs(r.db - fm_n) < 1.5);
        CHECK(r.top - cw_n < (his[k / 2] < 1000.0f ? 10.0 : 5.0));     /* (a narrow filter's noise swings) */
    }

    /* a real carrier, 2.2 dB over the noise in the filter or more: |y|^2
     * as before the change, on frequency, off it, with audio, at its full
     * depth too; in each filter */
    for (k = 0; k < 4; k++) {
        static const struct { double over, hz, depth, tone; } sig[] = {
            { 60.0, 0.0, 0.0, 0.0 },     { 60.0, 800.0, 0.0, 0.0 },    { 40.0, 0.0, 0.3, 1000.0 },
            { 40.0, 0.0, 1.0, 400.0 },   { 40.0, 0.0, 1.0, 1000.0 },   { 20.0, 0.0, 1.0, 1000.0 },
            { 20.0, 0.0, 0.0, 0.0 },     { 10.0, -500.0, 0.5, 700.0 }, { 6.0, 0.0, 0.0, 0.0 },
            { 4.0, 300.0, 0.0, 0.0 },   { 40.0, 0.0, 1.2, 1000.0 },   { 40.0, 0.0, 1.0, 100.0 },
            { 10.0, 0.0, 1.0, 1000.0 },  { 30.0, 0.0, 0.9, 50.0 },
        };
        struct rx_setup am = { RX_AM, -his[k], his[k], 0.0f, 0.0f, LP_SHARP };
        double n_chan = 2.0 * 1e-4 * 1e-4 * 2.0 * his[k] / 48000.0;

        for (unsigned j = 0; j < sizeof sig / sizeof sig[0]; j++) {
            struct air x = { 1e-4, sqrt(n_chan * pow(10.0, sig[j].over / 10.0)), sig[j].hz, sig[j].depth,
                             sig[j].tone };
            /* the carrier's power, its audio's and the noise's */
            double was = 10.0 * log10(x.amp * x.amp * (1.0 + 0.5 * x.depth * x.depth) + n_chan);
            struct reading r = measure(&rx_am, &am, &x, 2.0);

            if (k == 0 || fabs(r.db - was) > 0.5)
                printf("a carrier %.0f dB over the noise in %.0f Hz, %.0f Hz off, %.0f %% at %.0f Hz: %+.2f dB from "
                       "its power (lowest 10 ms %+.1f)\n", sig[j].over, 2.0 * his[k], x.hz, 100.0 * x.depth, x.tone,
                       r.db - was, r.low - was);
            CHECK(fabs(r.db - was) < 1.0);
        }
    }

    /* a carrier under the noise: the reading goes up with it, no step
     * bigger than the carrier's by more than the noise it lets in */
    {
        struct rx_setup am = { RX_AM, -4500.0f, 4500.0f, 0.0f, 0.0f, LP_SHARP };
        double n_chan = 2.0 * 1e-4 * 1e-4 * 9000.0 / 48000.0, last = -400.0;

        for (int over = -16; over <= 8; over += 2) {
            struct air x = { 1e-4, sqrt(n_chan * pow(10.0, over / 10.0)), 0.0, 0.0, 0.0 };
            struct reading r = measure(&rx_am, &am, &x, 4.0);

            printf("a carrier %+d dB over the noise in 9 kHz: reads %+.1f dB over CW's noise\n", over, r.db - cw_n);
            CHECK(r.db > last - 0.3);
            CHECK(r.db - last < 5.0 || over == -16);
            last = r.db;
        }
    }

    /* a carrier comes and goes: shown within 100 ms, gone within 200 (a
     * scan waits 100 ms on a channel, then listens 150) */
    {
        struct rx_setup am = { RX_AM, -4500.0f, 4500.0f, 0.0f, 0.0f, LP_SHARP };
        struct air x = { 1e-4, 0.01, 200.0, 0.3, 1000.0 };
        int up = -1, down = -1;

        rx_am.reset(&am);
        for (long n = 0, ms10 = 0; n < 3 * 48000; n++) {
            static double part;
            struct air now = x;
            struct rx_frame f;

            if (n < 48000 || n >= 96000)
                now.amp = 0.0;
            f = frame(&now, n);
            rx_am.frame(&f);
            part += rx_am.power();
            if (n % 480 == 479) {
                double v = 10.0 * log10(part / 480.0 + 1e-30);

                ms10 = n / 480;
                if (ms10 >= 100 && ms10 < 200 && up < 0 && v > -41.0)
                    up = (int)(ms10 - 99) * 10;
                if (ms10 >= 200 && v > cw_n + 5.0)
                    down = (int)(ms10 - 199) * 10;
                part = 0.0;
            }
        }
        printf("a carrier 60 dB up: its power shown after %d ms, gone %d ms after its end\n", up, down);
        CHECK(up > 0 && up <= 100);
        CHECK(down <= 200);
    }

    /* no input at all: no reading, and nothing divided by zero */
    {
        struct rx_setup am = { RX_AM, -4500.0f, 4500.0f, 0.0f, 0.0f, LP_SHARP };
        struct air none = { 0.0, 0.0, 0.0, 0.0, 0.0 };

        CHECK(measure(&rx_am, &am, &none, 0.5).db < -200.0);
    }
    return check_done("am_meter");
}
