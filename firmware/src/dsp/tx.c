/* Transmit: the samples to the FPGA on SPORT2A (the transmit IF).

   The transmit IF [HW, 2026-12-11, at 438.5 and 145.5 MHz, a DM-32
   receiving]:
   - complex baseband, 48 000 samples a second, slot 0 I, slot 1 Q, at
     the frequency the ARM tunes to: all zeros, no RF; a constant on I
     or on Q, a carrier there;
   - its spectrum inverted: I + jQ = e^(+j w t) came out 6 kHz BELOW the
     carrier for a tone of +6 kHz. So a signal z is sent as its
     conjugate: slot 0 Re z, slot 1 -Im z. Not checked on HF (no second
     receiver for it).
   - the level: the RF power follows |z| linearly up to about 0.03 of
     full scale (FORL and the DM-32's dBm, at RF POWER 10 %); above it
     the radio's ALC holds the power near the RF POWER setting (the drive
     DAC). A constant 0.25, as here for FM and CW, gave the same power as
     the stock program (1.15 W at 10 %, UHF).

   The modulators, by the receiver's mode (the 22 word, rx.h); the audio
   is the microphone's (SPORT3B's slot 1: board.h) or a test signal:
   - FM, FM-N: pre-emphasis (+6 dB an octave), a clipper, a 3 kHz
     low-pass, then the phase: 5 kHz deviation (FM-N 2.5 kHz) at full
     audio; constant level FM_LEVEL. The low-pass's output is held to
     full audio again (ShackBox), so its ringing never deviates further.
   - AM: a 3 kHz low-pass, the limiter on the audio (never past 100 %
     modulation); z = peak (1 + a) / 2: the carrier at half the peak.
   - DSB (ShackBox, #115; the code RX_DSB, radio.c's in LSB and USB with
     DSB chosen in the QUICK MENU): double sideband, suppressed carrier.
     USB's z below, its real part as I and Q = 0: a tone at f is then
     cos at +f and -f, half the amplitude each, the TBW's passband on
     both sides (MID: 300..2700 Hz either side, 5.4 kHz in all), no
     carrier (the passband starts at lo). A full-scale tone's |z| is the
     peak, as SSB's, so DSB's PEP is SSB's; COMP and the limiter as SSB's.
     The IF real: the spectrum's inversion does not matter to it.
   - USB, LSB: COMP first, when on (below); then the Weaver method, as ssb.c's receiver in reverse: the
     audio shifted down by fa, low-passed to half the passband (I and
     Q), then up by fa: the upper sideband, audio f at +f, lo..hi of the
     audio, fa = (lo + hi) / 2, lo and hi by the TBW (tx_tbw(): MID
     300..2700, fa 1500, the low-pass 1200 Hz, unless the ARM says
     otherwise). LSB is its conjugate, audio f at -f. (Shifting down by
     fa instead, as before, put f at f - 3000 Hz: the lower sideband but
     upside down, 1 kHz at -2 kHz [HackRF, 2026-12-12].) A full-scale
     tone gives |z| = peak; then the peak limiter (txlim.c) keeps |z| at
     most the peak.
   - The ALC, SSB's and AM's (upstream's, va3bpf/Open705 bf75c78): the
     ARM sends the peak, the level that just reaches the radio's ALC for
     its RF POWER on the band (the 6F word; radio.c alc_level): below it
     the RF follows the IF linearly, above it the radio's own ALC holds
     the power. The limiter keeps the envelope's peaks at it. Upstream's
     tx.c has its own limiter (2 ms look-ahead, 0.5 ms attack, 200 ms
     release); ShackBox keeps one limiter, txlim.c (a triangular attack
     over its 2 ms look-ahead, 100 ms release, its ceiling proven and
     host-tested), with upstream's peak as its ceiling: SSB's at the
     peak, AM's audio at half of it (100 %). No sample is clipped.
   - COMP, the speech compressor (SSB, as stock's; the 6A word;
     upstream's): before the modulator, the audio's peak followed (2 ms
     up, 150 ms down) and the gain set to bring it to full scale, at most
     COMP level x 2 dB (0..20 dB) and never below 1: quiet speech comes
     up, loud stays. The average power rises, the peak stays the ALC's.
     The meter's reading is how far under its most the gain is (0..20
     dB), as stock's COMP meter. ShackBox: on the microphone's speech
     only, never the ARM's sound (the data modes) or the test signals.
   - CW, CW-R: a carrier at level FM_LEVEL keyed by the keyer's envelope
     (keyer.c, upstream's: the paddle, its rise time) while the ARM has it
     on (CW), or while a keyer memory's runs play through it (cwkey.h,
     the 64 words, ShackBox's); else for as long as the transmit bit is
     on.
   - RTTY, RTTY-R: a carrier (RTTY's mark), level FM_LEVEL.
   - The digital voice modes: the ARM's frequency (armlink.c link_tx()),
     Hz, a sample; its phase at level FM_LEVEL.
   - FreeDV: the ARM's modem audio (link_tx_audio()) in place of the
     microphone, through USB's modulator and the limiter; no COMP (the
     modem's own clipper has shaped its peaks).
   Every mode ramps on and off over RAMP_N samples (raised cosine), so no
   key clicks.

   Test signals instead of the microphone, by hand from the ARM ("dsp w"):
     7E 00 0000   none: the microphone
     7E 01 LLLL   a tone (frequency by 7D), level L = LLLL / 32768
     7E 02 LLLL   two tones, 700 and 1900 Hz, L / 2 each
     7E 04 LLLL   the tone of 7E 01 at 8 L: up to 18 dB over full scale,
                  into the limiter (the ALC)
     7E 03 LLLL   in any mode, the transmit IF itself: e^(j 2 pi f t)
                  at level L, f the tone's (7D), to measure the
                  transmitter's passband with its power meter
     (The bench's ceiling by hand, once 7E 10 LLLL, is now the 6F word
     by hand: "dsp w 6F00LLLL", until the next RF POWER change.)
     7D ffffff   the tone, Hz (signed 24 bits: below the carrier for
                  7E 03) */

