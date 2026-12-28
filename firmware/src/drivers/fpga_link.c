/* Open705's FPGA design as ShackBox's ARM talks to it: fpga_link.h */
#include "fpga_link.h"

int radio_fpga_ours;

uint32_t fpga_link_formats(void)
{
    return 0x1A000001u;
}

uint32_t fpga_link_word00(int tx, uint32_t rest)
{
    return (tx ? FPGA_LINK_TX : 0) | rest;
}

static volatile int keyed;              /* the last 00 word out had FPGA_LINK_TX */
static volatile int forced;             /* forced off since the last key-up */

uint32_t fpga_link_out(uint32_t w)
{
    if (w >> 24 == 0) {                 /* a 00 word */
        if (forced)
            w &= ~FPGA_LINK_TX;
        keyed = (w & FPGA_LINK_TX) != 0;
    }
    return w;
}

uint32_t fpga_link_force_off(uint32_t rest)
{
    forced = 1;
    return keyed ? fpga_link_word00(0, rest & ~FPGA_LINK_TX & 0x00FFFFFFu) : 0;
}

int fpga_link_off_due(void)
{
    return forced && keyed;
}

void fpga_link_key_up(void)
{
    forced = 0;
}

int fpga_link_keyed(void)
{
    return keyed;
}

uint32_t fpga_link_adc_hz(uint32_t hz, uint32_t tuned)
{
    if (tuned < FPGA_LINK_MIX_HZ)
        return hz;
    return FPGA_LINK_MIX_AT + tuned % 1000000u + (hz - tuned);
}

uint32_t fpga_link_scope_centre(uint32_t centre, uint32_t tuned)
{
    /* bit 24 of the Hz in the 17's bit 0 */
    return 0x16000000u | (fpga_link_adc_hz(centre, tuned) & 0x1FFFFFF);
}

void fpga_link_scope_rate(int khz, uint32_t w[2])
{
    uint32_t span = (uint32_t)khz * 1000;
    uint32_t r = (uint32_t)(64512000ull * 4 / 5 / span), n = 0;
    uint64_t r4;

    if (r < 1)
        r = 1;
    if (r > 16384)
        r = 16384;
    r4 = (uint64_t)r * r * r * r;
    while ((1ull << n) < r4)
        n++;                            /* the top bit of R^4 */
    w[0] = 0x18000000u | (uint32_t)(n > 6 ? n - 6 : 0) << 16 | r;
    w[1] = 0x19000000u | (span / 100 & 0xFFFFFF);
}

uint32_t fpga_link_scope_clamp(uint32_t c, uint32_t hz, uint32_t span)
{
    /* From 25 MHz up the front end mixes the band down, and the ADC sees
     * a station at 25 162 000 Hz + its part below 1 MHz
     * (fpga_link_adc_hz): the window is pushed in there, in the ADC's
     * terms. How wide the front end's IF lets through there is to be
     * seen on the screen. */
    int64_t d = hz < FPGA_LINK_MIX_HZ ? 0 : (int64_t)(FPGA_LINK_MIX_AT + hz % 1000000u) - hz;
    int64_t a = (int64_t)c + d, half = span / 2;

    if (span >= FPGA_LINK_TOP_HZ)
        a = FPGA_LINK_TOP_HZ / 2;
    else if (a < half)
        a = half;
    else if (a > (int64_t)FPGA_LINK_TOP_HZ - half)
        a = (int64_t)FPGA_LINK_TOP_HZ - half;
    return (uint32_t)(a - d);
}

int fpga_link_scope_max_khz(void)
{
    return (int)(FPGA_LINK_TOP_HZ / 1000);
}
