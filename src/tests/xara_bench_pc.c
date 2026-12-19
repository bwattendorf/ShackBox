/* xara_bench_pc: the PC's side of XARA.BIN's receive-only timing ("xara
 * bench", docs/XARA_APP.md). The same noise (xorshift32 from
 * XARA_BENCH_SEED, 12 bits about 0, apps/xara/xara.c xara_bench_noise)
 * through a receiving station of shackbox-modes' host library at the same
 * bandwidth, in blocks of 120 samples at 12 kHz, as fast as it goes: the
 * PC's milliseconds per second of audio, to set beside the radio's.
 * Then, as a second figure, a call: station A's ConReq recorded and played
 * to a station B that listens (its decoder and its answer run too).
 *
 *   make -C src xara-bench-pc && src/build/test/xara_bench_pc [HZ [SECONDS]]
 *
 * Receives only; nothing here or on the radio transmits. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "shackbox_xara.h"

#define RATE 12000
#define BLK  120
#define SEED 2463534242u                /* apps/xara/xara.h XARA_BENCH_SEED */

static void noise(uint32_t *x, int16_t *out, int n)
{
    uint32_t v = *x;

    for (int i = 0; i < n; i++) {
        v ^= v << 13;
        v ^= v >> 17;
        v ^= v << 5;
        out[i] = (int16_t)((int32_t)(v & 0x0FFF) - 0x800);
    }
    *x = v;
}

static double now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    int mode = argc > 1 ? atoi(argv[1]) : 2300, seconds = argc > 2 ? atoi(argv[2]) : 60;
    int16_t in[BLK], out[BLK];
    static int16_t call[RATE * 20];
    uint32_t x = SEED, peak = 0;
    long n = 0, total = (long)seconds * RATE, call_n = 0;
    double t0, cpu;
    int answered = 0;

    if (seconds < 1 || sbx_xara_init("N0CALL", mode)) {
        fprintf(stderr, "xara_bench_pc: HF 500, 2300 or 2750; seconds 1 or more\n");
        return 2;
    }
    sbx_xara_listen(0);                 /* as on the radio: receiving only */
    cpu = 0;
    while (n < total) {
        noise(&x, in, BLK);
        t0 = now();
        sbx_xara_hf_process(in, out, BLK);
        cpu += now() - t0;
        n += BLK;
    }
    sbx_xara_heap_used(&peak);
    sbx_xara_stop();
    printf("xara bench (PC): HF %d Hz, %ld ms of noise in %.0f ms: %.1f ms a second of audio\n", mode,
           n * 1000 / RATE, cpu * 1000, cpu * 1000 * RATE / n);

    /* the call: A's first frames recorded, then played to B */
    if (sbx_xara_init("N0CALL", mode) || sbx_xara_connect("K1ABC"))
        return 1;
    for (int b = 0; b < (int)(sizeof call / sizeof call[0]) / BLK; b++) {
        for (int i = 0; i < BLK; i++)
            in[i] = 0;
        sbx_xara_hf_process(in, call + call_n, BLK);
        call_n += BLK;
    }
    sbx_xara_stop();
    if (sbx_xara_init("K1ABC", mode))
        return 1;
    cpu = 0;
    for (long i = 0; i + BLK <= call_n; i += BLK) {
        t0 = now();
        sbx_xara_hf_process(call + i, out, BLK);
        cpu += now() - t0;
        if (sbx_xara_ptt())
            answered = 1;
    }
    sbx_xara_stop();
    printf("xara bench (PC): HF %d Hz, a call heard: %ld ms of audio in %.0f ms: %.1f ms a second%s\n", mode,
           call_n * 1000 / RATE, cpu * 1000, cpu * 1000 * RATE / call_n, answered ? " (answered)" : "");
    return 0;
}
