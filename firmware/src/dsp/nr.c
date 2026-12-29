/* The noise reduction: see nr.h.

   Every NR_HOP samples at 12 kHz a job starts on the last NR_N: window,
   FFT (radix 2, decimation in frequency, so its bins come out bit
   reversed), a gain a bin, the FFT back (decimation in time, which takes
   them so), window, overlap-add. A small piece of it is done in each of
   the hop's 512 48 kHz frames (32 + 128 + 65 + 128 + 32 of them used), so
   no frame carries more than eight butterflies or two gains. */

#include "filt.h"
#include "nr.h"

#define NR_LP    4500.0f        /* the low-pass, before and after: Hz */
#define BITS     8              /* NR_N = 2^BITS */
#define BINS     (NR_N / 2 + 1)
#define PIECE    8              /* the butterflies, or the samples, of a frame */
#define P_KEEP   0.8f           /* the bins' power, smoothed for the minimum */
#define MIN_HOPS 140            /* the minimum over this many hops (1.5 s), and the ones before */
#define MIN_UP   2.0f           /* the noise's mean over its smoothed minimum */
#define FIRST    12             /* the first hops, averaged for the first idea of the noise */
#define DD       0.97f          /* the decision directed estimate's memory */
#define TINY     1e-12f

int nr_on;
static float floor_g = 0.316228f;       /* the least gain: stock's default level, 4 */
static struct lp dec, itp;              /* to 12 kHz and back */
static float win[NR_N], tc[NR_N / 2], ts[NR_N / 2];     /* the window, the twiddles */
static int rev[NR_N];
static float in12[NR_N];                /* the last NR_N samples, a ring */
static float outq[2][NR_HOP], tail[NR_HOP];     /* being played and being made; the half to add */
static float re[NR_N], im[NR_N];
static float pw[BINS], mn[BINS], mn_was[BINS], sig[BINS];       /* power, minima, the last clean power */
static int wp, phase, outsel, step, base, hops, fresh, designed;
static float out12, first_k;            /* first_k: 1 / the first hops so far */

void nr_word(int wd)
{
  static const float g[16] = {          /* -(4 + 1.5 l) dB */
    0.630957f, 0.530884f, 0.446684f, 0.375837f, 0.316228f, 0.266073f, 0.223872f, 0.188365f,
    0.158489f, 0.133352f, 0.112202f, 0.094406f, 0.079433f, 0.066834f, 0.056234f, 0.047315f,
  };
  int l = wd & 0xFF;

  floor_g = g[l > 15 ? 15 : l];
}

void nr_reset(void)
{
  int k, b, r, v;
  float a;

  if (!designed) {
    lp_design(&dec, NR_LP);
    for (k = 0; k < NR_N / 2; k++) {
      a = 6.2831853f * (float)k / (float)NR_N;
      tc[k] = cos_(a);
      ts[k] = sin_(a);
    }
    for (k = 0; k < NR_N; k++) {
      win[k] = sin_(3.1415926f * ((float)k + 0.5f) / (float)NR_N);
      for (r = 0, v = k, b = 0; b < BITS; b++, v >>= 1)
        r = r << 1 | (v & 1);
      rev[k] = r;
    }
    designed = 1;
  }
  lp_copy(&dec, &dec);                  /* the states to zero */
  lp_copy(&itp, &dec);
  for (k = 0; k < NR_N; k++)
    in12[k] = 0.0f;
  for (k = 0; k < NR_HOP; k++)
    outq[0][k] = outq[1][k] = tail[k] = 0.0f;
  for (k = 0; k < BINS; k++)
    pw[k] = mn[k] = mn_was[k] = sig[k] = 0.0f;
  wp = phase = outsel = hops = 0;
  step = -1;
  fresh = 1;
  out12 = 0.0f;
  first_k = 1.0f;
}

void nr_funcs(int wd)
{
  int on = (wd >> 13) & 1;

  if (on && !nr_on)
    nr_reset();
  nr_on = on;
}

/* butterflies n0 .. n0 + PIECE - 1 of stage @s (their span 2^(BITS-1-s)) */
static void forward(int s, int n0)
{
  int lg = BITS - 1 - s, h = 1 << lg, n, i, j, t;
  float ar, ai, br, bi;

  for (n = n0; n < n0 + PIECE; n++) {
    j = n & (h - 1);
    i = ((n >> lg) << (lg + 1)) + j;
    t = j << s;
    ar = re[i];
    ai = im[i];
    br = re[i + h];
    bi = im[i + h];
    re[i] = ar + br;
    im[i] = ai + bi;
    ar -= br;
    ai -= bi;
    re[i + h] = ar * tc[t] + ai * ts[t];
    im[i + h] = ai * tc[t] - ar * ts[t];
  }
}

