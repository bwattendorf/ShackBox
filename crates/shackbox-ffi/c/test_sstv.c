/* Host check of the SSTV C interface the way the ShackBox firmware would call
 * it: sizes and times of every mode, the receive mask (only Martin at start),
 * then a PD120 picture (640 x 496, two lines a call) sent by the library and
 * read back through the same interface with PD120 enabled; then a Martin
 * M1 picture through a receiver in the caller's memory (sbx_sstv_rxw_*),
 * the way the firmware gets it without the library's static receiver.
 *   make -C crates/shackbox-ffi/c test_sstv && ./test_sstv */
#include <stdio.h>
#include <stdlib.h>
#include "shackbox_sstv.h"

static int starts, start_mode, lines, bad, ends, next_y, lost;

static void on_start(int mode) { starts++; start_mode = mode; }
static void on_line(int y, const uint8_t *rgb)
{
    /* Green follows the line (0..495 scaled to 0..247), red the column. */
    int g = rgb[3 * 320 + 1], r = rgb[3 * 320];
    if (y != next_y || abs(g - y / 2) > 10 || abs(r - 320 * 255 / 639) > 10) bad++;
    next_y = y + 1;
    lines++;
}
static void on_end(int l) { ends++; lost = l; }
static void picture(int y, uint8_t *rgb)
{
    for (int x = 0; x < 640; x++) {
        rgb[3 * x] = (uint8_t)(x * 255 / 639);
        rgb[3 * x + 1] = (uint8_t)(y / 2);
        rgb[3 * x + 2] = 100;
    }
}

/* Martin M1 lines into the work-area receiver: green follows the line. */
static int w_starts, w_mode, w_lines, w_bad, w_ends;
static void w_start(int mode) { w_starts++; w_mode = mode; }
static void w_line(int y, const uint8_t *rgb) { if (abs(rgb[3 * 160 + 1] - y / 2) > 10 && y > 2) w_bad++; w_lines++; }
static void w_end(int l) { if (!l) w_ends++; }
static void w_picture(int y, uint8_t *rgb)
{
    for (int x = 0; x < 320; x++) {
        rgb[3 * x] = (uint8_t)(x * 255 / 319);
        rgb[3 * x + 1] = (uint8_t)(y / 2);
        rgb[3 * x + 2] = 100;
    }
}

static void send_to(void *mem, int mode)
{
    static int16_t buf[1000];
    static const int16_t tail[600];
    if (!sbx_sstv_tx_start(mode, 12000, w_picture)) { printf("FAIL start\n"); exit(1); }
    uint32_t n;
    while ((n = sbx_sstv_tx_read(buf, 1000)) > 0) sbx_sstv_rxw_push(mem, buf, n);
    sbx_sstv_rxw_push(mem, tail, 600);
}

static int work_area(void)
{
    int fail = 0;
    uint32_t small = sbx_sstv_rxw_size(3), full = sbx_sstv_rxw_size(0x3ff);
    if (!(small * 2 < full)) fail++;
    char *mem = malloc(full + 1);
    if (!mem) return 1;
    void *m = mem + 1; /* any alignment */
    if (sbx_sstv_rxw_init(NULL, full, 3) != -1) fail++;
    if (sbx_sstv_rxw_init(m, small - 1, 3) != -2) fail++;
    if (sbx_sstv_rxw_modes(m, 3) != 0 || sbx_sstv_rxw_busy(m) != 0) fail++; /* refused */
    if (sbx_sstv_rxw_init(m, small, 3) != 0) fail++;
    if (sbx_sstv_rxw_modes(m, 1u << 8 | 3u) != 3u) fail++; /* PD120 does not fit */
    sbx_sstv_rxw_set(m, w_start, w_line, w_end);
    send_to(m, 1);
    printf("M1 in caller memory (%u bytes): starts %d (mode %d), lines %d, bad %d, ends %d\n",
           (unsigned)small, w_starts, w_mode, w_lines, w_bad, w_ends);
    if (w_starts != 1 || w_mode != 1 || w_lines != 256 || w_bad || w_ends != 1) fail++;
    sbx_sstv_rxw_done(m);
    if (sbx_sstv_rxw_modes(m, 3) != 0) fail++;
    free(mem);
    return fail;
}

static void send(int mode)
{
    static int16_t buf[1000];
    static const int16_t tail[600];
    if (!sbx_sstv_tx_start(mode, 12000, picture)) { printf("FAIL start\n"); exit(1); }
    uint32_t n;
    while ((n = sbx_sstv_tx_read(buf, 1000)) > 0) sbx_sstv_rx_push(buf, n);
    sbx_sstv_rx_push(tail, 600);
}

int main(void)
{
    int fail = 0;
    for (int m = 1; m <= 10; m++)
        if (sbx_sstv_seconds(m) < 30 || sbx_sstv_width(m) < 320 || sbx_sstv_height(m) < 240) fail++;
    if (sbx_sstv_width(9) != 640 || sbx_sstv_height(9) != 496 || sbx_sstv_width(19) != 0) fail++;
    sbx_sstv_rx_set(on_start, on_line, on_end);
    sbx_sstv_rx_reset();
    send(9);
    if (starts != 0) { printf("FAIL: PD120 started with only Martin enabled\n"); fail++; }
    if (sbx_sstv_rx_modes(1u << 8 | 3u) != (1u << 8 | 3u)) fail++;
    send(9);
    printf("PD120: starts %d (mode %d), lines %d, bad %d, ends %d lost %d\n", starts, start_mode, lines, bad, ends, lost);
    if (starts != 1 || start_mode != 9 || lines != 496 || bad != 0 || ends != 1 || lost) fail++;
    fail += work_area();
    {   /* the frequency output for the radio's path: as long as the audio, 1100..2300 Hz */
        static int16_t buf[1000];
        uint32_t k, nf = 0, na = 0;
        int range = 0;
        if (!sbx_sstv_tx_start(1, 24000, w_picture)) fail++;
        while ((k = sbx_sstv_tx_read_freq(buf, 1000)) > 0) {
            for (uint32_t i = 0; i < k; i++)
                if (buf[i] < 9011 || buf[i] > 18842) range++;
            nf += k;
        }
        if (!sbx_sstv_tx_start(1, 24000, w_picture)) fail++;
        while ((k = sbx_sstv_tx_read(buf, 1000)) > 0) na += k;
        printf("M1 for the radio: %u frequency samples (%u audio), %d out of range\n", nf, na, range);
        if (nf != na || nf < 24000u * 110 || range) fail++;
    }
    printf("%s\n", fail ? "FAIL" : "ok");
    return fail ? 1 : 0;
}
