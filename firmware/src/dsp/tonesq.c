/* ShackBox's tone squelch: CTCSS and DCS on FM, the 1750 Hz burst
   (tonesq.h has the words and what goes where).

   Ported from crates/tonesq (ShackBox's own, MIT): filter.rs's front end
   (a 4th-order Butterworth low-pass at 300 Hz, then down to 2 kHz),
   ctcss.rs's detector, dcs.rs's detector with a target, golay.rs's
   Golay (23,12) code and encode.rs's generators, with the crate's
   thresholds. What differs: the rate is fixed (48 kHz in, 24 to 1); the
   crate's hang is the ARM's here (drivers/tone_sql.c: these detectors
   close after 80 ms without the tone, the ARM 200 ms after that), so the
   ARM's squelch sees the same; the CTCSS level floor (the crate's
   min_amplitude, which it found stops in-band voice opening it) is set,
   the discriminator's scale being known; DCS looks only for the code the
   ARM asked for; and the work of the 50 tones is spread over the frames
   (below), so no frame takes much more than another.

   The DCS code (golay.rs, which says how it was settled): a 23-bit word,
   bit 0 sent first: the 9 code bits (least significant first), then
   0 0 1, then 11 check bits; read as a polynomial, every word is a
   multiple of g(x) = x^11 + x^10 + x^6 + x^5 + x^4 + x^2 + 1 (0xC75), so
   the check bits are x^11 d(x) mod g(x). Inverted: every bit flipped.
   134.4 bit/s, NRZ, low-passed at 300 Hz.

   Cost, in the upstream SHARC simulator (one cycle an instruction; the
   frame's budget is 5120), the busiest frame of 600 in FM with a 1 kHz
   tone: receive 1833 cycles without a decoder, 2139 with CTCSS (average
   +209), 2028 with DCS (+72); transmit 2611 without a tone, 2762 with
   CTCSS (+148). Nothing with no decoder and no tone. DCS's Golay table
   (2048 words) is made once at the program's start (tsq_start), before
   the frames: made at the first DTCS word, the simulator saw 93 of 600
   ticks run two frames to catch up. */

#include "tonesq.h"
#include "rx.h"
#include "filt.h"

#define PI 3.14159265f
#define DECIM 24                /* 48 kHz to 2 kHz */
#define FS2 2000.0f
#define BLOCK_N 80              /* 40 ms at 2 kHz */
#define BLOCK_MS 40
#define W 4                     /* blocks in the window (160 ms) */
#define SLOTS (W + 1)           /* and the one filling */
#define PER_FRAME 3             /* tone oscillators a frame: 50 in 17 frames of 24 */
#define DECIDE_CHUNK 10         /* tones searched a frame at a block's end */
/* ctcss.rs Params::default(), and the level floor */
#define OPEN_SHARE 0.5f
#define OPEN_DF 1.0f
#define OPEN_PAIR_DF 1.4f
#define OPEN_DRIFT 0.5f
#define CONFIRM 2
#define MIN_AMP 0.03f           /* 150 Hz of deviation (1 = 5 kHz) */
#define HOLD_SHARE 0.1f
#define HOLD_DF 1.5f
#define HANG_MS 40              /* closed at the second block without it */
#define REVERSE_LOCK_MS 300
/* dcs.rs */
#define BAUD 134.4f
#define OPEN_RUN 23
#define RESUME_RUN 4
#define DCS_HANG_BITS 5         /* about 40 ms */
#define G_POLY 0xC75
#define MASK23 0x7FFFFF

const int tsq_ctcss_dhz[TSQ_CTCSS_N] = {
  670, 693, 719, 744, 770, 797, 825, 854, 885, 915,
  948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230, 1273,
  1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679,
  1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995,
  2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541
};

/* ---------------------------------------------------------- biquads */

/* one section, transposed direct form II (filter.rs Biquad) */
struct bq {
  float b0, b1, b2, a1, a2, z1, z2;
};

#define Q4A 0.5411961f          /* a 4th-order Butterworth's two sections */
#define Q4B 1.306563f

static void bq_set(struct bq *f, float b0, float b1, float b2, float a0, float a1, float a2)
{
  f->b0 = b0 / a0;
  f->b1 = b1 / a0;
  f->b2 = b2 / a0;
  f->a1 = a1 / a0;
  f->a2 = a2 / a0;
  f->z1 = f->z2 = 0.0f;
}

