//! CTCSS detector: which of the 50 tones, if any, is on the received
//! audio.
//!
//! The audio is low-passed at 300 Hz, decimated to about 2 kHz,
//! high-passed at 45 Hz (the discriminator's DC) and low-passed again at
//! 280 Hz. Every tone has its own
//! reference oscillator; the audio times each oscillator's conjugate is
//! summed over 40 ms blocks, and the last four blocks (160 ms) make one
//! coherent window. At each block's end:
//!
//! - the tone with the most power in the window is the candidate;
//! - its share of the window's whole energy (1.0 for a pure tone) must
//!   reach [`Params::open_share`]: voice and noise spread their energy, a tone
//!   does not;
//! - its frequency, measured from the phase turn between each pair of
//!   neighbouring blocks, must be within [`Params::open_pair_df_hz`] of the tone's
//!   nominal frequency every time: a voice's pitch glides and wavers, so
//!   it passes a tone's frequency instead of sitting on it. The closest
//!   tones are 2.3 Hz apart (67.0 and 69.3), so a neighbour's tone is
//!   always measured at least 2.3 Hz off and refused. This, not the
//!   window's resolution, is what rejects adjacent tones in under 250 ms;
//! - the same tone must pass at two block ends in a row, its measured
//!   frequency moving by no more than [`Params::open_drift_hz`] between
//!   them (a gliding pitch moves; a tone does not).
//!
//! Once open, the tone holds while its share stays above [`Params::hold_share`]
//! and its frequency within [`Params::hold_df_hz`] (it need not be the strongest:
//! voice can briefly beat it); after that it closes when the hang time
//! has passed without it. A phase reversal of the open tone (the
//! "reverse burst" some transmitters send at the end to kill the squelch
//! tail) closes it at once and keeps that tone shut for 300 ms.

use crate::filter::{Biquad, Front, BUTTER4_Q};
use crate::tables::CTCSS_DHZ;
use core::f32::consts::PI;

const N: usize = CTCSS_DHZ.len();
/// Blocks in the window.
const W: usize = 4;
/// Top of the band after the decimation: a second 4th-order low-pass
/// here, so voice at 300 to 600 Hz (its first formant) does not count
/// against the tone.
pub const BAND_TOP_HZ: f32 = 280.0;
/// Block length.
pub const BLOCK_S: f32 = 0.040;
/// The detector's thresholds ([`Params::default`] is what the tests
/// measured; see docs/cloud/tone-sq.md).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Params {
    /// Share of the window's energy a tone needs to open.
    pub open_share: f32,
    /// Largest frequency error (window mean) when opening, Hz.
    pub open_df_hz: f32,
    /// Largest frequency error between any two neighbouring blocks when
    /// opening, Hz.
    pub open_pair_df_hz: f32,
    /// Largest change of the measured frequency from one block's end to
    /// the next while confirming, Hz.
    pub open_drift_hz: f32,
    /// Block ends in a row that must pass before opening.
    pub confirm: u32,
    /// Smallest tone amplitude that opens, as a fraction of full scale
    /// after the filters (0 = no limit). With a feed of known scale (the
    /// FM discriminator: 5 units a Hz on Open705) this stops weak in-band
    /// voice left by a transmitter's filter from opening: set it to
    /// about half the weakest tone deviation to be heard.
    pub min_amplitude: f32,
    /// Share that keeps an open tone open.
    pub hold_share: f32,
    /// Frequency error allowed while open, Hz.
    pub hold_df_hz: f32,
}

impl Default for Params {
    fn default() -> Self {
        Self {
            open_share: 0.5,
            open_df_hz: 1.0,
            open_pair_df_hz: 1.4,
            open_drift_hz: 0.5,
            confirm: 2,
            min_amplitude: 0.0,
            hold_share: 0.1,
            hold_df_hz: 1.5,
        }
    }
}
/// Default hang (time without the tone before closing).
pub const DEFAULT_HANG_MS: u32 = 250;
/// How long a reverse burst keeps its tone shut.
pub const REVERSE_LOCK_MS: u32 = 300;

/// Why the detector last closed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Close {
    /// The tone was missing for the hang time.
    Hang,
    /// The tone's phase reversed (reverse burst).
    ReverseBurst,
}

/// What the detector measured at the last block's end (for a display or
/// a test).
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Measure {
    /// Strongest tone's index.
    pub best: usize,
    /// Its share of the window's energy.
    pub share: f32,
    /// Its measured frequency error, Hz.
    pub df_hz: f32,
}

/// The detector.
#[derive(Clone, Debug)]
pub struct Ctcss {
    rate: u32,
    front: Front,
    hp: Biquad,
    lp: [Biquad; 2],
    fs: f32,
    bn: u32,
    k: u32,
    rot: [[f32; 2]; N],
    osc: [[f32; 2]; N],
    acc: [[f32; 2]; N],
    eacc: f32,
    ring: [[[f32; 2]; N]; W],
    ering: [f32; W],
    head: usize,
    filled: usize,
    cand: Option<usize>,
    cand_n: u32,
    cand_df: f32,
    params: Params,
    open: Option<usize>,
    miss_ms: u32,
    hang_ms: u32,
    lock: Option<(usize, u32)>,
    last_close: Option<Close>,
    measure: Measure,
    blocks: u32,
}

