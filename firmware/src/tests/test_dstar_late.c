/* D-STAR late entry (modes/dstar_core.c) when the voice bits look like a
 * header's start: joining a call midway, the receiver hunts for the
 * frame sync (a header's) and the data sync (every 21st voice frame). A
 * voice frame whose bits match the frame sync's last 24 within 2 sends it
 * into reading a 660-bit header that is not there; the real data sync
 * then passed unseen, and the voice was found only a sync later, 420 ms
 * on (found 2026-12-24: test_scanner_found's own D-STAR signal missed 2
 * of 41 tries once the encoder's frames changed). Here: noise-free bits
 * with that look-alike, then the data sync and frames: the receiver must
 * give voice frames from the frame after the sync, as it does without
 * the look-alike; and a real header found by hunting still decodes. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "dstar_core.h"

#define FRAME_SYNC24 0x557650u          /* the frame sync's last 24 bits (dstar_core.c FRAME_SYNC) */
#define DATA_SYNC24  0xAAB468u          /* dstar_core.c DATA_SYNC */

static uint32_t seed = 12345;

static int rbit(void)
{
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) & 1;
}

static int bits_n;
static uint8_t bits[4000];

static void put24(uint32_t v)
{
    for (int i = 23; i >= 0; i--)
        bits[bits_n++] = (uint8_t)((v >> i) & 1);
}

static void put_rand(int n)
{
    while (n-- > 0)
        bits[bits_n++] = (uint8_t)rbit();
}

/* bits of a call joined midway: frames' bits (with the look-alike at
 * @look, or none if < 0), then at bit @sync_at the data sync, then 10
 * frames; the first voice event's bit index after the sync (-1: none) */
static int first_voice_after_sync(int look, int *voice_events)
{
    dstar_rx r;
    int sync_end, first = -1;

    bits_n = 0;
    put_rand(look >= 0 ? look : 200);
    if (look >= 0) {
        put24(FRAME_SYNC24);
        put_rand(30);
    }
    put_rand(72);                       /* the last frame's AMBE bits before the sync frame's slow data */
    put24(DATA_SYNC24);
    sync_end = bits_n;
    for (int f = 0; f < 10; f++)
        put_rand(DSTAR_FRAME_BITS);
    dstar_rx_init(&r);
    *voice_events = 0;
    for (int i = 0; i < bits_n; i++)
        if (dstar_rx_bit(&r, bits[i]) == DSTAR_RX_VOICE) {
            ++*voice_events;
            if (first < 0 && i >= sync_end)
                first = i - sync_end;
        }
    return first;
}

static void look_alike_before_the_sync(void)
{
    int plain_n, look_n;
    int plain = first_voice_after_sync(-1, &plain_n);

    printf("no look-alike: first voice %d bits after the sync, %d frames\n", plain, plain_n);
    CHECK(plain >= 0 && plain < DSTAR_FRAME_BITS);
    CHECK(plain_n >= 9);
    for (int look = 0; look <= 300; look += 50) {
        int first = first_voice_after_sync(look, &look_n);
        printf("look-alike at %d: first voice %d bits after the sync, %d frames\n", look, first, look_n);
        CHECK_EQ(first, plain);         /* the same frames as with no look-alike */
        CHECK_EQ(look_n, plain_n);
    }
}

/* a real header found by hunting (preamble, then the frame sync) still
 * decodes: the change must not take headers away */
static void real_header_still_read(void)
{
    uint8_t h[DSTAR_HEADER_BYTES], air[DSTAR_HEADER_BITS], got = 0;
    dstar_rx r;

    memset(h, ' ', sizeof h);
    h[0] = h[1] = h[2] = 0;
    memcpy(&h[DSTAR_H_YOUR], "CQCQCQ  ", 8);
    memcpy(&h[DSTAR_H_MY1], "W1BAW   ", 8);
    dstar_header_fcs(h);
    dstar_header_encode(h, air);
    for (int tries = 0; tries < 50; tries++) {
        dstar_rx_init(&r);
        bits_n = 0;
        put_rand(37 + tries * 13);
        for (int i = 0; i < 64; i++)
            bits[bits_n++] = (uint8_t)(i & 1 ? 0 : 1);      /* bit sync 1010... */
        for (int i = 14; i >= 0; i--)
            bits[bits_n++] = (uint8_t)((0x7650u >> i) & 1); /* the 15-bit frame sync */
        memcpy(&bits[bits_n], air, DSTAR_HEADER_BITS);
        bits_n += DSTAR_HEADER_BITS;
        for (int i = 0; i < bits_n; i++)
            if (dstar_rx_bit(&r, bits[i]) == DSTAR_RX_HEADER && r.header_ok &&
                !memcmp(&r.header[DSTAR_H_MY1], "W1BAW", 5))
                got++;
    }
    printf("real headers read: %d of 50\n", got);
    CHECK_EQ(got, 50);
}

int main(void)
{
    look_alike_before_the_sync();
    real_header_still_read();
    return check_done("test_dstar_late");
}
