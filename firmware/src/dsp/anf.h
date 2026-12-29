/* The auto notch (anf.c), ShackBox's: FUNCTION's NOTCH AUTO (#159). The
   textbook adaptive notch: a slow normalised LMS predictor guesses each
   sample from ones ANF_GAP and more before it. Only a steady tone (a
   carrier, a tuner) can be guessed from that far back for long: the guess
   is taken away and the rest, the voice, stays.

   The ARM's word, as the stock firmware sends it (docs/ic705/DSP.md):

     00 .. 1. ..   the 00 word's bit 12: on (radio.c func_word)

   On what is heard alone, as rxf.h's filters. Receive only. */

#ifndef ANF_H
#define ANF_H

#define ANF_TAPS 64             /* 5.3 ms at 12 kHz */
#define ANF_GAP  64

extern int anf_on;

/* the 00 word: on or off (bit 12); turned on, it starts afresh */
void anf_funcs(int w);
/* one 48 kHz sample in, one out (about 0.7 ms late, 4.5 kHz wide) */
float anf_frame(float a);

#endif
