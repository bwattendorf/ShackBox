/* RTTY's twin peak filter: see tpf.h.

   Each peak is the textbook resonator: for a centre w0 = 2 pi f / FS and
   a = sin(w0) / (2 Q), Q = f / TPF_BW,
       H(z) = (a / (1 + a)) (1 - z^-2) / (1 - (2 cos w0 / (1 + a)) z^-1
                                          + ((1 - a) / (1 + a)) z^-2),
   1 at f, -3 dB TPF_BW / 2 either side. The two are designed again when
   the mark, the shift or the mode change. */

#include "filt.h"
#include "rx.h"
#include "tpf.h"

struct peak {
  float b0, a1, a2;             /* b1 = 0, b2 = -b0 */
  float x1, x2, y1, y2;
};

int tpf_on;
static int shift = 170;
static float made_mark, made_space; /* what the peaks are designed for */
static struct peak pk[2];

static void peak_design(struct peak *p, float hz)
{
  float w0 = 6.2831853f * hz / FS, a = sin_(w0) * TPF_BW / (2.0f * hz);
  float n = 1.0f / (1.0f + a);

  p->b0 = a * n;
  p->a1 = -2.0f * cos_(w0) * n;
  p->a2 = (1.0f - a) * n;
  p->x1 = p->x2 = p->y1 = p->y2 = 0.0f;
}

static float peak_run(struct peak *p, float x)
{
  float y = p->b0 * (x - p->x2) - p->a1 * p->y1 - p->a2 * p->y2;

  p->x2 = p->x1;
  p->x1 = x;
  p->y2 = p->y1;
  p->y1 = y;
  return y;
}

void tpf_word(int v)
{
  int s = v & 0xFFF, on = (v >> 15) & 1;

  if (s >= 50 && s <= 1000)
    shift = s;
  if (on && !tpf_on)
    made_mark = 0.0f;           /* designed afresh, from rest */
  tpf_on = on;
}

float tpf_frame(float a, int mode, float mark)
{
  float space = mode == RX_RTTYR ? mark - (float)shift : mark + (float)shift;

  if (mode != RX_RTTY && mode != RX_RTTYR)
    return a;
  if (mark != made_mark || space != made_space) {
    if (mark < 100.0f || space < 100.0f || mark > 20000.0f || space > 20000.0f)
      return a;                 /* no tone to keep there */
    peak_design(&pk[0], mark);
    peak_design(&pk[1], space);
    made_mark = mark;
    made_space = space;
  }
  return peak_run(&pk[0], a) + peak_run(&pk[1], a);
}
