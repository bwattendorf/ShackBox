/* How much of the sound given to play_tx.c is still to be sent, by the clock.
 *
 * It was the writer's place in the ring less the DMA's, which goes round: 0
 * only in the one millisecond when the DMA is at the writer, then 170 ms
 * again. Whoever looked every 10 ms mostly missed it, and a transmitter that
 * waits for its last sound stayed on, silent, for up to some seconds
 * [HW, 2026-12-30: 0.5 to 5 s]. tests/test_play_ahead.c */
#ifndef PLAY_AHEAD_H
#define PLAY_AHEAD_H
#include <stdint.h>

/* the time the last of @words (96 a ms) goes out, at a put at @now */
static inline uint32_t play_end_at(uint32_t now, uint32_t words, uint32_t ticks_ms)
{
    return now + words * ticks_ms / 96;
}

/* ms from @now to @end, up to a whole one; 0 passed */
static inline int play_left_ms(uint32_t now, uint32_t end, uint32_t ticks_ms)
{
    int32_t left = (int32_t)(end - now);

    return left <= 0 ? 0 : (int)(((uint32_t)left + ticks_ms - 1) / ticks_ms);
}

/* often, or an @end long passed would be ahead again when the ticks wrap:
 * more than a second behind is kept at @now */
static inline uint32_t play_end_keep(uint32_t now, uint32_t end, uint32_t ticks_ms)
{
    return (int32_t)(now - end) > (int32_t)(1000 * ticks_ms) ? now : end;
}

#endif
