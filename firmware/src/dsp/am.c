/* The AM receive machine (rx.h).

   The passband is about the carrier: the 20 word gives -hi .. +hi (AM
   FIL1 4.5 kHz, FIL2 3 kHz, FIL3 1.5 kHz each side). The IQ is low-passed
   to hi, its magnitude is the envelope: the carrier and the audio on it.
   A DC blocker (a high-pass at about 30 Hz) takes the carrier out; the
   AGC, on the envelope, keeps the level whatever the carrier.

       z --> low-pass hi --> |y| --> DC blocker --> x AGC gain

   The S-meter (power(), #276): |y|^2, a carrier's power and its audio's;
   with no carrier, the noise as the NOISE_REF_HZ of it a CW filter would
   pass, as FM's meter shows it (nfm.c). Before, all the noise in the
   filter (9 kHz at FIL1) was shown, 12.6 dB more than CW's 500 Hz and 5
   to 6 dB more than SSB's; S0 to S9 is only some 21 dB of the field
   (the radio's calibration), so an empty channel read about S9.
   Is there a carrier? Its phase goes on evenly, whatever its audio (an
   AM envelope does not turn it) and however far off it is tuned; noise's
   does not, over a time the filter's width makes long. So, 12 000 times a
   second, the turn from the phase LAG samples ago to now, a unit vector,
   is averaged (50 ms): its length c is 1 for a carrier, about 0 for noise
   (the spread 1 / sqrt(K), K the filter's width x 0.1 s), and near C / (C
   + N), the carrier's share, between. Where the audio takes the envelope
   to nothing (full modulation) the phase means nothing, and past it turns
   over: looks at less than DEEP of the mean are left out.
   The carrier's share c counts from four spreads, fully from eight, and
   the rest is shown as noise; from COH_ALL up (a carrier 2 dB over the
   noise in the filter) all of |y|^2 is shown, as it always was. In
   between (COH_SOME) the one goes over into the other.
   tests/test_am_meter.c

   The squelch's reading (am_carrier(), #288): the same turn in a shorter
   average of its own, so that a scan and the squelch have it soon after a
   retune, and only of looks at STRONG of the mean or more, now and LAG
   ago: in the envelope's valleys the noise has the phase, and a deeply
   modulated carrier would read as a weak one. 13 ms on a carrier, about
   30 on noise (half its looks are weaker). Its length, 0..255, every 1
   ms, worked out in a frame without a look. The ARM makes dB of it and
   opens the squelch (drivers/fm_sql.h). Two carriers of nearly the same
   strength beat, and 375 Hz apart (or 1125, ..: half a turn in LAG) that
   reads as a weak carrier or none.
   tests/test_am_sql.c */

#include "rx.h"
#include "filt.h"

#define K_DC 0.996f             /* DC blocker pole: about 30 Hz */
#define NOISE_REF_HZ 500.0f     /* the noise shown: as much as CW's filter passes (nfm.c) */
#define SM_EVERY 4              /* frames a look at the phase: 12 kHz */
#define LAG 16                  /* looks back: 64 frames, 1.33 ms; a power of 2 */
#define K_COH (1.0f / 600.0f)   /* the average: 50 ms */
#define K_ENV (1.0f / 36.0f)    /* the envelope's mean: 3 ms */
#define DEEP 0.3f               /* of that mean: too little to have a phase */
#define K_SQ (1.0f / 160.0f)    /* the squelch's average: 160 looks */
#define STRONG 0.7f             /* of the envelope's mean: a look the squelch takes */
#define SQ_EVERY 12             /* looks a reading of it: 1 ms */
#define COH_SOME 0.35f          /* c from which more of the rest is shown, */
#define COH_ALL 0.6f            /* and all of it */

static struct lp lp_i, lp_q;
static float e1, h;             /* the envelope's last value; the blocker */
static float pwr;
static float ui[LAG], uq[LAG];  /* the last phases, unit vectors */
static int at, sm_n;
static float ci, cq;            /* the turn over LAG, averaged */
static float si, sq;            /* the same, the squelch's */
static int good[LAG];           /* the looks it takes */
static int sq_n, reading;
static float em;                /* the envelope's mean */
static float gate;              /* c counts above this */
static float noise_k;           /* the share of the noise shown */
static float shown;             /* the share of |y|^2 shown */

static void am_reset(const struct rx_setup *s)
{
  float bw = 2.0f * (s->hi > 0.0f ? s->hi : 3000.0f);
  int k;

  lp_design_shape(&lp_i, s->hi > 0.0f ? s->hi : 3000.0f, s->shape);
  lp_copy(&lp_q, &lp_i);
  agc_reset(s->agc_s);
  e1 = h = pwr = 0.0f;
  for (k = 0; k < LAG; k++)
    ui[k] = uq[k] = 0.0f, good[k] = 0;
  at = sm_n = 0;
  ci = cq = em = 0.0f;
  si = sq = 0.0f;
  sq_n = reading = 0;
  gate = 4.0f / sqrt_(0.1f * bw);       /* 4 spreads of noise's */
  noise_k = bw > NOISE_REF_HZ ? NOISE_REF_HZ / bw : 1.0f;
  shown = noise_k;
}

/* a look at the phase of a + jb, its length @e: the share of |y|^2 to show */
static void carrier(float a, float b, float e)
{
  float c, w, all, n = 0.0f;    /* 0: left out */
  int ok;

  em += K_ENV * (e - em);
  if (e > DEEP * em && e > 1e-9f)
    n = 1.0f / e;
  ok = n > 0.0f && e > STRONG * em;
  a *= n;
  b *= n;
  if (n > 0.0f && (ui[at] != 0.0f || uq[at] != 0.0f)) {
    c = a * ui[at] + b * uq[at];
    w = b * ui[at] - a * uq[at];
    ci += K_COH * (c - ci);
    cq += K_COH * (w - cq);
    if (ok && good[at]) {
      si += K_SQ * (c - si);
      sq += K_SQ * (w - sq);
    }
  }
  good[at] = ok;
  ui[at] = a;
  uq[at] = b;
  at = (at + 1) & (LAG - 1);
  c = sqrt_(ci * ci + cq * cq);
  w = (c - gate) / gate;                /* 0 at the gate, 1 at twice it */
  w = w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w;
  all = (c - COH_SOME) * (1.0f / (COH_ALL - COH_SOME));
  all = all < 0.0f ? 0.0f : all > 1.0f ? 1.0f : all;
  c *= w;
  shown = c + (1.0f - c) * (noise_k + (1.0f - noise_k) * all);
}

int am_carrier(void)
{
  return reading;
}

static float am_frame(const struct rx_frame *f)
{
  float x, y, a, b, e;

  rx_iq(f, &x, &y);
  a = lp_run(&lp_i, x);
  b = lp_run(&lp_q, y);
  pwr = a * a + b * b;
  e = sqrt_(pwr);
  if (++sm_n >= SM_EVERY) {
    sm_n = 0;
    carrier(a, b, e);
  } else if (sm_n == 2 && ++sq_n >= SQ_EVERY) {
    sq_n = 0;
    reading = (int)(255.0f * sqrt_(si * si + sq * sq) + 0.5f);
    if (reading > 255)
      reading = 255;
  }
  h = e - e1 + K_DC * h;
  e1 = e;
  return h * agc_gain(e);
}

static float am_power(void)
{
  return pwr * shown;
}

const struct rx_machine rx_am = { "AM", am_reset, am_frame, am_power };
