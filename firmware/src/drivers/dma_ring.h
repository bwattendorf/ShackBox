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

/* A reader that comes late: counted, and when the log is to say so. Late
 * with nothing left out costs nothing and can go on for hours (a page
 * drawn again and again), and the log goes to the card: said the first
 * time only. Words left out are a loss: said, a line a minute at most. */
#define DMA_LATE_GAP_MS 60000
struct dma_late {
    uint32_t times, longest, lost;      /* since the start: late, ms at most; times left out */
    uint32_t told;                      /* lost, as the last line had it */
    uint32_t since;                     /* ms since the line before, up to DMA_LATE_GAP_MS */
    int said, said_lost;
};

/* each look at the ring: @ms since the one before, late over @limit, @lost
 * times left out now. 1: a line for the log */
static inline int dma_late(struct dma_late *l, uint32_t ms, uint32_t limit, uint32_t lost)
{
    l->since = l->since + ms < DMA_LATE_GAP_MS ? l->since + ms : DMA_LATE_GAP_MS;
    l->lost += lost;
    if (ms > limit) {
        l->times++;
        if (ms > l->longest)
            l->longest = ms;
    }
    if (l->lost != l->told ? l->said_lost && l->since < DMA_LATE_GAP_MS : l->said || !l->times)
        return 0;
    l->said = 1;
    l->said_lost |= l->lost != l->told;
    l->told = l->lost;
    l->since = 0;
    return 1;
}

#endif
