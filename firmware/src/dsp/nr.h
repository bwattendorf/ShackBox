/* The noise reduction (nr.c), ShackBox's (#145): the noise in each narrow
   band of the audio is measured, and each band turned down by how much of
   it is noise. The textbook short-time Wiener filter (a 21 ms window, half
   overlapped; the noise by its minimum over 1.5 to 3 s; the signal by the
   "decision directed" estimate, which keeps the residue from tinkling).
   Written from the textbook methods, nothing copied. Up to v1.0.0-rc.2 a
   small LMS predictor was here (anf.c is made from it).

   The ARM's words, as the stock firmware sends them (docs/ic705/DSP.md,
   "NB and NR levels"):

     00 .. 2. ..   the 00 word's bit 13: NR on (radio.c func_word)
     46 00 00 LL   LL the level, 0..15 (stock's default 4): how far noise
                   is turned down, 4 dB at 0, 1.5 dB more a step, 26.5 at 15

   It runs on the receive machine's audio, after its AGC, at 12 kHz (the
   audio low-passed to 4.5 kHz and taken one in four; back to 48 kHz the
   same way), only while receiving and not in WFM nor the digital voice
   modes (main.c). Receive only. */

#ifndef NR_H
#define NR_H

#define NR_N   256              /* the window: 21.3 ms at 12 kHz */
#define NR_HOP (NR_N / 2)

extern int nr_on;               /* the 00 word's bit 13 (nr_funcs) */

/* the 46 word: the level */
void nr_word(int w);
/* the 00 word: NR on or off (bit 13); turned on, it starts afresh */
void nr_funcs(int w);
/* the filters' and the estimates' states to zero */
void nr_reset(void);
/* one 48 kHz audio sample in, one out (about 33 ms late) */
float nr_frame(float a);

#endif
