/* Controlled-envelope SSB: see cessb.h.

   An SSB signal's envelope has peaks its audio does not, so a limiter that
   holds them also holds down everything near them. The method is the one
   David L. Hershberger W9GR published ("Controlled Envelope Single
   Sideband", QEX, November/December 2014; "External Processing for
   Controlled Envelope Single Sideband", QEX, January/February 2016),
   written here from its description, with a step of ours before it:
     0. the level held (ShackBox, #217): sound far over full scale is
        turned down first, to at most HOLD_AT times it, by the envelope's
        peak AHEAD samples early. Without it loud speech was clipped flat
        and distorted within the passband;
     1. the envelope clipped at full scale (the phase kept);
     2. a linear-phase low-pass: the clipping's products outside the
        passband go, and the envelope overshoots again, less;
     3. the overshoot: the envelope over full scale, its peak held over the
        samples around it, and twice the excess divided out;
     4. the same low-pass again.
   What is left over full scale is a few per cent, and the peak limiter
   (txlim.c) after this holds it as it holds everything: the ceiling is
   its, not ours. All of it is in the passband: nothing is added outside.

   The baseband is within +-2.7 kHz, so this runs at 12 kHz, a quarter of
   the rate, one low-pass of one part (I or Q) in each of the four samples
   of 48 kHz: no sample does more than a quarter of the work. */

#include "cessb.h"
#include "filt.h"

#define PI 3.14159265f
#define FULL 0.5f
#define TAPS 191                        /* at 12 kHz: 345 Hz from pass to stop, 74 dB */
#define MID (TAPS / 2)
#define RING 192                        /* over TAPS; each sample kept twice, RING apart, so a
                                           low-pass reads a straight run: no index wraps */
#define HOLD 2                          /* the overshoot's peak, this many samples each way */
#define HOLD_AT (1.41f * FULL)          /* 3 dB over: what the clipping gets at most, about */
#define AHEAD 24                        /* the hold sees the envelope this early: 2 ms */
#define K_UP 0.15f                      /* its peak's rise: 0.5 ms */
#define K_DOWN (1.0f / 1200.0f)         /* and fall: 0.1 s */
#define UP_N 40                         /* back to 48 kHz: ten taps a sample */
#define UP_K (UP_N / 4)

static float h[MID + 1];                /* half the low-pass, h[0] its middle */
static float h_half = -1.0f;            /* what it was made for */
static float up_h[UP_N];
static float ri[2][2 * RING], rq[2][2 * RING];  /* what each low-pass takes */
static int at;                          /* the newest in all of them */
static float ei[2 * HOLD + 1], eq[2 * HOLD + 1], em[2 * HOLD + 1];      /* the overshoot's window, the newest last */
static float ui[UP_K], uq[UP_K];
static float fi, fq;
static float di[AHEAD], dq[AHEAD];      /* the hold's delay */
static int dat;
static float top;                       /* the envelope's peak, followed: HOLD_AT at least */
static int ph;

/* a windowed sinc (Blackman) of @n taps, -6 dB at @f of the rate, its taps
   from @x samples off the middle, one sample apart, @count of them; its
   sum is not 1 yet */
static void taps(float *t, float x, int count, int n, float f)
{
  struct nco s, w;
  int k;

  /* sin(2 pi f x) and cos(2 pi x / n) by rotation: no sine a tap */
  nco_set(&s, f * FS);
  nco_set(&w, FS / (float)n);
  s.c = cos_(2.0f * PI * f * x);
  s.s = sin_(2.0f * PI * f * x);
  w.c = cos_(2.0f * PI * x / (float)n);
  w.s = sin_(2.0f * PI * x / (float)n);
  for (k = 0; k < count; k++) {
    float a = x < 1e-3f && x > -1e-3f ? 2.0f * PI * f : s.s / x;

    t[k] = a * (0.42f + 0.5f * w.c + 0.08f * (2.0f * w.c * w.c - 1.0f));
    x += 1.0f;
    nco_step(&s);
    nco_step(&w);
  }
}

