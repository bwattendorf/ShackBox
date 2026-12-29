/* The listening filters: see rxf.h.

   The textbook second-order sections, w0 = 2 pi f / FS, a = sin(w0) / 2Q:
     notch  (1 - 2 cos w0 z^-1 + z^-2) / (1 + a - 2 cos w0 z^-1 + (1 - a) z^-2)
     peak   a (1 - z^-2) / (the same)
     shelf  first order, (s + w0 r) / (s + w0 / r) below w0 and
            (s r + w0) / (s / r + w0) above it, r = sqrt(gain), through the
            bilinear transform: a cut undoes the same boost, no ringing */

#include "filt.h"
#include "rx.h"
#include "rxf.h"

struct bq {
  float b0, b1, b2, a1, a2;
  float s1, s2;                 /* transposed direct form II */
};

static struct bq mnf, apf;
static int notch_v, peak_v, tone_v;     /* the words' values, 0 off */
static float made_pitch;                /* what the peak is designed for */
/* a shelf: y = b0 x + s, s' = b1 x - a1 y; its states, a channel each */
struct sh {
  float b0, b1, a1, st[3];
};
static struct sh lo, hi;

/* sqrt of the gain, 2 dB a step, -5..+5 */
static const float root[11] = {
  0.562341f, 0.630957f, 0.707946f, 0.794328f, 0.891251f, 1.0f,
  1.122018f, 1.258925f, 1.412538f, 1.584893f, 1.778279f,
};

/* (n1 s + n0) / (d1 s + d0) in units of w0, at @hz */
static void shelf(struct sh *f, float hz, float n1, float n0, float d1, float d0)
{
  float w = 3.1415927f * hz / FS, k = sin_(w) / cos_(w), n = 1.0f / (d1 + d0 * k);

  f->b0 = (n1 + n0 * k) * n;
  f->b1 = (n0 * k - n1) * n;
  f->a1 = (d0 * k - d1) * n;
}

static float sh_run(struct sh *f, int ch, float x)
{
  float y = f->b0 * x + f->st[ch];

  f->st[ch] = f->b1 * x - f->a1 * y;
  return y;
}

static void bq_design(struct bq *f, float hz, float bw, int peak)
{
  float w0 = 6.2831853f * hz / FS, a = sin_(w0) * bw / (2.0f * hz);
  float n = 1.0f / (1.0f + a), c = -2.0f * cos_(w0) * n;

  f->b0 = peak ? a * n : n;
  f->b1 = peak ? 0.0f : c;
  f->b2 = peak ? -a * n : n;
  f->a1 = c;
  f->a2 = (1.0f - a) * n;
  f->s1 = f->s2 = 0.0f;
}

static float bq_run(struct bq *f, float x)
{
  float y = f->b0 * x + f->s1;

  f->s1 = f->b1 * x - f->a1 * y + f->s2;
  f->s2 = f->b2 * x - f->a2 * y;
  return y;
}

void rxf_notch_word(int v)
{
  static const float bw[4] = { 300.0f, 150.0f, 70.0f, 150.0f };
  int hz = v & 0xFFF;

  if (!(v & 0x8000) || hz < RXF_LO || hz > RXF_HI) {
    notch_v = 0;
    return;
  }
  if (v != notch_v)
    bq_design(&mnf, (float)hz, bw[(v >> 12) & 3], 0);
  notch_v = v;
}

void rxf_peak_word(int v)
{
  if (v != peak_v)
    made_pitch = 0.0f;          /* designed afresh, from rest */
  peak_v = v & 0x8000 ? v : 0;
}

void rxf_tone_word(int v)
{
  int b = (v >> 8) & 0xFF, t = v & 0xFF;

  b = b > 127 ? b - 256 : b;
  t = t > 127 ? t - 256 : t;
  b = b < -5 ? -5 : b > 5 ? 5 : b;
  t = t < -5 ? -5 : t > 5 ? 5 : t;
  shelf(&lo, 400.0f, 1.0f, root[b + 5], 1.0f, root[5 - b]);
  shelf(&hi, 1600.0f, root[t + 5], 1.0f, root[5 - t], 1.0f);
  if (!tone_v)
    lo.st[0] = lo.st[1] = lo.st[2] = hi.st[0] = hi.st[1] = hi.st[2] = 0.0f;
  tone_v = b != 0 || t != 0;
}

static int is_cw(int mode)
{
  return mode == RX_CW || mode == RX_CWR;
}

static int has_notch(int mode)
{
  return mode == RX_USB || mode == RX_LSB || is_cw(mode) || mode == RX_AM ||
         (mode >= RX_DSB && mode <= RX_ISB_L);
}

int rxf_busy(int mode)
{
  return tone_v || (notch_v && has_notch(mode)) || (peak_v && is_cw(mode));
}

float rxf_frame(float a, int ch, int mode, float pitch)
{
  static const float bw[4] = { 320.0f, 160.0f, 80.0f, 160.0f };

  if (notch_v && has_notch(mode))
    a = bq_run(&mnf, a);
  if (peak_v && is_cw(mode) && pitch >= 100.0f && pitch <= 3000.0f) {
    if (pitch != made_pitch) {
      bq_design(&apf, pitch, bw[(peak_v >> 12) & 3], 1);
      made_pitch = pitch;
    }
    a = bq_run(&apf, a);
  }
  if (tone_v)
    a = sh_run(&hi, ch, sh_run(&lo, ch, a));
  return a;
}
