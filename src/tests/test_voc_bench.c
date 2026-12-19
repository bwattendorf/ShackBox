/* voc_bench.c with the caller's encoder and decoder (on the radio a block
 * from the heap, never cleared before: app/voc_cmd.c clears it, but the
 * bench must not depend on that): the same frames and sound from a clean
 * block, from one full of junk and from one used before, and the frames'
 * CRC of tests/voc_bench_pc.c for 250 frames (bits 344a0053). The sound's
 * CRC is not checked against a number: it rests on the host's floats (this
 * PC gives 6b3082a3, before and after the encoder and decoder moved out of
 * voc_bench.c's statics; app/voc_cmd.c's comment has 0d2c807f). */
#include <string.h>
#include "host.h"
#include "voc_bench.h"

static uint32_t now;

static uint32_t bench_ticks(void)
{
    return now += 3;
}

static void test_crcs(void)
{
    static struct voc_bench_work w;
    struct voc_bench_result r;

    voc_bench(250, bench_ticks, &w, &r);
    CHECK(r.frames > 240 && r.frames <= 250);
    CHECK_EQ(r.crc_bits, 0x344a0053u);
    CHECK_EQ(r.enc_max, 3u);            /* the ticks around each frame */
}

static void test_any_block(void)
{
    static struct voc_bench_work clean, junk;
    struct voc_bench_result a, b, c;

    voc_bench(60, bench_ticks, &clean, &a);
    memset(&junk, 0xA5, sizeof junk);
    voc_bench(60, bench_ticks, &junk, &b);
    voc_bench(60, bench_ticks, &junk, &c);    /* the same block again, as used */
    CHECK(a.frames > 0);
    CHECK_EQ(b.frames, a.frames);
    CHECK_EQ(b.crc_bits, a.crc_bits);
    CHECK_EQ(b.crc_pcm, a.crc_pcm);
    CHECK_EQ(c.crc_bits, a.crc_bits);
    CHECK_EQ(c.crc_pcm, a.crc_pcm);
}

int main(void)
{
    test_crcs();
    test_any_block();
    return check_done("voc_bench");
}
