/* The noise reduction: see nr.h.

   At 12 kHz: u holds the past samples; the guess of x[n] is
   y = sum w[k] u[n - NR_GAP - k], the error e = x[n] - y, and the
   weights move by mu e u / (|u|^2 + eps), slightly leaky so they stay
   bounded. NR_GAP samples between the newest one used and the one
   guessed keep the predictor from simply copying it: noise a sample or
   more apart is not alike, a tone or a voiced sound is. The work of one
   12 kHz sample is spread over its four 48 kHz frames: the guess, half
   the taps each, on the first two, the weights, half each, on the other
   two, so no frame carries more than half a loop. */

#include "filt.h"
#include "nr.h"

#define NR_GAP   2              /* samples between the guess and its inputs */
#define NR_LEN   (NR_TAPS + NR_GAP)
#define NR_HALF  (NR_TAPS / 2)  /* the taps done in one frame */
#define NR_MU    0.004f         /* the step, normalised */
#define NR_LEAK  0.99995f       /* the weights' leak a step */
#define NR_EPS   1e-6f          /* the least |u|^2 */
#define NR_LP    4500.0f        /* the low-pass, before and after: Hz */

int nr_on;
static float gmix = 5.0f / 16.0f;       /* stock's default level, 4 */
static struct lp dec, itp;              /* to 12 kHz and back */
static float u[2 * NR_LEN];             /* the past, twice (no wrap) */
static float w[NR_TAPS];
static float out12, err;                /* the last 12 kHz output and error */
static float x0, acc_y, acc_p;          /* the sample guessed, the sums so far */
static int at, phase, designed;

void nr_word(int wd)
{
  int l = wd & 0xFF;

  if (l > 15)
    l = 15;
  gmix = (float)(l + 1) / 16.0f;
}

void nr_reset(void)
{
  int k;

  if (!designed) {
    lp_design(&dec, NR_LP);
    designed = 1;
  }
  lp_copy(&dec, &dec);                  /* the states to zero */
  lp_copy(&itp, &dec);
  for (k = 0; k < 2 * NR_LEN; k++)
    u[k] = 0.0f;
  for (k = 0; k < NR_TAPS; k++)
    w[k] = 0.0f;
  out12 = err = x0 = acc_y = acc_p = 0.0f;
  at = phase = 0;
}

void nr_funcs(int wd)
{
  int on = (wd >> 13) & 1;

  if (on && !nr_on)
    nr_reset();
  nr_on = on;
}

float nr_frame(float a)
{
  float x = lp_run(&dec, a), y, m, ys, ps, v;
  const float *p, *q;
  float *wk;
  int k, n;

  if (phase < 2) {
    /* the guess, half the taps a frame (the newest sample in first) */
    if (phase == 0) {
      at = at ? at - 1 : NR_LEN - 1;
      u[at] = u[at + NR_LEN] = x;
      x0 = x;
      acc_y = acc_p = 0.0f;
    }
    k = phase * NR_HALF;
    p = u + at + NR_GAP + k;            /* p[j]: x[n - NR_GAP - k - j] */
    q = w + k;
    ys = acc_y;
    ps = acc_p;
    for (n = NR_HALF; n > 0; n--) {
      v = *p++;
      ys += *q++ * v;
      ps += v * v;
    }
    acc_y = ys;
    acc_p = ps;
    if (phase == 1) {
      err = x0 - ys;
      out12 = x0 + gmix * (ys - x0);
    }
  } else {
    /* the weights, half a frame */
    m = NR_MU * err / (acc_p + NR_EPS);
    k = (phase - 2) * NR_HALF;
    p = u + at + NR_GAP + k;
    wk = w + k;
    for (n = NR_HALF; n > 0; n--) {
      *wk = *wk * NR_LEAK + m * *p++;
      wk++;
    }
  }
  y = lp_run(&itp, phase == 1 ? 4.0f * out12 : 0.0f);
  phase = (phase + 1) & 3;
  return y;
}