/* the RBJ cookbook's low-pass (hp 0) or high-pass (hp 1) at @fc */
static void bq_design(struct bq *f, float fs, float fc, float q, int hp)
{
  float w = 2.0f * PI * fc / fs, s = sin_(w), c = cos_(w), al = s / (2.0f * q);

  if (hp)
    bq_set(f, 0.5f * (1.0f + c), -(1.0f + c), 0.5f * (1.0f + c), 1.0f + al, -2.0f * c, 1.0f - al);
  else
    bq_set(f, 0.5f * (1.0f - c), 1.0f - c, 0.5f * (1.0f - c), 1.0f + al, -2.0f * c, 1.0f - al);
}

static float bq_run(struct bq *f, float x)
{
  float y = f->b0 * x + f->z1;

  f->z1 = f->b1 * x - f->a1 * y + f->z2;
  f->z2 = f->b2 * x - f->a2 * y;
  return y;
}

/* ------------------------------------------------------------- Golay */

static int rem23(int v)
{
  int k;

  for (k = 22; k >= 11; k--)
    if ((v >> k) & 1)
      v ^= G_POLY << (k - 11);
  return v;
}

static int syndrome(int w)
{
  return rem23(w & MASK23);
}

static int golay_encode(int d)
{
  d &= 0xFFF;
  return d | rem23(d << 11) << 12;
}

int tsq_dcs_word(int code, int inverted)
{
  int w = golay_encode(0x800 | (code & 0x1FF));

  return inverted ? ~w & MASK23 : w;
}

static int rotate1(int w)       /* bit 1 becomes bit 0 */
{
  w &= MASK23;
  return (w >> 1) | (w & 1) << 22;
}

static int leaders[2048];       /* the error pattern of up to 3 bits for each syndrome */
static int leaders_made;

static void leaders_make(void)
{
  int i, j, k, a, b, c;

  for (i = 0; i < 23; i++) {
    a = 1 << i;
    leaders[syndrome(a)] = a;
    for (j = i + 1; j < 23; j++) {
      b = a | 1 << j;
      leaders[syndrome(b)] = b;
      for (k = j + 1; k < 23; k++) {
        c = b | 1 << k;
        leaders[syndrome(c)] = c;
      }
    }
  }
  leaders[0] = 0;
  leaders_made = 1;
}

/* at the program's start, before the frames run: the table's 2047
   syndromes, made when DTCS was first chosen, stalled the frame loop
   (in the simulator 93 of 600 ticks ran two frames to catch up) */
void tsq_start(void)
{
  if (!leaders_made)
    leaders_make();
}

static int ones(int x)
{
  int n = 0;

  while (x) {
    x &= x - 1;
    n++;
  }
  return n;
}

/* ------------------------------------------------------ the 5C word */

static int cfg;                 /* its bits 23..0 */
static int rx_on;               /* TSQ_RX_CTCSS | TSQ_RX_DCS of it */
static int dcs_target;          /* the stream asked for (tsq_dcs_word) */

static void ctcss_reset(void);
static void dcs_reset(void);

void tsq_word(int w)
{
  int was = rx_on, t;

  cfg = w & 0xFFFFFF;
  rx_on = cfg & (TSQ_RX_CTCSS | TSQ_RX_DCS);
  t = tsq_dcs_word(cfg & 0x1FF, (cfg >> 9) & 1);
  if ((rx_on & TSQ_RX_DCS) && !leaders_made)
    leaders_make();
  if (rx_on != was || t != dcs_target) {
    dcs_target = t;
    tsq_rx_reset();
  }
}

/* ---------------------------------------------------------- transmit */

static int tx_kind;             /* TSQ_TX_*, this transmission's */
static int tx_ok;               /* FM or FM-N, the microphone's sound */
static unsigned tx_ph, tx_inc;  /* CTCSS: phase, 2^32 a turn */
static float tx_dev;            /* the sub-audible signal's peak, turns a sample */
static int tx_dcs, tx_bit, tx_acc;      /* DCS: its stream, the bit sent, the bit clock */
static struct bq tx_lp[2];
static unsigned b_ph, b_inc;    /* the burst */
static float b_dev;

/* sin(2 pi ph / 2^32) */
static float sin_turn(unsigned ph)
{
  return sin_((float)(int)ph * (2.0f * PI / 4294967296.0f));
}

