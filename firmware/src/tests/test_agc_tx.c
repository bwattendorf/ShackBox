/* dsp/agc.c over a transmission (#250): the receive machine runs on while
 * the radio transmits and hears our own transmitter. The band's noise must
 * be as loud right after it as before, in every AGC setting and with the
 * wide filters, whatever leaked in; nothing of the leak heard. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "../dsp/fmath.c"
#include "../dsp/filt.c"
#include "../dsp/agc.c"
#include "../dsp/ssb.c"

static unsigned seed = 1;
static float noise(void)
{
    seed = seed * 1103515245u + 12345u;
    return (float)((seed >> 8) & 0xFFFF) / 32768.0f - 1.0f;
}

/* @ms of the band at @amp, or the leak; the sound's loudest and rms, dB */
static float run(int ms, float amp, int transmitting, float *top)
{
    double sum = 0;
    int n = ms * 48;

    *top = 0;
    for (int i = 0; i < n; i++) {
        struct rx_frame f = { 0 };
        float a;

        f.i = (int)(noise() * amp * 2147483000.0f);
        f.q = (int)(noise() * amp * 2147483000.0f);
        agc_tx(transmitting);
        a = rx_ssb.frame(&f);
        sum += (double)a * a;
        if (fabsf(a) > *top)
            *top = fabsf(a);
    }
    return (float)(10 * log10(sum / n + 1e-12));
}

int main(void)
{
    static const float agc[] = { 0.1f, 2.0f, 6.0f }, wide[] = { 2500, 4000 }, leak[] = { 0.001f, 0.05f, 0.9f };

    for (unsigned a = 0; a < 3; a++)
        for (unsigned w = 0; w < 2; w++)
            for (unsigned l = 0; l < 3; l++) {
                struct rx_setup s = { RX_USB, 100, wide[w], 0, agc[a], LP_SHARP };
                float before, tx, after, top, loud;

                rx_ssb.reset(&s);
                run(500, 0.0003f, 0, &top);
                before = run(500, 0.0003f, 0, &loud);
                tx = run(1000, leak[l], 1, &top);
                CHECK(tx < before - 20);                /* our own transmitter not heard */
                run(40, leak[l], 0, &top);              /* the switches still turning */
                CHECK(top < 0.001f);
                run(60, 0.0003f, 0, &top);
                CHECK(top < 2 * loud);                  /* no crash of sound as it comes back */
                after = run(200, 0.0003f, 0, &top);
                if (fabsf(after - before) > 3)
                    printf("AGC %.1f s, %.0f Hz, leak %.3f: %.0f dB before, %.0f after\n", agc[a], wide[w], leak[l], before, after);
                CHECK(fabsf(after - before) <= 3);
            }
    /* AGC OFF has no gain to lose: as before */
    {
        struct rx_setup s = { RX_USB, 100, 2500, 0, 0, LP_SHARP };
        float top, before, after;

        rx_ssb.reset(&s);
        run(100, 0.01f, 0, &top);
        before = run(200, 0.01f, 0, &top);
        run(200, 0.01f, 1, &top);
        after = run(200, 0.01f, 0, &top);
        CHECK(fabsf(after - before) <= 3);
    }
    return check_done("test_agc_tx");
}
