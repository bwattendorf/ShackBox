/* ShackBox: the voice transmitter's equaliser (txeq.h).
 *
 * Each band a peaking biquad (Q 1.4, about an octave), the bilinear
 * transform of (s^2 + s A/Q + 1) / (s^2 + s/(A Q) + 1), A = 10^(dB/40):
 *   al = sin w / 2Q; b0 = 1 + al A, b1 = a1 = -2 cos w, b2 = 1 - al A,
 *   a0 = 1 + al / A, a2 = 1 - al / A, all over a0.
 * al / A > 0, so every band is stable at every gain. cos w and al come
 * from a table (made in double precision): cos_() is 2e-5 off, too much
 * for 80 Hz, where 1 - cos w is 5e-5. A band at 0 dB is not run. */
#include "txeq.h"

const short txeq_hz[TXEQ_BANDS] = { 80, 160, 300, 500, 800, 1200, 1800, 2600, 3600, 4700 };

/* cos w, al */
static const float txeq_w[TXEQ_BANDS][2] = {
  { 0.999945169f, 0.003739923f },
  { 0.999780683f, 0.007479436f },
  { 0.999229036f, 0.014021363f },
  { 0.997858923f, 0.023358260f },
  { 0.994521895f, 0.037331594f },
  { 0.987688341f, 0.055869452f },
  { 0.972369920f, 0.083373344f },
  { 0.942641491f, 0.119216735f },
  { 0.891006524f, 0.162139464f },
  { 0.816641555f, 0.206123282f },
};

/* a section: b0, b1 (a1 the same), b2, a2 */
static float want_c[TXEQ_BANDS][4], run_c[TXEQ_BANDS][4];
static float eq_s1[TXEQ_BANDS], eq_s2[TXEQ_BANDS];
static int want_g[TXEQ_BANDS];
static int want_on, run_n;

void txeq_word(int w)
{
  int b = (w >> 8) & 0xFF, g = w & 0xFF, k, n;
  float a = 1.0f, step, al, a0;

  if (((w >> 16) & 0xFF) == 0) {
    want_on = w & 1;
    return;
  }
  if (g & 0x80)
    g -= 0x100;
  if (((w >> 16) & 0xFF) != 1 || b >= TXEQ_BANDS || g > TXEQ_MAX || g < -TXEQ_MAX)
    return;
  step = g < 0 ? 0.971627952f : 1.029200527f;   /* 10^(-+0.5 / 40) */
  n = g < 0 ? -g : g;
  for (k = 0; k < n; k++)
    a *= step;
  al = txeq_w[b][1];
  a0 = 1.0f / (1.0f + al / a);
  want_c[b][0] = (1.0f + al * a) * a0;
  want_c[b][1] = -2.0f * txeq_w[b][0] * a0;
  want_c[b][2] = (1.0f - al * a) * a0;
  want_c[b][3] = (1.0f - al / a) * a0;
  want_g[b] = g;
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
