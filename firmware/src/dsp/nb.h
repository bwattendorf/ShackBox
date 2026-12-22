/* The noise blanker (nb.c): impulses taken out of the main receiver's IQ
   before the receive machine's filters, where they are still short.
   ShackBox's; written from the textbook method (a pulse far above the
   average power is gated off for a while), nothing copied.

   The ARM's words, as the stock firmware sends them (docs/ic705/DSP.md,
   "NB and NR levels"):

     00 .. 4. ..   the 00 word's bit 14: NB on (radio.c func_word)
     24 DD WW LL   DD DEPTH - 1 (1..10: 6 dB of blanking each), WW WIDTH
                   (0..255: the gate held 2 to 34 samples after the pulse,
                   0.04 to 0.7 ms), LL LEVEL (0..255: a pulse 40 to 8
                   times the average power, 16 to 9 dB, sets it off);
                   stock's default 24077F80

   It runs only while receiving, on the IQ machines' input (main.c: not in
   WFM nor the digital voice modes), on a copy: the calibration's IQ
   (fcal.c) stays as it came. Receive only. */

#ifndef NB_H
#define NB_H

#include "rx.h"

#define NB_DELAY 4              /* the look-ahead, samples: a pulse is seen
                                   that long before it comes out, so the gate
                                   is already shut (NB_RAMP) */

extern int nb_on;               /* the 00 word's bit 14 (nb_funcs) */

/* the 24 word: depth, width and level */
void nb_word(int w);
/* the 00 word: NB on or off (bit 14); turned on, it starts afresh */
void nb_funcs(int w);
/* states to zero: the average learnt again (256 samples) before a gate */
void nb_reset(void);
/* one frame's IQ, in place, NB_DELAY frames late; while nothing is gated,
   exactly the samples that came in */
void nb_frame(struct rx_frame *f);
/* the samples gated so far (any gain below 1), for the tests */
extern int nb_gated;

#endif
