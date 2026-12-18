/* SSB's speech compressor, COMP (txcomp.c).

   COMP: the microphone's audio (not the ARM's sound, not the test
   signals) brought up towards COMP_TARGET of full scale by a gain that
   follows its envelope (fast up, slow down), at most the level's:
   0 off (the audio as before), 1..10 1.5 dB a step, 15 dB at 10. Before
   the Weaver stage, so its products are filtered to the TBW like the
   speech; the peak limiter after it (txlim.c) still holds |z| at its
   ceiling, so COMP raises the average power, never the peak.
   The word 6A 00 00 LL, LL the level (radio.c, from MULTI's COMP). */

#ifndef TXCOMP_H
#define TXCOMP_H

#define COMP_LEVELS 10
#define COMP_TARGET 0.5f        /* the envelope COMP aims at, of full scale */

void txcomp_word(int w);        /* a 6A word (main.c) */
void txcomp_reset(void);        /* at each transmission's start */
/* one sample of the microphone's audio: compressed (level 0: as it is) */
float txcomp_run(float a);
int txcomp_level(void);

#endif
