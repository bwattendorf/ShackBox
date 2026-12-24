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
                                       \--> high-pass 6 kHz --> power:
                                            the noise squelch's reading

   The noise squelch's reading (ShackBox, #116; nfm_quiet(), rx.h): the
   discriminator's power above 6 kHz, before the audio low-pass, where
   speech never is (the transmitter's 3 kHz low-pass). With no signal
   the discriminator gives the angle of noise: a fixed, loud output
   whatever the noise's level; a carrier quiets it by its C/N (FM's
   quieting). The reading is how far under the empty channel's that
   power is (QUIET_REF, by the width), in 0.5 dB, 0..255, averaged over
   10 ms, every 1 ms. The ARM's squelch (drivers/fm_sql.c) opens on it.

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
#include "fmath.h"

/* ShackBox (2026-12-23): FM's speech high-pass, nfm_voice() (rx.h), for
   the speaker, the headphones and the headset alone (main.c); the PC's
   slot and the ARM's feed keep the machine's audio. CTCSS (67..254 Hz)
   came out nearly as loud as the speech: the de-emphasis lifts it (100
   Hz at 600 Hz deviation 1.5 dB under 1 kHz at 3 kHz). An elliptic
   high-pass of order 4: 0.5 dB ripple from 320 Hz up, 40 dB down from
   its stopband edge (about 200 Hz); -2.8 dB at 300 Hz, -15.8 dB at
   250 Hz, -37 dB at 200 Hz, -49 dB at 100 Hz. Made with
       scipy.signal.ellip(4, 0.5, 40, 320, 'high', fs=48000, output='sos')
   as two sections b0 b1 b2 a1 a2 (a0 = 1), run by lp_run().
   tests/test_nfm_voice.c */
static const float voice_c[2][5] = {
  { 0.89973931f, -1.79937271f, 0.89973931f, -1.91490728f, 0.91866393f },
  { 1.0f, -1.99941681f, 1.0f, -1.98768457f, 0.98932869f },
};
static struct lp voice_hp;

static void voice_reset(void)
{
  int k, j;

  voice_hp.n = 2;
  for (k = 0; k < 2; k++) {
    for (j = 0; j < 5; j++)
      voice_hp.c[k][j] = voice_c[k][j];
    voice_hp.s1[k] = voice_hp.s2[k] = 0.0f;
  }
}

float nfm_voice(float a)
{
  return lp_run(&voice_hp, a);
}
#include "tonesq.h"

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

/* The reading's high-pass: Butterworth, order 4, 6 kHz (-25.5 dB at
   3 kHz, -39.8 at 2 kHz):
       scipy.signal.butter(4, 6000, 'high', fs=48000, output='sos')
   two sections b0 b1 b2 a1 a2 (a0 = 1), run by lp_run() */
static const float noise_c[2][5] = {
  { 0.34682181f, -0.69364362f, 0.34682181f, -0.85539793f, 0.20971536f },
  { 1.0f, -2.0f, 1.0f, -1.11302985f, 0.57406192f },
};
#define K_NQ (1.0f / 480.0f)    /* the reading's average: 10 ms */
/* An empty channel's power above 6 kHz, by the width: the angle of
   noise, whatever its level, through the channel filter. Measured on
   the host (complex white noise, this file): 0.977 at 15 kHz, 0.468 at
   10, 0.240 at 7; (bw / 15 kHz)^2 x 0.98 is within 0.5 dB of each */
#define QUIET_REF(bw) (0.98f * ((bw) / 15000.0f) * ((bw) / 15000.0f))
static struct lp noise_hp;
static float pn;                /* the power above 6 kHz, averaged */
static float pn_ref;            /* an empty channel's at this width (reset) */
static int quiet;               /* the reading, 0.5 dB under pn_ref, 0..255 */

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
  tsq_rx_reset();               /* the tone squelch's decoders (tonesq.h) */
  if (bw <= 0.0f)
    bw = 15000.0f;
  gate = 8.0f / sqrt_(0.2f * bw);       /* 4 spreads of noise's estimate */
  noise_k = bw > NOISE_REF_HZ ? NOISE_REF_HZ / bw : 1.0f;
  voice_reset();                /* ShackBox: the speaker's high-pass (top) */
  {
    int k, j;

    noise_hp.n = 2;
    for (k = 0; k < 2; k++) {
      for (j = 0; j < 5; j++)
        noise_hp.c[k][j] = noise_c[k][j];
      noise_hp.s1[k] = noise_hp.s2[k] = 0.0f;
    }
  }
  pn_ref = QUIET_REF(bw);
  pn = pn_ref;                  /* as an empty channel until measured */
  quiet = 0;
}

int nfm_quiet(void)
{
  return quiet;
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
  /* angle of (a + jb)(pa - j pb) */
  v = atan2_(b * pa - a * pb, a * pa + b * pb) * K_DEV;
  pa = a;
  pb = b;
  a = lp_run(&noise_hp, v);     /* the noise squelch's band (top) */
  pn += K_NQ * (a * a - pn);
  if (++sm_n >= SM_EVERY) {
    float q;

    sm_n = 0;
    meter = meter_now();
    q = 6.0206f * log2f_(pn_ref / (pn + 1e-20f));       /* 2 x dB */
    quiet = q <= 0.0f ? 0 : q >= 255.0f ? 255 : (int)(q + 0.5f);
  }
  tsq_rx(v);                    /* CTCSS / DCS from the discriminator itself (tonesq.h), before
                                   the audio low-pass, the de-emphasis and nfm_voice's high-pass */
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