void tsq_tx_start(int mode, int data)
{
  int dhz = cfg & 0xFFF, step = (cfg >> 12) & 0x3F;
  int narrow = mode == RX_FMN;

  tx_ok = (mode == RX_FM || mode == RX_FMN) && !data;
  tx_kind = tx_ok ? (cfg >> 22) & 3 : TSQ_TX_NONE;
  if (tx_kind == TSQ_TX_CTCSS && (dhz < TSQ_DHZ_MIN || dhz > TSQ_DHZ_MAX))
    tx_kind = TSQ_TX_NONE;
  tx_dev = (step ? 25.0f * (float)step : narrow ? TSQ_DEV_FMN : TSQ_DEV_FM) / FS;
  tx_ph = 0;
  /* dhz / 10 Hz a turn at 48 kHz: dhz x 2^32 / 480000 */
  tx_inc = (unsigned)((float)dhz * 8947.8485f + 0.5f);
  tx_dcs = tsq_dcs_word(cfg & 0x1FF, (cfg >> 9) & 1);
  tx_bit = tx_acc = 0;
  bq_design(&tx_lp[0], FS, 300.0f, Q4A, 0);
  bq_design(&tx_lp[1], FS, 300.0f, Q4B, 0);
  b_ph = 0;
  b_inc = (unsigned)(1750.0f * 89478.485f + 0.5f);      /* 2^32 / 48000 a hertz */
  b_dev = (narrow ? TSQ_BURST_DEV_FMN : TSQ_BURST_DEV_FM) / FS;
}

float tsq_tx_turns(void)
{
  float t = 0.0f, x;

  if (!tx_ok)
    return 0.0f;
  if (tx_kind == TSQ_TX_CTCSS) {
    t = tx_dev * sin_turn(tx_ph);
    tx_ph += tx_inc;
  } else if (tx_kind == TSQ_TX_DCS) {
    /* encode.rs DcsTx: exactly 134.4 bit/s, 1344 against 480000 a bit */
    x = (tx_dcs >> tx_bit) & 1 ? 1.0f : -1.0f;
    t = tx_dev * bq_run(&tx_lp[1], bq_run(&tx_lp[0], x));
    tx_acc += 1344;
    if (tx_acc >= 480000) {
      tx_acc -= 480000;
      tx_bit = tx_bit >= 22 ? 0 : tx_bit + 1;
    }
  }
  if (cfg & TSQ_BURST) {
    t += b_dev * sin_turn(b_ph);
    b_ph += b_inc;
  } else {
    b_ph = 0;
  }
  return t;
}

/* ----------------------------------------------------------- receive */

static struct bq f_lp[2];       /* the front: 300 Hz at 48 kHz */
static int f_k;                 /* frames to the next decimated sample */

/* CTCSS (ctcss.rs) */
static struct bq c_hp, c_lp[2];
static float rot_c[TSQ_CTCSS_N], rot_s[TSQ_CTCSS_N];
static float osc_c[TSQ_CTCSS_N], osc_s[TSQ_CTCSS_N];
static float ring_r[SLOTS][TSQ_CTCSS_N], ring_i[SLOTS][TSQ_CTCSS_N], ering[SLOTS];
static int head, filled;        /* the slot filling; complete blocks before it */
static int blk_k;               /* samples in the filling block */
static float cur;               /* the decimated sample the oscillators take */
static int upd;                 /* the next tone to take it; TSQ_CTCSS_N done */
static int dstage = -1;         /* the decision's step at a block's end; -1 none */
static int best;
static float best_p;
static int cand, cand_n;
static float cand_df;
static int open_t, miss_ms, lock_t, lock_ms;

/* DCS (dcs.rs) */
static float m1, m0, d_ph, d_integ;
static int d_started, d_prev_side;
static int d_w, d_nbits, d_prev_c, d_run, d_good, d_open, d_miss, d_lockout;
static float to_rc, to_rs, to_c, to_s, to_ar, to_ai, to_e;
static int to_n, to_hits, to_lock;

static void ctcss_reset(void)
{
  int t;
  float w;

  bq_design(&c_hp, FS2, 45.0f, 0.70710678f, 1);
  bq_design(&c_lp[0], FS2, 280.0f, Q4A, 0);
  bq_design(&c_lp[1], FS2, 280.0f, Q4B, 0);
  for (t = 0; t < TSQ_CTCSS_N; t++) {
    w = 2.0f * PI * (float)tsq_ctcss_dhz[t] * 0.1f / FS2;
    rot_c[t] = cos_(w);
    rot_s[t] = sin_(w);
    osc_c[t] = 1.0f;
    osc_s[t] = 0.0f;
  }
  head = filled = blk_k = 0;
  upd = TSQ_CTCSS_N;
  dstage = -1;
  cand = open_t = -1;
  cand_n = miss_ms = lock_ms = 0;
  lock_t = -1;
}

