/* A scan that has come to another channel of the same digital mode asks the
 * voc task to start the mode's receiver again: else DMR, D-STAR, M17 and
 * sometimes P25 go on with the call it left (dv_look.h anew, issue #295).
 * The gui task asks, the voc task takes it up (voc_cmd.c link_run), or drops
 * it: an ask is never kept for later, when a call may be coming in there.
 * Pure logic, tested by tests/test_dv_look.c. Receive only. */
#ifndef VOC_ANEW_H
#define VOC_ANEW_H

#include <stdint.h>

#define VOC_ANEW_MS 200                 /* an ask older than this is dropped */

struct voc_anew {
    volatile uint32_t hz;               /* the channel it is for; 0: none asked */
    volatile uint32_t at;               /* when */
};

/* @hz 0 takes back one not taken up yet: a signal is being received */
static inline void voc_anew_ask(struct voc_anew *a, uint32_t now_ms, uint32_t hz)
{
    a->at = now_ms;
    __asm__ volatile("" ::: "memory");
    a->hz = hz;
}

/* The radio on @hz_now; @used: the decoder or the transmitter is somebody
 * else's now. 1: start the receiver again. Any ask is gone after it */
static inline int voc_anew_take(struct voc_anew *a, uint32_t now_ms, uint32_t hz_now, int used)
{
    uint32_t hz = a->hz;

    if (!hz)
        return 0;
    a->hz = 0;
    return !used && hz == hz_now && now_ms - a->at < VOC_ANEW_MS;
}

#endif