fn cmul_conj(a: [f32; 2], b: [f32; 2]) -> [f32; 2] {
    // a * conj(b)
    [a[0] * b[0] + a[1] * b[1], a[1] * b[0] - a[0] * b[1]]
}

impl Ctcss {
    /// Receive audio (or FM discriminator samples) at `rate` Hz, 8000 to
    /// 96000. `None` if the rate is refused.
    pub fn new(rate: u32) -> Option<Self> {
        let front = Front::new(rate)?;
        let fs = front.out_rate();
        let mut rot = [[0.0; 2]; N];
        for (r, &t) in rot.iter_mut().zip(CTCSS_DHZ.iter()) {
            let w = 2.0 * PI * (f32::from(t) / 10.0) / fs;
            *r = [libm::cosf(w), libm::sinf(w)];
        }
        let bn = libm::roundf(fs * BLOCK_S) as u32;
        Some(Self {
            rate,
            front,
            hp: Biquad::highpass(fs, 45.0, core::f32::consts::FRAC_1_SQRT_2),
            lp: [
                Biquad::lowpass(fs, BAND_TOP_HZ, BUTTER4_Q[0]),
                Biquad::lowpass(fs, BAND_TOP_HZ, BUTTER4_Q[1]),
            ],
            fs,
            bn,
            k: 0,
            rot,
            osc: [[1.0, 0.0]; N],
            acc: [[0.0; 2]; N],
            eacc: 0.0,
            ring: [[[0.0; 2]; N]; W],
            ering: [0.0; W],
            head: 0,
            filled: 0,
            cand: None,
            cand_n: 0,
            cand_df: 0.0,
            params: Params::default(),
            open: None,
            miss_ms: 0,
            hang_ms: DEFAULT_HANG_MS,
            lock: None,
            last_close: None,
            measure: Measure::default(),
            blocks: 0,
        })
    }

    /// Change the thresholds (the state is kept).
    pub fn set_params(&mut self, p: Params) {
        self.params = p;
    }

    /// The thresholds in use.
    pub fn params(&self) -> Params {
        self.params
    }

    /// Hang time in ms (0 to 5000; larger values are cut to 5000).
    pub fn set_hang_ms(&mut self, ms: u32) {
        self.hang_ms = ms.min(5000);
    }

    /// Index into [`CTCSS_DHZ`] of the tone now detected, if any.
    pub fn tone(&self) -> Option<usize> {
        self.open
    }

    /// Why it last closed.
    pub fn last_close(&self) -> Option<Close> {
        self.last_close
    }

    /// The last block's measurement.
    pub fn measure(&self) -> Measure {
        self.measure
    }

    /// Blocks processed since the start (40 ms each).
    pub fn blocks(&self) -> u32 {
        self.blocks
    }

    /// Forget everything (the channel changed); the hang time is kept.
    pub fn reset(&mut self) {
        if let Some(mut n) = Self::new(self.rate) {
            n.hang_ms = self.hang_ms;
            n.params = self.params;
            *self = n;
        }
    }

    /// Samples in (signed 16-bit).
    pub fn push(&mut self, x: &[i16]) {
        for &s in x {
            if let Some(y) = self.front.push(s) {
                let h = self.hp.run(y);
                let l0 = self.lp[0].run(h);
                let l = self.lp[1].run(l0);
                self.low(l);
            }
        }
    }

    fn low(&mut self, y: f32) {
        for ((a, o), r) in self
            .acc
            .iter_mut()
            .zip(self.osc.iter_mut())
            .zip(self.rot.iter())
        {
            a[0] += y * o[0];
            a[1] -= y * o[1];
            let c = o[0] * r[0] - o[1] * r[1];
            let s = o[0] * r[1] + o[1] * r[0];
            *o = [c, s];
        }
        self.eacc += y * y;
        self.k += 1;
        if self.k >= self.bn {
            self.k = 0;
            self.block();
        }
    }

    fn block(&mut self) {
        // Keep the oscillators on the unit circle.
        for o in self.osc.iter_mut() {
            let m = libm::sqrtf(o[0] * o[0] + o[1] * o[1]);
            if m > 0.0 {
                o[0] /= m;
                o[1] /= m;
            } else {
                *o = [1.0, 0.0];
            }
        }
        self.ring[self.head] = self.acc;
        self.ering[self.head] = self.eacc;
        self.acc = [[0.0; 2]; N];
        self.eacc = 0.0;
        self.head = (self.head + 1) % W;
        if self.filled < W {
            self.filled += 1;
        }
        self.blocks = self.blocks.wrapping_add(1);
        let block_ms = (BLOCK_S * 1000.0) as u32;
        if let Some((t, left)) = self.lock {
            self.lock = if left > block_ms {
                Some((t, left - block_ms))
            } else {
                None
            };
        }
        if self.filled < 2 {
            return;
        }
        self.decide(block_ms);
    }

