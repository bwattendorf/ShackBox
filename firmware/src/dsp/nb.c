/* The noise blanker: see nb.h.

   Each frame's power p = I^2 + Q^2 is set against the average power m
   (a one-pole average, about 5 ms, that learns only from samples below
   the threshold, so pulses do not raise it). A frame above thr * m shuts
   the gate: the frames leaving the NB_DELAY-long delay line are scaled
   down to 2^-DEPTH, from NB_DELAY frames before the pulse to WIDTH frames
   after its last frame above the threshold. The gain falls and rises in
   NB_RAMP steps, so the gate itself makes no click. A run above the
   threshold longer than any pulse (twice the width, and the look-ahead)
   is a signal that came on, not a pulse: the average jumps to it and the
   gate opens. */

#include "nb.h"

#define NB_ARM    256           /* frames averaged before the first gate */
#define NB_ALPHA  (1.0f / 256.0f)       /* the average's step: about 5 ms */
#define NB_RAMP   0.25f         /* the gain's step a frame: NB_DELAY steps */
#define NB_FLOOR  1e-12f        /* -120 dB: the least average power */
#define NB_THR_HI 40.0f         /* LEVEL 0: 16 dB over the average */
#define NB_THR_LO 8.0f          /* LEVEL 255: 9 dB */
#define NB_WMIN   2             /* WIDTH 0: 2 frames */
#define NB_WSPAN  32            /* WIDTH 255: 34 frames */
#define Q31       4.656612873e-10f      /* 2^-31: a word to full scale 1 */

int nb_on, nb_gated;
static int di[NB_DELAY], dq[NB_DELAY], at;
static float mean, gain = 1.0f;
static int armed, hold, above;
/* stock's default, 24077F80: DEPTH 8, WIDTH 50, LEVEL 50 % */
static float floor_g = 1.0f / 256.0f, thr = NB_THR_HI - (NB_THR_HI - NB_THR_LO) * 128.0f / 255.0f;
static int width = NB_WMIN + 127 * NB_WSPAN / 255;

void nb_word(int w)
{
  int dd = (w >> 16) & 0xFF, ww = (w >> 8) & 0xFF, ll = w & 0xFF, k;
  float g = 1.0f;

  if (dd > 9)
    dd = 9;                     /* DEPTH 10 at most */
  for (k = 0; k <= dd; k++)
    g *= 0.5f;                  /* 6 dB a step */
  floor_g = g;
  width = NB_WMIN + ww * NB_WSPAN / 255;
  thr = NB_THR_HI - (NB_THR_HI - NB_THR_LO) * (float)ll / 255.0f;
}

void nb_reset(void)
{
  int k;

  for (k = 0; k < NB_DELAY; k++)
    di[k] = dq[k] = 0;
  at = 0;
  mean = 0.0f;
  gain = 1.0f;
  armed = hold = above = 0;
}

void nb_funcs(int w)
{
  int on = (w >> 14) & 1;

  if (on && !nb_on)
    nb_reset();
  nb_on = on;
}

void nb_frame(struct rx_frame *f)
{
  float x = (float)f->i * Q31, y = (float)f->q * Q31;
  float p = x * x + y * y, lim = thr * (mean + NB_FLOOR);
  int oi = di[at], oq = dq[at];

  di[at] = f->i;
  dq[at] = f->q;
  at = (at + 1) & (NB_DELAY - 1);
  if (armed < NB_ARM) {         /* learning the average first */
    armed++;
    mean += (p - mean) / (float)armed;
  } else if (p > lim) {
    above++;
    if (above > 2 * width + NB_DELAY) {
      mean = p;                 /* a signal came on: not a pulse */
      above = hold = 0;
    } else {
      hold = width + NB_DELAY;
    }
  } else {
    above = 0;
    mean += (p - mean) * NB_ALPHA;
  }
  if (hold > 0) {
    hold--;
    gain -= NB_RAMP;
    if (gain < floor_g)
      gain = floor_g;
  } else if (gain < 1.0f) {
    gain += NB_RAMP;
    if (gain > 1.0f)
      gain = 1.0f;
  }
  if (gain < 1.0f) {
    nb_gated++;
    oi = (int)((float)oi * gain);
    oq = (int)((float)oq * gain);
  }
  f->i = oi;
  f->q = oq;
}