#include "tx.h"
#include "rx.h"
#include "filt.h"
#include "armlink.h"
#include "fmath.h"
#include "txlim.h"
#include "cwkey.h"
#include "keyer.h"

#define PI 3.14159265f
#define FM_LEVEL 0.25f
#define PEAK 0.03f              /* SSB's and AM's peak until the ARM sends one */
#define RAMP_N 240              /* 5 ms */

static float peak = PEAK;       /* the 6F word: the IF's peak (the ALC) */

/* COMP (above) */
#define K_COMP_UP 0.0104f       /* 1 - e^(-1 / (48 kHz x 2 ms)) */
#define K_COMP_DOWN 0.000139f   /* 1 - e^(-1 / (48 kHz x 150 ms)) */
#define K_METER 0.00139f        /* the meter's fall: 15 ms */
static int comp_on;
static float comp_max = 1.0f;   /* the most gain: 10^(level x 2 / 20) */
static float comp_max_db;
static float comp_peak;         /* the audio's peak, followed */
static float comp_meter = -1.0f;        /* dB; -1 none (not on, not SSB) */

/* The microphone's gain: its codec has 21 dB in front (board.c's set-up,
   as stock's); this is a guess, not yet set by ear [open]. */
#define MIC_GAIN 10.0f
/* The ARM's sound (the 7B word's source 4, txsrc.c): a fixed data level
   instead, no MIC GAIN: its full scale a full-scale tone, |z| = PEAK in
   SSB, the limiter's ceiling (so a single tone up to full scale is not
   limited; multi-tone peaks above it are). */
#define DATA_GAIN 1.0f
static int data_src;            /* tx_source(): the ARM's sound */
static int from_mic;            /* audio(): this sample the microphone's (COMP's) */
static float mic1, mic_hp;      /* the high-pass's last input, output */

