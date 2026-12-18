/* Instant replay on the SHARC (ours; the ARM's app/replay.h): while the
   ARM says so, the speaker and the headset get the ARM's sound from
   DCR_PLAY (main.c play_take()) in place of the receive audio.

   The word 65 00 00 0r (69 until upstream's CW keyer took it) from the ARM (drivers/radio.c radio_replay_audio):
   r = 1 on, 0 off (as at the start, and after every new program). On, at
   the AF gain as the receive audio is, not squelched (the ARM sends what
   it kept, which was squelched as it came), and only while not
   transmitting. The receive audio still goes to the ARM's feed (main.c
   link_audio(), before this), so the replay goes on keeping it. */
#ifndef DSP_REPLAY_H
#define DSP_REPLAY_H

extern int replay_on;

void replay_word(int w);                /* the 65 word */
/* the frame's audio: @live, or with the replay on and not @transmitting,
   the ARM's @sound (Q15; 0 when the frame's word is not sound) */
float replay_out(float live, int transmitting, int sound);

#endif
