/* Host check of the WEFAX C interface the way the ShackBox firmware would
 * call it: widths and times, refused settings, then an IOC 576 chart at
 * 120 LPM sent by the library with a 500 ppm fast clock and read back
 * through the same interface (slant measured, lines in order, the bar
 * upright, End from the stop tone).
 *   make -C crates/shackbox-ffi/c test_wefax && ./test_wefax */
#include <stdio.h>
#include <stdlib.h>
#include "shackbox_wefax.h"

#define W 1810
#define H 120
static int starts, start_ioc, lines, bad, ends, lost, next_y;
static double bar_first, bar_last;

/* The bar's centre: the mean column of the dark pixels near 40 %. */
static double bar(const uint8_t *g)
{
    double s = 0, sx = 0;
    for (int x = 600; x < 900; x++)
        if (g[x] < 50) { s += 50 - g[x]; sx += (50 - g[x]) * (double)x; }
    return s > 0 ? sx / s : -1;
}
static void on_start(int ioc) { starts++; start_ioc = ioc; }
static void on_line(int y, const uint8_t *g, int width)
{
    if (y != next_y || width != W || abs(g[1500] - (100 + y)) > 4) bad++;
    if (y < 10) bar_first += bar(g) / 10;
    if (y >= H - 10) bar_last += bar(g) / 10;
    next_y = y + 1;
    lines++;
}
static void on_end(int l) { ends++; lost = l; }
static void picture(int y, uint8_t *g)
{
    for (int x = 0; x < W; x++) g[x] = (uint8_t)(x >= 724 && x < 814 ? 10 : 100 + y);
}

int main(void)
{
    int fail = 0;
    if (sbx_wefax_width(576) != 1810 || sbx_wefax_width(288) != 905 || sbx_wefax_width(0) != 0) fail++;
    if (sbx_wefax_tx_seconds(576, 120, H) != 5 + 30 + 60 + 5 + 10 || sbx_wefax_tx_seconds(300, 120, H)) fail++;
    if (sbx_wefax_rx_set_lpm(500) || !sbx_wefax_rx_set_lpm(120)) fail++;
    if (sbx_wefax_tx_start(576, 120, H, 12006, picture) != 1) fail++; /* 12 kHz + 500 ppm */
    sbx_wefax_rx_set(on_start, on_line, on_end);
    sbx_wefax_rx_reset();
    static int16_t buf[1000];
    uint32_t n;
    while ((n = sbx_wefax_tx_read(buf, 1000)) > 0) sbx_wefax_rx_push(buf, n);
    int ppm = sbx_wefax_rx_slant_ppm();
    printf("IOC %d: starts %d, lines %d, bad %d, ends %d lost %d, slant %d ppm, bar %.1f -> %.1f, tuning %d Hz\n",
           start_ioc, starts, lines, bad, ends, lost, ppm, bar_first, bar_last, sbx_wefax_rx_tuning_hz());
    if (starts != 1 || start_ioc != 576 || lines != H || bad || ends != 1 || lost) fail++;
    if (abs(ppm - 500) > 10) fail++;
    /* Uncorrected the bar would lean 500e-6 x 110 lines x 1810 pixels
     * = 100 pixels. */
    double lean = bar_last - bar_first;
    if (lean > 2 || lean < -2 || bar_first < 760 || bar_first > 780) fail++;
    if (sbx_wefax_rx_busy()) fail++;
    printf("%s\n", fail ? "FAIL" : "ok");
    return fail ? 1 : 0;
}
