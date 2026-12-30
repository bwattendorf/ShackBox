/* The arithmetic of a ring that a DMA channel fills half after half, for
 * ever, and a task reads (scope_rx.c). No hardware here: host tested
 * (tests/test_dma_ring.c).
 *
 * Both sides count the words since the start, modulo 2^32: a ring of a
 * power of two words then has word n at n % ring. The DMA's count comes from
 * how many halves were finished (counted when the next is armed) and where
 * it writes now. */
#ifndef DMA_RING_H
#define DMA_RING_H

#include <stdint.h>

/* the DMA's count: @halves finished as counted, writing at index @i of two
 * halves of @half words. A half finished but not counted yet shows: @i is
 * in the other one */
static inline uint32_t dma_ring_at(uint32_t halves, uint32_t i, uint32_t half)
{
    if ((halves ^ i / half) & 1)
        halves++;
    return halves * half + i % half;
}

/* the words to read now, from @rd up to @at, at most @chunk; -1: more than
 * @most waiting, so all of them are to be left out */
static inline int dma_ring_take(uint32_t rd, uint32_t at, uint32_t most, uint32_t chunk)
{
    uint32_t n = at - rd;

    return n > most ? -1 : (int)(n > chunk ? chunk : n);
}

#endif
