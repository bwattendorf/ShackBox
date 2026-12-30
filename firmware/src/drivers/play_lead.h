/* Where the writer of play_tx.c's ring goes on: how far ahead of the DMA,
 * in ring words (96 a ms: 48 kHz, two slots). Pure, tested on a PC
 * (tests/test_play_lead.c).
 *
 * Sound is 20 ms ahead (the frames' jitter and the decoder's time). A
 * transmitter's frequency is 60 ms ahead: the voc task makes it from the
 * microphone's samples as they come, and when it is held up, by a page
 * being drawn say, a shorter lead ran out: a hole in the transmission, and
 * a picture lost its blocks there. The microphone's samples wait
 * meanwhile, so the lead is back after it. */
#ifndef PLAY_LEAD_H
#define PLAY_LEAD_H

#include <stdint.h>

#define PLAY_LEAD_SOUND 1920            /* 20 ms */
#define PLAY_LEAD_TX    5760            /* 60 ms */
#define PLAY_LEAD_MIN   480             /* 5 ms: nearer, and it is set again */
#define PLAY_LEAD_MAX   9600            /* 100 ms: a DMR burst brings 60 ms at once */

enum { PLAY_ON, PLAY_OVER, PLAY_RESET };

/* the writer is @ahead words in front (one overtaken by the DMA: nearly
 * the whole ring); @over: the first after a gap; @tx: a transmitter's.
 * PLAY_ON: it goes on there; else it is put *@lead in front, for a new
 * over or because it had run out */
static inline int play_lead(uint32_t ahead, int over, int tx, uint32_t *lead)
{
    *lead = tx ? PLAY_LEAD_TX : PLAY_LEAD_SOUND;
    if (over)
        return PLAY_OVER;
    return ahead < PLAY_LEAD_MIN || ahead > PLAY_LEAD_MAX ? PLAY_RESET : PLAY_ON;
}

#endif