static void dcs_reset(void)
{
  float w = 2.0f * PI * BAUD / FS2;

  d_started = d_prev_side = 0;
  m1 = m0 = d_ph = d_integ = 0.0f;
  d_w = d_nbits = d_prev_c = d_run = d_good = d_miss = d_lockout = 0;
  d_open = 0;
  to_rc = cos_(w);
  to_rs = sin_(w);
  to_c = 1.0f;
  to_s = to_ar = to_ai = to_e = 0.0f;
  to_n = to_hits = to_lock = 0;
}

void tsq_rx_reset(void)
{
  bq_design(&f_lp[0], FS, 300.0f, Q4A, 0);
  bq_design(&f_lp[1], FS, 300.0f, Q4B, 0);
  f_k = 0;
  ctcss_reset();
  dcs_reset();
}

/* the complete blocks, oldest first: the slot of the i-th of n */
static int slot(int i, int n)
{
  return (head - n + i + 2 * SLOTS) % SLOTS;
}

/* tone t over the window: its share of the energy, the mean frequency
   error and the worst between neighbouring blocks, Hz */
static void stats(int t, float *share, float *df, float *worst)
{
  float xr = 0.0f, xi = 0.0f, e = 0.0f, qr = 0.0f, qi = 0.0f, pr = 0.0f, pi = 0.0f;
  float cr, ci, a, p, nw;
  float to_hz = 1.0f / (2.0f * PI * (float)BLOCK_N / FS2);
  int i, s, n = filled;

  *worst = 0.0f;
  for (i = 0; i < n; i++) {
    s = slot(i, n);
    xr += ring_r[s][t];
    xi += ring_i[s][t];
    e += ering[s];
    if (i > 0) {                /* this block times the last's conjugate */
      cr = ring_r[s][t] * pr + ring_i[s][t] * pi;
      ci = ring_i[s][t] * pr - ring_r[s][t] * pi;
      qr += cr;
      qi += ci;
      a = atan2_(ci, cr) * to_hz;
      if (a < 0.0f)
        a = -a;
      if (a > *worst)
        *worst = a;
    }
    pr = ring_r[s][t];
    pi = ring_i[s][t];
  }
  nw = (float)(n * BLOCK_N);
  p = xr * xr + xi * xi;
  *share = e > 1e-20f ? p / (0.5f * nw * e) : 0.0f;
  *df = atan2_(qi, qr) * to_hz;
}

/* block s's tone t holds at least half its energy */
static int strong(int s, int t)
{
  float p = ring_r[s][t] * ring_r[s][t] + ring_i[s][t] * ring_i[s][t];

  return ering[s] > 1e-20f && p / (0.5f * (float)BLOCK_N * ering[s]) >= 0.5f;
}

/* blocks a and b of tone t turned more than about 143 degrees apart */
static int opposed(int a, int b, int t)
{
  float cr = ring_r[a][t] * ring_r[b][t] + ring_i[a][t] * ring_i[b][t];
  float m = (ring_r[a][t] * ring_r[a][t] + ring_i[a][t] * ring_i[a][t]) *
    (ring_r[b][t] * ring_r[b][t] + ring_i[b][t] * ring_i[b][t]);

  return m > 0.0f && cr < -0.8f * sqrt_(m);
}

/* ctcss.rs reversed(): the open tone's phase turned round (a reverse burst) */
static int reversed(int t)
{
  int k0, k1, k2;

  if (filled < 3)
    return 0;
  k0 = slot(filled - 1, filled);
  k1 = slot(filled - 2, filled);
  k2 = slot(filled - 3, filled);
  return (strong(k0, t) && strong(k1, t) && opposed(k0, k1, t)) ||
    (strong(k0, t) && strong(k2, t) && !strong(k1, t) && opposed(k0, k2, t));
}