void tx_source(int src)
{
  data_src = src == 4;
}

static int test;                /* 0, 1 tone, 2 two tones, 3 the IF's tone, 4 a tone 8x */
static float test_level;
static struct nco tone_a = { 1.0f, 0.0f, 0.99144486f, 0.13052619f }; /* 1 kHz */
static struct nco tone_b;

static int was_on, mode_now;
static int ramp;                /* 0..RAMP_N: the envelope's step */
static float env;

static struct lp lp_a;          /* the audio's low-pass (FM, AM) */
static struct lp lp_i, lp_q;    /* SSB's */
static struct nco down, up;     /* SSB's shifts */
static float pre1;              /* FM's pre-emphasis: the last input */
static float phase;             /* FM's, in turns (cycles) */
static float dev;               /* FM's deviation, turns a sample at a = 1 */
static int force;               /* tx_force(): a digital mode's transmitter in any mode */
static float dv_sign = 1.0f;    /* tx_force() bit 8: the digital modes' frequency inverted */
static int dv;                  /* a digital voice mode transmits */
static int fdv;                 /* FreeDV transmits */

/* the limiter's ceiling for the mode transmitting: SSB's |z| at the
   peak; AM's audio part at half of it, so never past 100 % */
static void ceiling_set(void)
{
  lim_ceiling(mode_now == RX_AM ? 0.5f * peak : peak);
}

/* 10^(2 level / 20): 0, 2 .. 20 dB */
static const float comp_gain[11] = {
  1.0f, 1.2589254f, 1.5848932f, 1.9952623f, 2.5118864f, 3.1622777f,
  3.9810717f, 5.0118723f, 6.3095734f, 7.9432823f, 10.0f,
};

void tx_comp(int w)
{
  int level = w & 0xFF;

  if (level > 10)
    level = 10;
  comp_on = (w >> 8) & 1;
  comp_max_db = 2.0f * (float)level;
  comp_max = comp_gain[level];
}

int tx_comp_meter(void)
{
  return was_on && comp_meter >= 0.0f ? (int)(comp_meter * 10.0f + 0.5f) : -1;
}

/* COMP on the audio @a: its gain, up to comp_max */
static float compress(float a)
{
  float m = a < 0.0f ? -a : a, g, db;

  comp_peak += (m > comp_peak ? K_COMP_UP : K_COMP_DOWN) * (m - comp_peak);
  g = comp_peak > 1e-6f ? 1.0f / comp_peak : comp_max;
  if (g > comp_max)
    g = comp_max;
  if (g < 1.0f)
    g = 1.0f;
  db = comp_max_db - 6.0206f * log2f_(g);         /* under the most */
  if (db < 0.0f)
    db = 0.0f;
  if (db > comp_meter)
    comp_meter = db;
  else
    comp_meter += K_METER * (db - comp_meter);
  return a * g;
}

void tx_peak(int w)
{
  int v = w & 0xFFFF;

  peak = v ? (float)v / 32768.0f : PEAK;
  if (peak > LIM_CEIL_MAX)
    peak = LIM_CEIL_MAX;
  ceiling_set();
}

void tx_test(int w)
{
  test = (w >> 16) & 0xFF;
  test_level = (float)(short)(w & 0xFFFF) / 32768.0f;
  nco_set(&tone_b, 1900.0f);
  if (test == 2)
    nco_set(&tone_a, 700.0f);
}

void tx_force(int w)
{
  force = w & 0xFF;
  dv_sign = (w & 0x100) ? -1.0f : 1.0f;
}

void tx_tone(int w)
{
  w &= 0xFFFFFF;
  if (w & 0x800000)
    w -= 0x1000000;
  nco_set(&tone_a, (float)w);
}

