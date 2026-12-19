/* Host check of the XARA C interface the way the ShackBox firmware would
 * call it: place an HF call and keep the audio sent while PTT is on; then
 * be the called station, hear that audio and answer it (PTT on again).
 * FM: the frequency path runs and HF audio is refused.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_xara.h"

#define BLK 120 /* 10 ms at 12 kHz */
static int16_t call_audio[12000 * 40];
static int call_len;
static unsigned char pool[24u << 20]; /* checked only: a PC uses its own heap */

static int heap_spans(void)
{
    uint32_t min = sbx_xara_heap_min(), half = min / 2 + 4096;
    if (sbx_xara_heap(pool, min)) return 1;                          /* one span */
    if (sbx_xara_heap2(pool, half, pool + min, half)) return 2;      /* two apart */
    if (sbx_xara_heap2(pool, half, pool + half, half)) return 3;     /* touching */
    if (sbx_xara_heap2(pool, half, pool + half / 2, half) == 0) return 4; /* overlap */
    if (sbx_xara_heap2(pool + half / 2, half, pool, half) == 0) return 5;
    if (sbx_xara_heap2(pool, min / 4, pool + min, min / 4) == 0) return 6; /* too small */
    if (sbx_xara_heap2(pool, min, NULL, 16) == 0) return 7;
    if (sbx_xara_heap2(NULL, 0, pool, min) == 0) return 8;
    if (sbx_xara_heap_add(pool + min, 4096)) return 9;                /* one more span */
    if (sbx_xara_heap_add(pool + min, 16) == 0) return 10;             /* too small */
    if (sbx_xara_heap_add(NULL, 4096) == 0) return 11;
    return 0;
}

int main(void)
{
    int16_t rx[BLK] = {0}, tx[BLK];
    if (sbx_xara_state() != -1) return 1;
    if (heap_spans()) return 30 + heap_spans();
    if (sbx_xara_heap_need(2300) < sbx_xara_heap_min()) return 40;
    if (sbx_xara_heap_need(500) < sbx_xara_heap_need(2300)) return 41;
    if (sbx_xara_heap_need(SBX_XARA_FM_NARROW) < sbx_xara_heap_need(500)) return 42;
    if (sbx_xara_heap_need(1000) != 0) return 43;
    if (sbx_xara_init("N0CALL", 1000) == 0) return 2;          /* refused */
    if (sbx_xara_init("N0 CALL", 2300) == 0) return 3;
    if (sbx_xara_init("N0CALL", 2300)) return 4;
    if (sbx_xara_heap2(pool, sbx_xara_heap_min(), NULL, 0) == 0) return 29; /* session runs */
    if (sbx_xara_state() != SBX_XARA_ST_LISTEN) return 5;
    if (sbx_xara_fm_process(rx, tx, BLK) == 0) return 6;       /* HF mode */
    if (sbx_xara_connect("K1ABC")) return 7;
    if (sbx_xara_state() != SBX_XARA_ST_CONNECTING) return 8;

    /* Keep what the first keyed burst sends. */
    int keyed = 0, done = 0;
    for (int b = 0; b < 3000 && !done; b++) {
        if (sbx_xara_hf_process(rx, tx, BLK)) return 9;
        if (sbx_xara_ptt()) keyed = 1;
        if (keyed && call_len + BLK <= (int)(sizeof call_audio / sizeof call_audio[0])) {
            memcpy(call_audio + call_len, tx, sizeof tx);
            call_len += BLK;
        }
        int ev;
        while ((ev = sbx_xara_event()))
            if (ev == SBX_XARA_EV_PTT_OFF) done = 1;
    }
    int peak = 0;
    for (int i = 0; i < call_len; i++) {
        int a = call_audio[i] < 0 ? -call_audio[i] : call_audio[i];
        if (a > peak) peak = a;
    }
    if (!done || call_len < 12000 || peak < 3000) {
        printf("FAIL: call burst done %d, %d samples, peak %d\n", done, call_len, peak);
        return 10;
    }

    /* The called station hears it and answers. */
    if (sbx_xara_init("K1ABC", 2300)) return 11;
    for (int b = 0; b < 100; b++) sbx_xara_hf_process(rx, tx, BLK);
    for (int i = 0; i + BLK <= call_len; i += BLK) sbx_xara_hf_process(call_audio + i, tx, BLK);
    int answered = 0, state = -1;
    for (int b = 0; b < 1000 && !answered; b++) {
        sbx_xara_hf_process(rx, tx, BLK);
        state = sbx_xara_state();
        if (sbx_xara_ptt()) answered = 1;
    }
    if (!answered || state != SBX_XARA_ST_CONNECTING) {
        printf("FAIL: answered %d state %d\n", answered, state);
        return 12;
    }
    sbx_xara_abort();

    /* FM: the 24 kHz frequency path. */
    if (sbx_xara_init("N0CALL", SBX_XARA_FM_NARROW)) return 13;
    if (sbx_xara_hf_process(rx, tx, BLK) == 0) return 14;      /* FM mode */
    int16_t disc[240] = {0}, freq[240];
    if (sbx_xara_connect("K1ABC")) return 15;
    int fm_keyed = 0;
    for (int b = 0; b < 400; b++) {
        if (sbx_xara_fm_process(disc, freq, 240)) return 16;
        if (sbx_xara_ptt()) fm_keyed = 1;
    }
    if (!fm_keyed) return 17;
    sbx_xara_stop();
    if (sbx_xara_state() != -1) return 18;

    printf("PASS xara: HF call burst %d samples (peak %d) answered by the called station; FM path keyed\n", call_len,
           peak);
    return 0;
}
