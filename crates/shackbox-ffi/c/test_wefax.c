/* Host check of the WEFAX C interface the way the ShackBox firmware would
 * call it: widths and times, refused settings, then an IOC 576 chart at
 * 120 LPM sent by the library with a 500 ppm fast clock and read back
 * through the same interface (slant measured, lines in order, the bar
 * upright, End from the stop tone); then the same chart as the
 * transmitter's frequency (sbx_wefax_tx_read_freq), FM-modulated here.
 *   make -C crates/shackbox-ffi/c test_wefax && ./test_wefax */
#include <math.h>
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
    /* the state is memory the caller lends (wefax_if): with none lent the
     * calls do nothing, then an area is lent for the rest of the test */
    if (sbx_wefax_tx_start(576, 120, H, 12006, picture) != 0) fail++;
    if (sbx_wefax_work_init(0, sbx_wefax_work_size()) != -1) fail++;
    static unsigned char *work;
    work = malloc(sbx_wefax_work_size());
    if (!work || sbx_wefax_work_init(work, sbx_wefax_work_size()) != 0) fail++;
    if (sbx_wefax_work_init(work, sbx_wefax_work_size()) != -3) fail++;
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

    /* The same chart as the transmitter's frequency (Q15 of 4000 Hz, the
     * chart started at 24 kHz), FM-modulated here as the radio would, every
     * other sample to 12 kHz, read back the same way (no clock error). */
    static int16_t f[999];
    if (sbx_wefax_tx_start(576, 120, H, 24000, picture) != 1) fail++;
    starts = start_ioc = lines = bad = ends = lost = next_y = 0;
    bar_first = bar_last = 0;
    sbx_wefax_rx_reset();
    double phase = 0;
    long k = 0, m = 0;
    int16_t lo = 32767, hi = -32768;
    uint32_t got;
    while ((got = sbx_wefax_tx_read_freq(f, 999)) > 0) {
        for (uint32_t i = 0; i < got; i++, k++) {
            if (f[i] < lo) lo = f[i];
            if (f[i] > hi) hi = f[i];
            phase += 2 * 3.14159265358979 * (f[i] * 4000.0 / 32768.0) / 24000.0;
            if (k % 2 == 0) {
                buf[m++] = (int16_t)(16000 * sin(phase));
                if (m == 1000) { sbx_wefax_rx_push(buf, 1000); m = 0; }
            }
        }
    }
    sbx_wefax_rx_push(buf, (uint32_t)m);
    printf("as frequency: %ld samples, %.0f..%.0f Hz; starts %d, lines %d, bad %d, ends %d lost %d\n",
           k, lo * 4000.0 / 32768.0, hi * 4000.0 / 32768.0, starts, lines, bad, ends, lost);
    if (k != (5 + 30 + 60 + 5 + 10) * 24000L) fail++;
    if (lo * 4000.0 / 32768.0 < 1499.9 || hi * 4000.0 / 32768.0 > 2300.1) fail++;
    if (starts != 1 || start_ioc != 576 || lines != H || bad || ends != 1 || lost) fail++;
    printf("%s\n", fail ? "FAIL" : "ok");
    sbx_wefax_work_done();
    free(work);
    return fail ? 1 : 0;
}
