/* MAIN tunes the radio on a page of a digital mode, and the page opens on
 * the mode's usual frequency of the band the radio is on (kit_page.h
 * .tune). Pure: the lists and the sums; kit_page.c asks and tunes.
 * tests/test_kit_tune.c, docs/MODE_TUNING.md. Receive only. */
#ifndef KIT_TUNE_H
#define KIT_TUNE_H

#include <stdint.h>

struct kit_spot {
    uint32_t hz;                        /* the dial */
    uint8_t mode;                       /* KIT_* */
    uint8_t up;                         /* its stations go on this many kHz above it */
};

struct kit_tune {
    const struct kit_spot *spots;       /* the band's first is the one the page opens on */
    int n;                              /* 0: MAIN tunes, no list */
    int step;                           /* Hz a step of MAIN, turned slowly */
    unsigned modes;                     /* 1 << KIT_*: what else the page can use */
};

extern const struct kit_tune kit_tune_psk, kit_tune_rtty, kit_tune_olivia, kit_tune_hell, kit_tune_sstv, kit_tune_knob;

/* the band's metres, 0 none of the amateur's HF ones and 6 m */
int kit_tune_band(uint32_t hz);
/* the page opens with the radio on @hz in @mode: 1 and where to go
 * (*to_hz, *to_mode); 0 as it is: near the usual frequency already, no list
 * for this band, or on RTTY and in RTTY mode (the operator's choice) */
int kit_tune_open(const struct kit_tune *t, uint32_t hz, int mode, uint32_t *to_hz, int *to_mode);

struct kit_spin { uint32_t at; int rate, way; };
/* @steps of MAIN at @now ms: the Hz to go; faster turned, longer steps */
int32_t kit_tune_turn(struct kit_spin *s, int steps, uint32_t now, int step);

#endif
