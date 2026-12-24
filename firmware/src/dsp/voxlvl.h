/* VOX's levels (ShackBox, #118): the microphone's and the speaker's, for
   the ARM's VOX (drivers/vox.c decides; this only measures). Receive or
   transmit, every frame (main.c):
     the microphone: its slot as it comes (buf_m slot 1, before MIC GAIN,
       so VOX GAIN alone sets how loud is speech), the peak over each
       report;
     the speaker: what goes to it (after the AF gain, before the side
       tone), a peak follower that falls VOX_LVL_SPK_FALL_S to 1/e, so
       the gaps in the far station's speech still count for anti-VOX.
   Each as a level: 0.5 dB a unit, 255 full scale (0 dBFS), 0 at
   -127.5 dBFS and under.

   The word 5B 00 00 0e from the ARM: e 1, the levels on (the ARM sends it
   when VOX is turned on), 0 off (the default, and at every start: no VOX
   word then, every status answer as before). While on, every
   VOX_LVL_EVERY'th status poll is answered with (armlink.h)
       2A 00 mm ss   mm the microphone's level, ss the speaker's
   instead of the S-meter (or COMP's or BK-IN's word): one word a frame,
   as every status answer. */
#ifndef VOXLVL_H
#define VOXLVL_H

#define VOX_LVL_WORD 0x5B               /* the ARM's word's top byte */
#define VOX_LVL_TAG 0x2A000000          /* the answer: type 2, tag A */
#define VOX_LVL_EVERY 4                 /* polls an answer, while on */
#define VOX_LVL_SPK_FALL_S 0.3f         /* the speaker's follower: to 1/e in this */

void vox_lvl_word(int w);               /* the 5B word */
int vox_lvl_on(void);
/* a frame: the microphone's sample and the speaker's, -1..1 */
void vox_lvl_frame(float mic, float spk);
/* a status poll: 1 and the word in *@w when this one is VOX's (the
   levels since the last start again), 0 not */
int vox_lvl_poll(int *w);
/* @x (an amplitude, 0..1) as a level */
int vox_lvl_of(float x);

#endif
