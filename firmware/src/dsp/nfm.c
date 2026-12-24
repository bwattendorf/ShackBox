/* The FM receive machine (rx.h): narrow FM, 5 kHz deviation (FM-N 2.5).

   The 21 word's passband (FIL1 15 kHz, FIL2 10, FIL3 7 wide) sets the
   low-pass on the IQ: SOFT, cut at 0.57 of it (ShackBox; reset()). The
   frequency is the phase step from one sample to the next, the angle of
   y[n] conj(y[n-1]): radians per sample, 2 pi 5000 / 48000 = 0.654 at
   5 kHz deviation. Then
   - the audio low-pass at 3 kHz (speech: the rest is noise),
   - a de-emphasis of 750 us (one pole at 212 Hz, -6 dB per octave),
     as amateur FM transmitters pre-emphasise,
   - a DC blocker (about 8 Hz): a station off the tuned frequency gives
     the discriminator an offset.
   No AGC: the discriminator does not follow the signal's level.

       z --> low-pass SOFT 0.57 BW --> angle(y y'*) --> low-pass 3 kHz
           --> de-emphasis --> DC blocker --> x K_GAIN

   The S-meter (power()): the carrier's power, not the channel's noise.
   The IQ's power after the channel low-pass is the carrier's plus all
   the noise in 15 kHz, so an empty channel read some 15 dB over the same
   noise in CW, S9 and more on V/UHF (Fix 2026-12-19, 144.390 FM).
   An FM signal's envelope is constant, whatever its modulation; noise's
   is not. From the averages of p = |y|^2 and p^2 (100 ms):
       E[p] = C + N,  E[p^2] = C^2 + 4CN + 2N^2  =>  C^2 = 2E[p]^2 - E[p^2]
   (the second- and fourth-moment estimate of a constant envelope in
   complex Gaussian noise). Noise alone gives about 0 with a spread of
   2 / sqrt(K) of E[p]^2, K the independent samples averaged (the
   channel's width x 0.2 s): the carrier is counted only above four of
   those, fully from eight. The rest, the noise, is shown as the
   NOISE_REF_HZ of it a CW filter would pass, so an empty channel reads
   as the same noise does in CW, and a carrier reads its power. */

#include "rx.h"
#include "filt.h"

#define K_DEV    1.529f         /* 1 / 0.654: 5 kHz deviation to 1 */
#define K_DEEMPH 0.0274f        /* 1 - exp(-1 / (48 kHz * 750 us)) */
#define K_DC     0.999f
/* The de-emphasis takes 1 kHz down by about 14 dB; K_GAIN brings a
   1 kHz tone at 3 kHz deviation to about 0.1, agc.c's AGC_REF, the level
   of the other modes */
#define K_GAIN   0.8f
#define K_SM     (1.0f / 4800.0f)       /* the meter's averages: 100 ms */
#define SM_EVERY 48                     /* frames between meter estimates: 1 ms */
#define NOISE_REF_HZ 500.0f             /* the noise shown: as much as CW's filter passes */

static struct lp lp_i, lp_q, lp_a;
static float pa, pb;            /* y[n-1] */
static float d, x1, h;          /* de-emphasis, DC blocker */
static float m2, m4;            /* the averages of |y|^2 and |y|^4 */
static float gate;              /* the carrier counted above this share of m2^2 */
static float noise_k;           /* the share of the channel's noise shown */
static float meter;             /* the last estimate (power()) */
static int sm_n;

static void nfm_reset(const struct rx_setup *s)
{
  float bw = s->hi - s->lo;

  /* ShackBox (2026-12-23): the SOFT shape at 0.57 of the width, not the
     SHARP elliptic at half of it. FM at 5 kHz deviation fills about
     +-8 kHz; SHARP's edge at 7.5 kHz (FIL1) and its group delay there
     distorted it: THD+N of 1 kHz at 5 kHz deviation -29.5 dB on
     frequency, -23.4 dB 1.5 kHz off; now -35, -28. About the same
     noise let through (its noise bandwidth +0.5 dB over the width,
     SHARP's +0.3) and 80 dB down from 1.51 x 0.57 = 0.86 of the width
     off the centre (SHARP: 0.66). tests/test_nfm_distortion.c */
  lp_design_shape(&lp_i, bw > 0.0f ? 0.57f * bw : 8550.0f, LP_SOFT);
  lp_copy(&lp_q, &lp_i);
  lp_design(&lp_a, 3000.0f);
  pa = pb = d = x1 = h = 0.0f;
  m2 = m4 = meter = 0.0f;
  sm_n = 0;
  if (bw <= 0.0f)
    bw = 15000.0f;
  gate = 8.0f / sqrt_(0.2f * bw);       /* 4 spreads of noise's estimate */
  noise_k = bw > NOISE_REF_HZ ? NOISE_REF_HZ / bw : 1.0f;
}

/* the carrier's power from the averages, plus the share of the noise
   shown (see the top) */
static float meter_now(void)
{
  float f = 2.0f * m2 * m2 - m4, c = 0.0f, w;

  if (m2 <= 0.0f)
    return 0.0f;
  if (f > 0.0f) {
    w = (f / (m2 * m2) - gate) / gate;  /* 0 at the gate, 1 at twice it */
    if (w > 0.0f)
      c = sqrt_(f) * (w < 1.0f ? w : 1.0f);
  }
  if (c > m2)
    c = m2;
  return c + (m2 - c) * noise_k;
}

static float nfm_frame(const struct rx_frame *f)
{
  float x, y, a, b, v;

  rx_iq(f, &x, &y);
  a = lp_run(&lp_i, x);
  b = lp_run(&lp_q, y);
  v = a * a + b * b;
  m2 += K_SM * (v - m2);
  m4 += K_SM * (v * v - m4);
  if (++sm_n >= SM_EVERY) {
    sm_n = 0;
    meter = meter_now();
  }
  /* angle of (a + jb)(pa - j pb) */
  v = atan2_(b * pa - a * pb, a * pa + b * pb) * K_DEV;
  pa = a;
  pb = b;
  v = lp_run(&lp_a, v);
  d += K_DEEMPH * (v - d);
  h = d - x1 + K_DC * h;
  x1 = d;
  return h * K_GAIN;
}

static float nfm_power(void)
{
  return meter;
}

const struct rx_machine rx_nfm = { "FM", nfm_reset, nfm_frame, nfm_power };