/* ctcss.rs decide(), once the strongest tone is known */
static void decide(void)
{
  float share, df, worst, amp, s, d, w2;
  int locked = lock_t == best, present;

  stats(best, &share, &df, &worst);
  amp = sqrt_(best_p > 0.0f ? best_p : 0.0f) * 2.0f / (float)(filled * BLOCK_N);
  present = share >= OPEN_SHARE && amp >= MIN_AMP && (df < 0.0f ? -df : df) <= OPEN_DF &&
    worst <= OPEN_PAIR_DF && !locked;
  if (open_t >= 0) {
    if (reversed(open_t)) {
      lock_t = open_t;
      lock_ms = REVERSE_LOCK_MS;
      open_t = cand = -1;
      return;
    }
    stats(open_t, &s, &d, &w2);
    if (s >= HOLD_SHARE && (d < 0.0f ? -d : d) <= HOLD_DF) {
      miss_ms = 0;
    } else {
      miss_ms += BLOCK_MS;
      if (miss_ms > HANG_MS)
        open_t = cand = -1;
    }
    return;
  }
  if (present) {
    d = df - cand_df;
    if (cand == best && (d < 0.0f ? -d : d) <= OPEN_DRIFT) {
      cand_n++;
    } else {
      cand = best;
      cand_n = 1;
    }
    cand_df = df;
    if (cand_n >= CONFIRM) {
      open_t = best;
      miss_ms = 0;
    }
  } else {
    cand = -1;
    cand_n = 0;
  }
}

/* a block's end done: the next frames decide (dstage) */
static void block_end(void)
{
  head = (head + 1) % SLOTS;
  if (filled < W)
    filled++;
  if (lock_t >= 0) {
    lock_ms -= BLOCK_MS;
    if (lock_ms <= 0)
      lock_t = -1;
  }
  if (filled >= 2) {
    dstage = 0;
    best = 0;
    best_p = -1.0f;
  }
}

/* one step of the work spread over the frames */
static void ctcss_step(void)
{
  int t, end, i, s;
  float y, oc, os, m, xr, xi, p;

  if (upd < TSQ_CTCSS_N) {      /* the oscillators take cur */
    end = upd + PER_FRAME < TSQ_CTCSS_N ? upd + PER_FRAME : TSQ_CTCSS_N;
    y = cur;
    for (t = upd; t < end; t++) {
      oc = osc_c[t];
      os = osc_s[t];
      if (blk_k == 0) {         /* a block's first sample: back on the unit circle */
        m = 1.5f - 0.5f * (oc * oc + os * os);
        oc *= m;
        os *= m;
        ring_r[head][t] = y * oc;
        ring_i[head][t] = -y * os;
      } else {
        ring_r[head][t] += y * oc;
        ring_i[head][t] -= y * os;
      }
      osc_c[t] = oc * rot_c[t] - os * rot_s[t];
      osc_s[t] = oc * rot_s[t] + os * rot_c[t];
    }
    upd = end;
    if (upd == TSQ_CTCSS_N) {
      ering[head] = (blk_k == 0 ? 0.0f : ering[head]) + y * y;
      if (++blk_k >= BLOCK_N) {
        blk_k = 0;
        block_end();
      }
    }
    return;
  }
  if (dstage < 0)
    return;
  if (dstage * DECIDE_CHUNK < TSQ_CTCSS_N) {    /* the strongest tone, a chunk a frame */
    end = (dstage + 1) * DECIDE_CHUNK;
    if (end > TSQ_CTCSS_N)
      end = TSQ_CTCSS_N;
    for (t = dstage * DECIDE_CHUNK; t < end; t++) {
      xr = xi = 0.0f;
      for (i = 0; i < filled; i++) {
        s = slot(i, filled);
        xr += ring_r[s][t];
        xi += ring_i[s][t];
      }
      p = xr * xr + xi * xi;
      if (p > best_p) {
        best_p = p;
        best = t;
      }
    }
    dstage++;
    return;
  }
  decide();
  dstage = -1;
}

/* dcs.rs turn_off(): the 134.4 Hz turn-off code */
static void turn_off(float v)
{
  float c = to_c, s = to_s, m, p, share;

  to_ar += v * c;
  to_ai -= v * s;
  to_e += v * v;
  to_c = c * to_rc - s * to_rs;
  to_s = c * to_rs + s * to_rc;
  if (++to_n < 90)              /* 45 ms */
    return;
  m = 1.5f - 0.5f * (to_c * to_c + to_s * to_s);
  to_c *= m;
  to_s *= m;
  p = to_ar * to_ar + to_ai * to_ai;
  share = to_e > 1e-20f ? p / (0.5f * (float)to_n * to_e) : 0.0f;
  to_ar = to_ai = to_e = 0.0f;
  to_n = 0;
  if (share >= 0.6f)
    to_hits++;
  else
    to_hits = 0;
  if (to_hits >= 2 && d_open) {
    d_open = 0;
    d_run = d_good = 0;
    d_lockout = 23;             /* shut for about a word */
    to_lock = 23;
  }
}