/* SSB's TX bandwidth (TBW): the 22 word's low byte, which stock's ARM
   sends with the mode [VM: WIDE 13, MID 19, NAR 1C; docs/ic705/DSP.md,
   "NB and NR levels, TBW, COMP"]. Read as bits 3..2 the low edge's
   index in 100, 200, 300, 500 Hz and bits 1..0 the high edge's in 2500,
   2700, 2800, 2900 Hz [inferred there: the IC-705's TBW menu offers
   those edges, and its defaults WIDE 100-2900, MID 300-2700, NAR
   500-2500 are what the three bytes give; the menu itself was not
   opened]. A byte without bit 4, or none yet: MID, the 300-2700 Hz this
   transmitter always had. Taken at each transmission's start.
   Host-measured (src/tests/test_ssb_tx.c): the edges within 0.01 dB of
   the centre, -6 dB some 30 Hz outside them, 80 dB down from 1.31 times
   the low-pass's cut-off about fa. A Weaver limit: audio f's image is
   2 lo from the passband's edge at baseband, so the lowest audio of a
   wide TBW is poorly kept off the other sideband: WIDE's 100 Hz -35 dBc,
   200 Hz -50 dBc (MID's 300 Hz -94 dBc); from lo + 250 Hz up all three
   are about -80 dBc. */
static const float tbw_lo[4] = { 100.0f, 200.0f, 300.0f, 500.0f };
static const float tbw_hi[4] = { 2500.0f, 2700.0f, 2800.0f, 2900.0f };
static float ssb_lo = 300.0f, ssb_hi = 2700.0f;

void tx_tbw(int w)
{
  int b = w & 0xFF;

  if ((b & 0xF0) != 0x10)
    b = 0x19;                   /* MID */
  ssb_lo = tbw_lo[(b >> 2) & 3];
  ssb_hi = tbw_hi[b & 3];
}

/* The set-up for @mode, at the start of a transmission */
static void tx_reset(int mode)
{
  float fa = 0.5f * (ssb_lo + ssb_hi);  /* SSB: the passband's centre */

  mode_now = mode;
  lp_design(&lp_a, 3000.0f);
  lp_design(&lp_i, 0.5f * (ssb_hi - ssb_lo));
  lp_copy(&lp_q, &lp_i);
  nco_set(&down, -fa);
  nco_set(&up, fa);
  lim_reset();
  ceiling_set();
  comp_peak = 0.0f;
  comp_meter = comp_on && (mode == RX_USB || mode == RX_LSB || mode == RX_DSB) ? 0.0f : -1.0f;
  pre1 = 0.0f;
  phase = 0.0f;
  dev = (mode == RX_FMN ? 2500.0f : 5000.0f) / FS;
  if (force)
    mode = mode_now = force;
  dv = mode >= RX_DSTAR && mode <= RX_NXDN96;
  fdv = mode == RX_FDV;
  if (dv || fdv)
    link_tx_start();
}

/* FM: the carrier's phase advanced by @turns, the sample in *zi, *zq */
static void fm_phase(float turns, float *zi, float *zq)
{
  float p;

  phase += turns;
  phase -= (float)(int)phase;   /* to (-1, 1) turns */
  p = 2.0f * PI * phase;
  if (p > PI)
    p -= 2.0f * PI;
  if (p < -PI)
    p += 2.0f * PI;
  *zi = FM_LEVEL * cos_(p);
  *zq = FM_LEVEL * sin_(p);
}

/* the audio: the test signal, or @mic */
static float audio(float mic)
{
  from_mic = 0;
  if (test == 3)
    nco_step(&tone_a);          /* the IF's tone (tx_frame) */
  if (test == 1 || test == 4) {
    nco_step(&tone_a);
    return (test == 4 ? 8.0f : 1.0f) * test_level * tone_a.c;
  }
  if (test == 2) {
    nco_step(&tone_a);
    nco_step(&tone_b);
    return 0.5f * test_level * (tone_a.c + tone_b.c);
  }
  /* the microphone: its codec's DC offset out (a high-pass at about
     40 Hz), then MIC_GAIN; the ARM's sound the same, at DATA_GAIN */
  mic_hp = mic - mic1 + 0.995f * mic_hp;
  mic1 = mic;
  from_mic = !data_src;
  return (data_src ? DATA_GAIN : MIC_GAIN) * mic_hp;
}

