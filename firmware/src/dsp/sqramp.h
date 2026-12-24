/* The squelch's fade (ShackBox, #116): main.c's receive audio times g,
   g moving to 1 (open) or 0 (closed) by SQ_RAMP_STEP a frame, so 5 ms
   (240 frames at 48 kHz) from one end to the other; before, the audio
   was cut to 0 in one frame, a click at every closing. Ends exactly at
   0 and 1 (1: the audio as it was). Host-tested in tests/test_fm_sql.c. */
#ifndef SQRAMP_H
#define SQRAMP_H

#define SQ_RAMP_FRAMES 240
#define SQ_RAMP_STEP (1.0f / SQ_RAMP_FRAMES)

static float sq_ramp(float g, int open)
{
  if (open)
    return g + SQ_RAMP_STEP >= 1.0f ? 1.0f : g + SQ_RAMP_STEP;
  return g - SQ_RAMP_STEP <= 0.0f ? 0.0f : g - SQ_RAMP_STEP;
}

#endif