/* a 23-bit window stream x is the asked code's, turned */
static int is_target(int x)
{
  int r;

  for (r = 0; r < 23; r++) {
    if (x == dcs_target)
      return 1;
    x = rotate1(x);
  }
  return 0;
}

/* dcs.rs bit() */
static void dcs_bit(int b)
{
  int c, e, consistent;

  d_w = (d_w >> 1) | b << 22;
  if (d_nbits < 23) {
    d_nbits++;
    if (d_nbits < 23)
      return;
  }
  if (d_lockout > 0)
    d_lockout--;
  if (to_lock > 0)
    to_lock--;
  e = leaders[syndrome(d_w)];
  c = d_w ^ e;
  e = ones(e);
  consistent = c == rotate1(d_prev_c);
  d_prev_c = c;
  if (consistent) {
    d_run++;
    d_good = e <= 2 ? d_good + 1 : 0;
  } else {
    d_run = d_good = 0;
  }
  if (d_open) {
    if (consistent && d_miss == 0)
      return;
    if (consistent && d_run >= RESUME_RUN && is_target(c)) {
      d_miss = 0;
      return;
    }
    if (++d_miss > DCS_HANG_BITS) {
      d_open = 0;
      d_miss = 0;
    }
  } else if (d_lockout == 0 && d_good >= OPEN_RUN && is_target(c)) {
    d_open = 1;
    d_miss = 0;
  }
}

/* dcs.rs low(): a decimated sample */
static void dcs_low(float y)
{
  float thr, v, err;
  int side;

  if (!d_started) {
    m1 = m0 = y;
    d_started = 1;
  }
  thr = 0.5f * (m1 + m0);
  side = y > thr;
  if (side)
    m1 += (1.0f / (0.05f * FS2)) * (y - m1);
  else
    m0 += (1.0f / (0.05f * FS2)) * (y - m0);
  v = y - thr;
  turn_off(v);
  if (side != d_prev_side) {    /* a level change: on a bit's edge (phase 0) */
    err = d_ph > 0.5f ? d_ph - 1.0f : d_ph;
    d_ph -= 0.12f * err;
  }
  d_prev_side = side;
  d_integ += v;
  d_ph += BAUD / FS2;
  if (d_ph >= 1.0f) {
    d_ph -= 1.0f;
    side = d_integ > 0.0f;
    d_integ = 0.0f;
    dcs_bit(side);
  } else if (d_ph < 0.0f) {
    d_ph += 1.0f;
  }
}

void tsq_rx(float v)
{
  float y;

  if (!rx_on)
    return;
  y = bq_run(&f_lp[1], bq_run(&f_lp[0], v));
  if (++f_k >= DECIM) {
    f_k = 0;
    if (rx_on & TSQ_RX_DCS)
      dcs_low(y);
    if (rx_on & TSQ_RX_CTCSS) {
      cur = bq_run(&c_lp[1], bq_run(&c_lp[0], bq_run(&c_hp, y)));
      upd = 0;                  /* the last sample's 50 were done 7 frames ago */
    }
  }
  if (rx_on & TSQ_RX_CTCSS)
    ctcss_step();
}

/* The reading's own status word (status.c, tonesq.h): with a decoder
   on, every TSQ_POLL_EVERY-th call gives 2C 00 rr rr in *@w, 1; else 0
   (no decoder: never, so the answers are stock's own as before) */
int tsq_poll(int *w)
{
  static int n;

  if (!rx_on) {
    n = 0;
    return 0;
  }
  if (++n < TSQ_POLL_EVERY)
    return 0;
  n = 0;
  *w = TSQ_READING_WORD | tsq_reading();
  return 1;
}

int tsq_reading(void)
{
  if (rx_on & TSQ_RX_DCS)
    return 1 << 14 | (d_open ? 1 << 13 : 0) | (to_lock > 0 ? 1 << 12 : 0) | (cfg & 0x3FF);
  if (rx_on & TSQ_RX_CTCSS)
    return (open_t >= 0 ? open_t + 1 : 0) | (lock_t >= 0 ? 1 << 6 : 0);
  return 0;
}