    /// Blocks of the window oldest first: indexes into `ring`.
    fn order(&self) -> ([usize; W], usize) {
        let mut idx = [0usize; W];
        let n = self.filled;
        for (i, v) in idx.iter_mut().take(n).enumerate() {
            *v = (self.head + W - n + i) % W;
        }
        (idx, n)
    }

    /// Share of the window's energy, mean frequency error and the largest
    /// frequency error between any two neighbouring blocks, of tone `t`.
    fn tone_stats(&self, t: usize) -> (f32, f32, f32) {
        let (idx, n) = self.order();
        let mut x = [0.0f32; 2];
        let mut e = 0.0f32;
        let mut q = [0.0f32; 2];
        let mut worst = 0.0f32;
        let tb = self.bn as f32 / self.fs;
        let to_hz = 1.0 / (2.0 * PI * tb);
        let mut prev: Option<[f32; 2]> = None;
        for &i in idx.iter().take(n) {
            let b = self.ring[i][t];
            x[0] += b[0];
            x[1] += b[1];
            e += self.ering[i];
            if let Some(p) = prev {
                let c = cmul_conj(b, p);
                q[0] += c[0];
                q[1] += c[1];
                worst = worst.max(libm::fabsf(libm::atan2f(c[1], c[0]) * to_hz));
            }
            prev = Some(b);
        }
        let nw = (n as u32 * self.bn) as f32;
        let p = x[0] * x[0] + x[1] * x[1];
        let share = if e > 1e-20 { p / (0.5 * nw * e) } else { 0.0 };
        let df = libm::atan2f(q[1], q[0]) * to_hz;
        (share, df, worst)
    }

    fn decide(&mut self, block_ms: u32) {
        let (idx, n) = self.order();
        let mut best = 0usize;
        let mut best_p = -1.0f32;
        for t in 0..N {
            let mut x = [0.0f32; 2];
            for &i in idx.iter().take(n) {
                x[0] += self.ring[i][t][0];
                x[1] += self.ring[i][t][1];
            }
            let p = x[0] * x[0] + x[1] * x[1];
            if p > best_p {
                best_p = p;
                best = t;
            }
        }
        let (share, df, worst) = self.tone_stats(best);
        self.measure = Measure {
            best,
            share,
            df_hz: df,
        };
        let locked = matches!(self.lock, Some((t, _)) if t == best);
        let pr = self.params;
        let nw = (self.filled as u32 * self.bn) as f32;
        let amp = libm::sqrtf(best_p.max(0.0)) * 2.0 / nw;
        let present = share >= pr.open_share
            && amp >= pr.min_amplitude
            && libm::fabsf(df) <= pr.open_df_hz
            && worst <= pr.open_pair_df_hz
            && !locked;

        if let Some(t) = self.open {
            if self.reversed(t) {
                self.open = None;
                self.cand = None;
                self.last_close = Some(Close::ReverseBurst);
                self.lock = Some((t, REVERSE_LOCK_MS));
                return;
            }
            let (s, d, _) = self.tone_stats(t);
            if s >= pr.hold_share && libm::fabsf(d) <= pr.hold_df_hz {
                self.miss_ms = 0;
            } else {
                self.miss_ms += block_ms;
                if self.miss_ms > self.hang_ms {
                    self.open = None;
                    self.cand = None;
                    self.last_close = Some(Close::Hang);
                }
            }
            return;
        }
        if present {
            if self.cand == Some(best) && libm::fabsf(df - self.cand_df) <= pr.open_drift_hz {
                self.cand_n += 1;
            } else {
                self.cand = Some(best);
                self.cand_n = 1;
            }
            self.cand_df = df;
            if self.cand_n >= pr.confirm {
                self.open = Some(best);
                self.miss_ms = 0;
            }
        } else {
            self.cand = None;
            self.cand_n = 0;
        }
    }

    /// Whether tone `t`'s newest block (the tone at least half of its
    /// energy) is turned more than about 143 degrees from
    /// the one before (or the one before that, when the turn fell in the
    /// middle block and nearly cancelled it).
    fn reversed(&self, t: usize) -> bool {
        let (idx, n) = self.order();
        if n < 3 {
            return false;
        }
        let k0 = idx[n - 1];
        let k1 = idx[n - 2];
        let k2 = idx[n - 3];
        let strong = |i: usize| {
            let b = self.ring[i][t];
            let p = b[0] * b[0] + b[1] * b[1];
            let e = self.ering[i];
            e > 1e-20 && p / (0.5 * self.bn as f32 * e) >= 0.5
        };
        let opposed = |a: usize, b: usize| {
            let x = self.ring[a][t];
            let y = self.ring[b][t];
            let c = cmul_conj(x, y);
            let m = libm::sqrtf((x[0] * x[0] + x[1] * x[1]) * (y[0] * y[0] + y[1] * y[1]));
            m > 0.0 && c[0] < -0.8 * m
        };
        (strong(k0) && strong(k1) && opposed(k0, k1))
            || (strong(k0) && strong(k2) && !strong(k1) && opposed(k0, k2))
    }
}
