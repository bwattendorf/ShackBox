/* ARDOP's station identification (ardop_id.c): the call sign in Morse,
 * as 12 kHz audio for the shared transmit path (gen_tx.h, AUDIO), so
 * ardop_tx.c can put it in front of a frame or send it alone at the end.
 *
 * 47 CFR 97.119(a): the station's call sign at the end of each
 * communication and at least every 10 minutes during it; (b)(1): by CW
 * at no more than 20 words a minute. The library's ARQ session sends no
 * ID frame (shackbox-modes crates/ardop: "the ten-minute ID frame is not
 * sent"), so the firmware sends this. It is a keyed audio tone on SSB
 * (J2A, as ARDOP programs' own CW ID), not a keyed carrier: see
 * docs/TX_STATUS.md for that note. Pure computation: no task, no
 * hardware; host-tested (tests/test_ardop_id.c). */
#ifndef ARDOP_ID_H
#define ARDOP_ID_H

#include <stdint.h>

#define ARDOP_ID_RATE  12000            /* gen_tx's AUDIO rate */
#define ARDOP_ID_WPM   20               /* 97.119(b)(1): 20 at most; the fastest, so the shortest */
#define ARDOP_ID_HZ    1500             /* the middle of ARDOP's passband: 8 samples a cycle */
#define ARDOP_ID_LEVEL 23000            /* about -3 dBFS: a single tone under TX_AUDIO.md's -1 dBFS */
#define ARDOP_ID_EDGE  60               /* 5 ms raised-cosine rise and fall in each mark */
/* a dot: PARIS timing, 1.2 s / wpm; 60 ms, 720 samples at 20 wpm */
#define ARDOP_ID_UNIT  (ARDOP_ID_RATE * 6 / 5 / ARDOP_ID_WPM)
#define ARDOP_ID_CALL_MAX 10            /* characters of a call ("K1ABC/VE3" fits) */

struct ardop_id {
    uint8_t el[ARDOP_ID_CALL_MAX * 12]; /* the elements: bit 7 key down, bits 0..6 units */
    int n_el, at;                       /* elements, the one sounding */
    uint32_t in;                        /* samples into it */
    uint32_t total, done;               /* samples in all, given out */
};

/* the call @call as Morse (upper or lower case, A-Z, 0-9 and /; no
 * "DE", nothing else): its length in samples, or -1 refused (empty, more
 * than ARDOP_ID_CALL_MAX, another character), @d left empty */
int ardop_id_begin(struct ardop_id *d, const char *call);
/* up to @n samples into @out; fewer only at its end, 0 once out */
int ardop_id_read(struct ardop_id *d, int16_t *out, int n);
/* @call's length in samples, -1 refused (as ardop_id_begin) */
int ardop_id_samples(const char *call);

#endif
