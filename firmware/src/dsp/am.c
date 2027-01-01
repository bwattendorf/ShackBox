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
   tests/test_am_meter.c */

#include "rx.h"
#include "filt.h"

#define K_DC 0.996f             /* DC blocker pole: about 30 Hz */
#define NOISE_REF_HZ 500.0f     /* the noise shown: as much as CW's filter passes (nfm.c) */
#define SM_EVERY 4              /* frames a look at the phase: 12 kHz */
#define LAG 16                  /* looks back: 64 frames, 1.33 ms; a power of 2 */
#define K_COH (1.0f / 600.0f)   /* the average: 50 ms */
#define K_ENV (1.0f / 36.0f)    /* the envelope's mean: 3 ms */
#define DEEP 0.3f               /* of that mean: too little to have a phase */
#define COH_SOME 0.35f          /* c from which more of the rest is shown, */
#define COH_ALL 0.6f            /* and all of it */

static struct lp lp_i, lp_q;
static float e1, h;             /* the envelope's last value; the blocker */
static float pwr;
static float ui[LAG], uq[LAG];  /* the last phases, unit vectors */
static int at, sm_n;
static float ci, cq;            /* the turn over LAG, averaged */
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
    ui[k] = uq[k] = 0.0f;
  at = sm_n = 0;
  ci = cq = em = 0.0f;
  gate = 4.0f / sqrt_(0.1f * bw);       /* 4 spreads of noise's */
  noise_k = bw > NOISE_REF_HZ ? NOISE_REF_HZ / bw : 1.0f;
  shown = noise_k;
}

/* a look at the phase of a + jb, its length @e: the share of |y|^2 to show */
static void carrier(float a, float b, float e)
{
  float c, w, all, n = 0.0f;    /* 0: left out */

  em += K_ENV * (e - em);
  if (e > DEEP * em && e > 1e-9f)
    n = 1.0f / e;
  a *= n;
  b *= n;
  if (n > 0.0f && (ui[at] != 0.0f || uq[at] != 0.0f)) {
    ci += K_COH * (a * ui[at] + b * uq[at] - ci);
    cq += K_COH * (b * ui[at] - a * uq[at] - cq);
  }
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
