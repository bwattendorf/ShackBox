/* Transmit: the transmit IF's samples (tx.c). */

#ifndef TX_H
#define TX_H

void tx_test(int w);            /* the ARM's 7E word: a test signal */
void tx_tone(int w);
/* the 6F word, ours: 6F 00 LLLL, SSB's and AM's peak, L / 32768 (0: the
   default); the ALC (tx.c) */
void tx_peak(int w);
/* the 6A word, ours: 6A 00 0E LL, COMP on (E 1) at level LL 0..10 */
void tx_comp(int w);
/* COMP's meter while transmitting with it, dB x 10 (0..200); -1 none */
int tx_comp_meter(void);
/* the 74 word (a test): 74 00 00 mm, the modulator of mode mm (rx.h)
   whatever the mode; 0: the mode's own. Bit 8 (74 00 01 mm): the
   digital modes' frequency inverted. */
/* bit 9 (74 00 02 00): a digital mode's carrier only while the ARM's words say on */
void tx_force(int w);
/* the 22 word: its low byte, SSB's TX bandwidth (TBW), for the next
   transmission: 13 WIDE 100..2900 Hz, 19 MID 300..2700, 1C NAR
   500..2500 (bits 3..2 and 1..0 the edges: tx.c) */
void tx_tbw(int w);
/* the 7B word's source (main.c): 4, the ARM's sound, at a fixed data
   level instead of the microphone's gain */
void tx_source(int src);
/* ISB's other sideband (tx.c, ShackBox): the PC's sound, -1..1, before
   each tx_frame(). 1 while it goes out. tx_source() takes the 7B word's
   low byte: bits 2..0 the source, 3 the PC's sound on the other sideband,
   4 the source on the lower, 5 the ARM lets ISB transmit */
int tx_other(float pc);

/* One 48 kHz sample of the transmit IF, into *i, *q (slots 0, 1), for
   the receiver's mode code @mode (rx.h), the microphone's sample @mic;
   @on: the transmit bit. Ramps down after it goes off. */
void tx_frame(int on, int mode, float mic, float *i, float *q);

#endif