void tx_frame(int on, int mode, float mic, float *si, float *sq)
{
  float a, zi = 0.0f, zq = 0.0f, p;
  int key;

  if (on && !was_on)
    tx_reset(mode);
  was_on = on;
  /* the key: the transmit bit. CW's elements are the keyer's envelope
     (keyer.c), below, the keyer memories' runs included (cwkey.c) */
  key = on;
  /* the envelope: a raised cosine over RAMP_N samples, up while keyed */
  if (key ? ramp < RAMP_N : ramp > 0) {
    ramp += key ? 1 : -1;
    env = 0.5f - 0.5f * cos_(PI * (float)ramp / (float)RAMP_N);
    if (ramp == RAMP_N)
      env = 1.0f;               /* cos_(PI) is -1 only to 2e-5: not over 1 */
  }
  a = audio(mic);               /* always: the high-pass settled at the start */
  if (ramp == 0) {
    *si = *sq = 0.0f;
    return;
  }

  switch (mode_now) {
  case RX_FM:
  case RX_FMN:
    p = a - 0.9f * pre1;        /* pre-emphasis: a zero at 806 Hz */
    pre1 = a;
    p *= 3.0f;                  /* -6.4 dB at 1 kHz, 0 dB at about 2.6 kHz */
    if (p > 1.0f)
      p = 1.0f;
    if (p < -1.0f)
      p = -1.0f;
    p = lp_run(&lp_a, p);
    /* ShackBox (2026-12-23): held to +-1 again after the low-pass. Its
       ringing on a clipped wave took the deviation past the design's
       most: 8.4 kHz for 5 kHz with the 7E 04 test (tests/test_fm_tx.c) */
    if (p > 1.0f)
      p = 1.0f;
    if (p < -1.0f)
      p = -1.0f;
    fm_phase(dev * p, &zi, &zq);
    break;
  case RX_AM:
    zi = 0.5f * peak * lp_run(&lp_a, a);
    zq = 0.0f;
    lim_run(&zi, &zq);          /* the audio at most half the peak: never past 100 % */
    zi += 0.5f * peak;          /* the carrier, half the peak */
    zq = 0.0f;
    break;
  case RX_FDV:
  case RX_USB:
  case RX_LSB:
  case RX_DSB:
    if (fdv)
      a = link_tx_audio(a);     /* the mic to the ARM, its modem back (no COMP) */
    else if (comp_on && from_mic)
      a = compress(a);          /* COMP: speech only, before the TBW's filter */
    nco_step(&down);
    nco_step(&up);
    zi = lp_run(&lp_i, a * down.c); /* the audio shifted down by fa */
    zq = lp_run(&lp_q, a * down.s);
    p = zi * up.c - zq * up.s;  /* then up by fa: USB */
    zq = 2.0f * peak * (zi * up.s + zq * up.c);
    zi = 2.0f * peak * p;
    if (mode_now == RX_DSB)
      zq = 0.0f;                /* DSB: USB's real part, both sidebands (top) */
    lim_run(&zi, &zq);          /* |z| at most the peak (txlim.c): the ALC */
    if (mode_now == RX_LSB)
      zq = -zq;                 /* LSB: USB's conjugate */
    break;
  case RX_CW:
  case RX_CWR:
    zi = keyer_on() || cwkey_gate() ? FM_LEVEL * keyer_env() : FM_LEVEL;
    break;
  case RX_RTTY:
  case RX_RTTYR:
    zi = FM_LEVEL;
    break;
  default:                      /* the digital modes */
    if (dv)
      fm_phase(dv_sign * link_tx(a) / FS, &zi, &zq);
    break;
  }
  if (test == 3) {              /* the IF's test tone, in place of the mode */
    zi = test_level * tone_a.c;
    zq = test_level * tone_a.s;
  }
  /* the transmit IF is inverted: send the conjugate */
  *si = env * zi;
  *sq = -env * zq;
}
