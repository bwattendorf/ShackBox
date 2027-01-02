/* The sums of the console's "scan time" (app/scan_cmd.c): how long after a
 * tune the readings say what the channel is. Pure (tests/test_scan_time.c). */
#ifndef SCAN_TIME_H
#define SCAN_TIME_H

#include <stdint.h>
#include "rx_look.h"

/* one channel's readings over some tunes to it */
struct scan_time {
    int tunes, taken;                   /* asked; tuned (radio.hz there) */
    int lost;                           /* no reading of it in the time given */
    int unlocked;                       /* readings with the LO not locked */
    int hz_ms, sent_ms, first_ms, second_ms;    /* most over the tunes, from the tune asked: radio.hz there, the
                                           frequency with the sub-CPU, the first and second reading of it there */
    int open_n;                         /* most readings of it until the squelch was open for it */
    int wrong_ms;                       /* the latest reading, in ms on the channel (there_ms), that did not say
                                           what the channel is; -1 none */
    int jump;
    /* the tune going on */
    int n, opened;
};

void scan_time_tune(struct scan_time *t);       /* a tune asked */
void scan_time_hz(struct scan_time *t, int ms); /* radio.hz there, @ms after */
/* a reading of the channel @ms after the tune was asked; @right: it says
 * what the channel is (busy or empty), @open the squelch */
void scan_time_read(struct scan_time *t, int ms, const struct radio_look *r, int right, int open);
void scan_time_end(struct scan_time *t);
/* the constant this measures: the ms a reading may count from: the latest
 * wrong one, a reading's spacing (10 ms) and half as much again over it */
int scan_time_set(const struct scan_time *t);

#endif