void cessb_start(float half)
{
  float s;
  int k;

  if (half != h_half) {
    taps(h, 0.0f, MID + 1, TAPS + 1, (half + 100.0f) / (0.25f * FS));
    s = h[0];
    for (k = 1; k <= MID; k++)
      s += 2.0f * h[k];
    for (k = 0; k <= MID; k++)
      h[k] /= s;
    /* the way back up: 6 kHz, its images from 9.3 kHz on */
    for (k = 0; k < UP_N / 2; k++)
      up_h[k] = 0.0f;
    taps(up_h + UP_N / 2, 0.5f, UP_N / 2, UP_N, 6000.0f / FS);
    s = 0.0f;
    for (k = UP_N / 2; k < UP_N; k++)
      s += 2.0f * up_h[k];
    for (k = UP_N / 2; k < UP_N; k++) {
      up_h[k] *= 4.0f / s;
      up_h[UP_N - 1 - k] = up_h[k];
    }
    h_half = half;
  }
  for (k = 0; k < 2 * RING; k++)
    ri[0][k] = rq[0][k] = ri[1][k] = rq[1][k] = 0.0f;
  for (k = 0; k < 2 * HOLD + 1; k++) {
    ei[k] = eq[k] = 0.0f;
    em[k] = FULL;
  }
  for (k = 0; k < UP_K; k++)
    ui[k] = uq[k] = 0.0f;
  for (k = 0; k < AHEAD; k++)
    di[k] = dq[k] = 0.0f;
  top = HOLD_AT;
  fi = fq = 0.0f;
  at = ph = dat = 0;
}

static float low_pass(const float *r)
{
  const float *a = r + at + RING - MID, *b = a, *c = h;
  float y = c[0] * a[0];
  int k;

  /* five taps a turn: the loop's own cost is a third of the SHARC's time */
  for (k = 0; k < MID / 5; k++) {
    y += c[1] * (a[1] + b[-1]);
    y += c[2] * (a[2] + b[-2]);
    y += c[3] * (a[3] + b[-3]);
    y += c[4] * (a[4] + b[-4]);
    y += c[5] * (a[5] + b[-5]);
    c += 5, a += 5, b -= 5;
  }
  return y;
}

typedef char mid_is_fives[MID % 5 == 0 ? 1 : -1];

static void keep(float *r, float x)
{
  r[at] = r[at + RING] = x;
}

static float size(float i, float q)
{
  float p = i * i + q * q;

  return p > FULL * FULL ? sqrt_(p) : FULL;
}

void cessb_run(float *zi, float *zq)
{
  float m, i, q;
  int k;

  switch (ph) {
  case 0:                       /* the level held, clipped, and the first low-pass */
    at = at + 1 < RING ? at + 1 : 0;
    i = *zi, q = *zq;
    if (!(i * i + q * q <= 1e30f))
      i = q = 0.0f;             /* not a number: nothing, as the limiter */
    m = size(i, q);
    top += (m > top ? K_UP : K_DOWN) * (m - top);
    if (top < HOLD_AT)
      top = HOLD_AT;
    m = HOLD_AT / top;
    di[dat] = i, dq[dat] = q;
    dat = dat + 1 < AHEAD ? dat + 1 : 0;
    i = di[dat] * m, q = dq[dat] * m;
    m = FULL / size(i, q);
    keep(ri[0], i * m);
    keep(rq[0], q * m);
    fi = low_pass(ri[0]);
    break;
  case 1:
    fq = low_pass(rq[0]);
    break;
  case 2:                       /* the overshoot, and the second */
    for (k = 0; k < 2 * HOLD; k++)
      ei[k] = ei[k + 1], eq[k] = eq[k + 1], em[k] = em[k + 1];
    ei[k] = fi, eq[k] = fq, em[k] = size(fi, fq);
    m = em[0];
    for (k = 1; k < 2 * HOLD + 1; k++)
      if (em[k] > m)
        m = em[k];
    m = FULL / (FULL + 2.0f * (m - FULL));
    keep(ri[1], ei[HOLD] * m);
    keep(rq[1], eq[HOLD] * m);
    fi = low_pass(ri[1]);
    break;
  default:
    fq = low_pass(rq[1]);
    for (k = UP_K - 1; k > 0; k--)
      ui[k] = ui[k - 1], uq[k] = uq[k - 1];
    ui[0] = fi, uq[0] = fq;
    break;
  }
  ph = (ph + 1) & 3;
  /* 48 kHz again */
  i = q = 0.0f;
  for (k = 0; k < UP_K; k++) {
    i += up_h[4 * k + ph] * ui[k];
    q += up_h[4 * k + ph] * uq[k];
  }
  *zi = i;
  *zq = q;
}