static void backward(int s, int n0)
{
  int h = 1 << s, n, i, j, t;
  float ar, ai, br, bi;

  for (n = n0; n < n0 + PIECE; n++) {
    j = n & (h - 1);
    i = ((n >> s) << (s + 1)) + j;
    t = j << (BITS - 1 - s);
    br = re[i + h] * tc[t] - im[i + h] * ts[t];
    bi = im[i + h] * tc[t] + re[i + h] * ts[t];
    ar = re[i];
    ai = im[i];
    re[i] = ar + br;
    im[i] = ai + bi;
    re[i + h] = ar - br;
    im[i + h] = ai - bi;
  }
}

/* bin @k's gain, on it and its mirror */
static void bin(int k)
{
  int i = rev[k], m = rev[(NR_N - k) & (NR_N - 1)];
  float p = re[i] * re[i] + im[i] * im[i], n, x, g;

  if (fresh)
    pw[k] = mn[k] = mn_was[k] = pw[k] + (p - pw[k]) * first_k;
  else
    pw[k] = P_KEEP * pw[k] + (1.0f - P_KEEP) * p;
  if (pw[k] < mn[k])
    mn[k] = pw[k];
  n = (fresh ? 1.0f : MIN_UP) * (mn[k] < mn_was[k] ? mn[k] : mn_was[k]) + TINY;
  x = p - n;
  x = (DD * sig[k] + (1.0f - DD) * (x > 0.0f ? x : 0.0f)) / n;
  g = x / (1.0f + x);
  sig[k] = g * g * p;
  if (g < floor_g)
    g = floor_g;
  re[i] *= g;
  im[i] *= g;
  if (m != i) {
    re[m] *= g;
    im[m] *= g;
  }
  if (hops == 0) {              /* the minimum's next stretch */
    mn_was[k] = mn[k];
    mn[k] = pw[k];
  }
}

/* one frame's piece of the job */
static void work(void)
{
  int s = step, k, i;
  float y, *o;

  if (s < 0)
    return;
  step = s + 1;
  if (s < NR_N / PIECE) {
    for (k = s * PIECE; k < (s + 1) * PIECE; k++) {
      re[k] = win[k] * in12[(base + k) & (NR_N - 1)];
      im[k] = 0.0f;
    }
    return;
  }
  s -= NR_N / PIECE;
  if (s < BITS * NR_HOP / PIECE) {
    forward(s / (NR_HOP / PIECE), s % (NR_HOP / PIECE) * PIECE);
    return;
  }
  s -= BITS * NR_HOP / PIECE;
  if (s < (BINS + 1) / 2) {
    bin(2 * s);
    if (2 * s + 1 < BINS)
      bin(2 * s + 1);
    return;
  }
  s -= (BINS + 1) / 2;
  if (s < BITS * NR_HOP / PIECE) {
    backward(s / (NR_HOP / PIECE), s % (NR_HOP / PIECE) * PIECE);
    return;
  }
  s -= BITS * NR_HOP / PIECE;
  o = outq[outsel ^ 1];
  for (k = s * PIECE; k < (s + 1) * PIECE; k++) {
    y = re[k] * win[k] * (1.0f / (float)NR_N);
    i = k - NR_HOP;
    if (i < 0)
      o[k] = tail[k] + y;
    else
      tail[i] = y;
  }
  if (s == NR_N / PIECE - 1) {
    step = -1;
    if (fresh && ++fresh > FIRST)
      fresh = 0;
    first_k = 1.0f / (float)(fresh + !fresh);
    hops = hops + 1 < MIN_HOPS ? hops + 1 : 0;
  }
}

float nr_frame(float a)
{
  float x = lp_run(&dec, a), y;

  if (phase == 0) {
    out12 = outq[outsel][wp & (NR_HOP - 1)];
    in12[wp] = x;
    wp = (wp + 1) & (NR_N - 1);
    if ((wp & (NR_HOP - 1)) == 0) {     /* a hop is in: the one made is played, the next begun */
      outsel ^= 1;
      base = wp;
      step = 0;
    }
  }
  work();
  y = lp_run(&itp, phase == 0 ? 4.0f * out12 : 0.0f);
  phase = (phase + 1) & 3;
  return y;
}
