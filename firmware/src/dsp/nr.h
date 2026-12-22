/* The noise reduction (nr.c): ShackBox's, small on purpose and easy to
   replace. A textbook adaptive line enhancer: a normalised LMS predictor
   guesses each sample from the ones a little before it; what can be
   guessed (tones, the harmonics of a voice) is the signal, what cannot
   (white noise) is not. The output mixes the guess into the audio by the
   level. Written from the textbook method, nothing copied. (cloud/nr-lab
   designs a stronger NR on the PC; this one is the first, and its two
   functions are all the SHARC program needs to swap it.)

   The ARM's words, as the stock firmware sends them (docs/ic705/DSP.md,
   "NB and NR levels"):

     00 .. 2. ..   the 00 word's bit 13: NR on (radio.c func_word)
     46 00 00 LL   LL the level, 0..15 (stock's default 4): the guess's
                   share of the output, (LL + 1) / 16

   It runs on the receive machine's audio, after its AGC, at 12 kHz (the
   audio low-passed to 4.5 kHz and taken one in four; back to 48 kHz the
   same way), only while receiving and not in WFM nor the digital voice
   modes (main.c). Receive only. */

#ifndef NR_H
#define NR_H

#define NR_TAPS 64              /* the predictor: 5.3 ms at 12 kHz */

extern int nr_on;               /* the 00 word's bit 13 (nr_funcs) */

/* the 46 word: the level */
void nr_word(int w);
/* the 00 word: NR on or off (bit 13); turned on, it starts afresh */
void nr_funcs(int w);
/* the filters' and the predictor's states to zero */
void nr_reset(void);
/* one 48 kHz audio sample in, one out (about 0.7 ms late) */
float nr_frame(float a);

#endif
