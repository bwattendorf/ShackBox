/* The vocoder's self-test and timing (voc_bench.c). */
#ifndef VOC_BENCH_H
#define VOC_BENCH_H

#include <stdint.h>
#include "ambe.h"

typedef uint32_t (*voc_ticks_fn)(void);

struct voc_bench_result {
    int frames;                         /* frames out of the encoder */
    uint32_t crc_bits, crc_pcm;         /* CRC-32 of the frames, of the decoded sound */
    uint32_t enc_total, enc_max;        /* the encoder's time, in ticks: all, longest frame */
    uint32_t dec_total, dec_max;        /* the decoder's */
};

/* the encoder and decoder it runs: the caller's, for the bench's time
 * only (on the radio from the heap, app/voc_cmd.c) */
struct voc_bench_work {
    ambe_encoder enc;
    ambe_decoder dec;
};

/* @frames frames of the test voice (20 ms each), timed with @ticks, through
 * @w's encoder and decoder (made new here) */
void voc_bench(int frames, voc_ticks_fn ticks, struct voc_bench_work *w, struct voc_bench_result *r);

#endif
