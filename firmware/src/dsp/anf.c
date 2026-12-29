/* The auto notch: see anf.h.

   At 12 kHz: u holds the past samples; the guess of x[n] is
   y = sum w[k] u[n - ANF_GAP - k], what is heard x[n] - y, and the weights
   move by mu e u / (|u|^2 + eps), slightly leaky so they stay bounded. The
   work of one 12 kHz sample is spread over its four 48 kHz frames: the
   guess, half the taps each, on the first two, the weights on the others. */

#include "filt.h"
#include "anf.h"

#define ANF_LEN  (ANF_TAPS + ANF_GAP)
#define ANF_HALF (ANF_TAPS / 2) /* the taps done in one frame */
#define ANF_MU   0.0006f        /* the step, normalised: slow, a voice moves on before it is learnt */
#define ANF_LEAK 0.99998f       /* the weights' leak a step */
#define ANF_EPS  1e-6f          /* the least |u|^2 */
#define ANF_LP   4500.0f        /* the low-pass, before and after: Hz */

int anf_on;
static struct lp dec, itp;              /* to 12 kHz and back */
static float u[2 * ANF_LEN];            /* the past, twice (no wrap) */
static float w[ANF_TAPS];
static float out12, err;                /* the last 12 kHz output and error */
static float x0, acc_y, acc_p;          /* the sample guessed, the sums so far */
static int at, phase, designed;

static void anf_reset(void)
{
  int k;

  if (!designed) {
    lp_design(&dec, ANF_LP);
    designed = 1;
  }
  lp_copy(&dec, &dec);                  /* the states to zero */
  lp_copy(&itp, &dec);
  for (k = 0; k < 2 * ANF_LEN; k++)
    u[k] = 0.0f;
  for (k = 0; k < ANF_TAPS; k++)
    w[k] = 0.0f;
  out12 = err = x0 = acc_y = acc_p = 0.0f;
  at = phase = 0;
}

void anf_funcs(int wd)
{
  int on = (wd >> 12) & 1;

  if (on && !anf_on)
    anf_reset();
  anf_on = on;
}

float anf_frame(float a)
{
  float x = lp_run(&dec, a), y, m, ys, ps, v;
  const float *p, *q;
  float *wk;
  int k, n;

  if (phase < 2) {
    /* the guess, half the taps a frame (the newest sample in first) */
    if (phase == 0) {
      at = at ? at - 1 : ANF_LEN - 1;
      u[at] = u[at + ANF_LEN] = x;
      x0 = x;
      acc_y = acc_p = 0.0f;
    }
    k = phase * ANF_HALF;
    p = u + at + ANF_GAP + k;            /* p[j]: x[n - ANF_GAP - k - j] */
    q = w + k;
    ys = acc_y;
    ps = acc_p;
    for (n = ANF_HALF; n > 0; n--) {
      v = *p++;
      ys += *q++ * v;
      ps += v * v;
    }
    acc_y = ys;
    acc_p = ps;
    if (phase == 1) {
      err = x0 - ys;
      out12 = x0 - ys;
    }
  } else {
    /* the weights, half a frame */
    m = ANF_MU * err / (acc_p + ANF_EPS);
    k = (phase - 2) * ANF_HALF;
    p = u + at + ANF_GAP + k;
    wk = w + k;
    for (n = ANF_HALF; n > 0; n--) {
      *wk = *wk * ANF_LEAK + m * *p++;
      wk++;
    }
  }
  y = lp_run(&itp, phase == 1 ? 4.0f * out12 : 0.0f);
  phase = (phase + 1) & 3;
  return y;
}
