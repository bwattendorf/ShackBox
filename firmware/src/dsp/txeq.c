/* ShackBox: the voice transmitter's equaliser (txeq.h).
 *
 * Each band a peaking biquad, the bilinear transform of
 * (s^2 + s A/Q + 1) / (s^2 + s/(A Q) + 1), A = 10^(dB/40):
 *   al = sin w / 2Q; b0 = 1 + al A, b1 = a1 = -2 cos w, b2 = 1 - al A,
 *   a0 = 1 + al / A, a2 = 1 - al / A, all over a0.
 * al / A > 0, so every band is stable at every setting. cos_() is 2e-5
 * off, too much for 40 Hz, where 1 - cos w is 1e-5: so the sine's series
 * at the half angle, x = w / 2 <= 0.393 (its next term is under 1e-9),
 * sin w = 2 sin x cos x and cos w = 1 - 2 sin^2 x. A band at 0 dB is not
 * run. */
#include "txeq.h"

const short txeq_hz[TXEQ_BANDS] = { 80, 160, 300, 500, 800, 1200, 1800, 2600, 3600, 4700 };

/* a section: b0, b1 (a1 the same), b2, a2 */
static float want_c[TXEQ_BANDS][4], run_c[TXEQ_BANDS][4];
static float eq_s1[TXEQ_BANDS], eq_s2[TXEQ_BANDS];
static int want_g[TXEQ_BANDS];
static short want_hz[TXEQ_BANDS], want_q[TXEQ_BANDS];     /* 0: txeq_hz, TXEQ_Q_DEF */
static int want_on, run_n;

/* sin x, |x| <= 0.4 */
static float sin_small(float x)
{
  float y = x * x;

  return x * (1.0f - y * (1.0f / 6.0f) * (1.0f - y * 0.05f * (1.0f - y * (1.0f / 42.0f))));
}

static void design(int b)
{
  int g = want_g[b], n = g < 0 ? -g : g, k;
  int hz = want_hz[b] ? want_hz[b] : txeq_hz[b], q = want_q[b] ? want_q[b] : TXEQ_Q_DEF;
  float a = 1.0f, step = g < 0 ? 0.971627952f : 1.029200527f;   /* 10^(-+0.5 / 40) */
  float x = (float)hz * 6.54498469e-5f;         /* pi / 48000 */
  float s = sin_small(x), c = 1.0f - 2.0f * sin_small(0.5f * x) * sin_small(0.5f * x);
  float al = s * c * 20.0f / (float)q;          /* sin w / 2Q, Q = q / 20 */
  float a0;

  for (k = 0; k < n; k++)
    a *= step;
  a0 = 1.0f / (1.0f + al / a);
  want_c[b][0] = (1.0f + al * a) * a0;
  want_c[b][1] = -2.0f * (1.0f - 2.0f * s * s) * a0;
  want_c[b][2] = (1.0f - al * a) * a0;
  want_c[b][3] = (1.0f - al / a) * a0;
}

void txeq_word(int w)
{
  int op = (w >> 16) & 0xFF, b = op & 0x0F, v = w & 0xFFFF;

  if (op == 0) {
    want_on = w & 1;
    return;
  }
  if (op == 1) {
    int g = w & 0xFF;

    b = (w >> 8) & 0xFF;
    if (g & 0x80)
      g -= 0x100;
    if (b >= TXEQ_BANDS || g > TXEQ_MAX || g < -TXEQ_MAX)
      return;
    want_g[b] = g;
  } else if (b >= TXEQ_BANDS) {
    return;
  } else if ((op & 0xF0) == 0x20 && v >= TXEQ_HZ_MIN && v <= TXEQ_HZ_MAX) {
    want_hz[b] = (short)v;
  } else if ((op & 0xF0) == 0x30 && v >= 1 && v <= TXEQ_Q_MAX) {
    want_q[b] = (short)v;
  } else {
    return;
  }
  design(b);
}

void txeq_start(void)
{
  int b, j;

  run_n = 0;
  if (!want_on)
    return;
  for (b = 0; b < TXEQ_BANDS; b++) {
    if (!want_g[b])
      continue;
    for (j = 0; j < 4; j++)
      run_c[run_n][j] = want_c[b][j];
    eq_s1[run_n] = eq_s2[run_n] = 0.0f;
    run_n++;
  }
}

float txeq_run(float x)
{
  int k;

  if (!run_n)
    return x;
  for (k = 0; k < run_n; k++) {
    float y = run_c[k][0] * x + eq_s1[k];

    eq_s1[k] = run_c[k][1] * (x - y) + eq_s2[k];
    eq_s2[k] = run_c[k][2] * x - run_c[k][3] * y;
    x = y;
  }
  if (x > TXEQ_CLAMP)
    x = TXEQ_CLAMP;
  if (x < -TXEQ_CLAMP)
    x = -TXEQ_CLAMP;
  return x;
}
