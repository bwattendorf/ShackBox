/* Scanning a card app's short list of channels (ACARS, NAVTEX, ALE): a
 * while on each, staying where something is heard, and on again a while
 * after the last of it. Pure: it says which channel to go to, the page
 * tunes. Receive only. */
#ifndef KIT_SCAN_H
#define KIT_SCAN_H

#include <stdint.h>

struct kit_scan {
    uint32_t dwell_ms;                  /* on a silent channel; set by the page */
    uint32_t hold_ms;                   /* after the last thing heard; set by the page */
    int on, at;                         /* scanning; the channel it is on */
    int heard;                          /* something heard since it came here */
    uint32_t came, last;                /* when it came here; when something was last heard */
};

/* from channel @at, to which the page tunes the radio now */
void kit_scan_start(struct kit_scan *s, int at, uint32_t now_ms);
void kit_scan_stop(struct kit_scan *s);

/* A few times a second: @n channels, @here the one the radio is on (-1
 * none), @busy something is being received. The channel to tune to now, or
 * -1. The radio tuned elsewhere by hand (@here not the scan's channel a
 * second after it came there) ends the scan. */
int kit_scan_turn(struct kit_scan *s, int n, int here, int busy, uint32_t now_ms);

/* the next channel after @at of @n that is not left out (@off, bit 0 the
 * first); @at itself if every other one is */
int kit_scan_next(int n, int at, uint32_t off);

#endif
