//! DCS (digital-coded squelch) detector.
//!
//! The transmitter sends one 23-bit Golay codeword over and over at
//! 134.4 bit/s, NRZ, bit 0 first: the 9 code bits (the three octal
//! digits, least significant bit first), the fixed bits 0 0 1 (so data
//! bits 9..11 read 100), then the 11 check bits. An inverted code is the
//! same stream with every bit flipped.
//!
//! Receive: the front end's 300 Hz low-pass and ~2 kHz rate; a slicer
//! whose level sits half-way between the averages of the samples above
//! and below it (so it follows the discriminator's DC); a bit clock
//! pulled toward each level change; each bit integrated over its length.
//! Every new bit makes a new 23-bit window, which is put right to the
//! nearest codeword (up to three wrong bits). Over a steady DCS stream
//! each window's codeword is the last one turned by one bit, so a run of
//! such consistent windows is the evidence:
//!
//! - opening needs [`OPEN_RUN`] consistent windows in a row, each needing
//!   at most two corrections (random bits make runs where most windows
//!   need three, the most a perfect code ever needs);
//! - once open, any consistent window holds it (up to three wrong bits in
//!   every 23, all Golay can put right);
//! - the code is read from the run's codeword: whichever turn of it (or of
//!   its complement, for an inverted code) carries the 100 marker.
//!
//! Some codes are the same stream as others (023 is 047 inverted, and
//! also turns into 375 and 707): with a target set, the detector opens
//! when the target is among them; searching, it reports the first
//! standard code, normal polarity first ([`aliases`] lists them all).
//!
//! It closes when consistency has been lost for the hang time, or at
//! once on the turn-off code: a 134.4 Hz square wave (alternate bits at
//! 268.8 bit/s) for about 180 ms, measured with a Goertzel filter. NRZ
//! data at 134.4 bit/s has a null at 134.4 Hz, so the codes themselves
//! do not trip it.

use crate::filter::Front;
use crate::golay::{self, MASK};
use crate::tables::{dcs_is_standard, DCS_CODES};
use core::f32::consts::PI;

/// Bit rate.
pub const BAUD: f32 = 134.4;
/// Consistent windows (needing at most two corrections) to open.
pub const OPEN_RUN: u32 = 23;
/// Consistent windows to pick up again during the hang.
pub const RESUME_RUN: u32 = 4;
/// Default hang.
pub const DEFAULT_HANG_MS: u32 = 250;
/// Turn-off code frequency.
pub const TURN_OFF_HZ: f32 = 134.4;
/// Turn-off code length sent by [`crate::encode::DcsTx`].
pub const TURN_OFF_MS: u32 = 180;

/// A DCS code: 9-bit value (three octal digits) and polarity.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Code {
    /// `0o023` for DCS 023.
    pub code: u16,
    /// Inverted ("I", "R" or "reverse" on radios).
    pub inverted: bool,
}

/// Why the detector last closed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Close {
    /// Consistency lost for the hang time.
    Hang,
    /// The turn-off code.
    TurnOff,
}

/// The 23-bit stream for a code (bit 0 sent first).
pub fn codeword(c: Code) -> u32 {
    let w = golay::encode(0x800 | u32::from(c.code & 0x1FF));
    if c.inverted {
        !w & MASK
    } else {
        w
    }
}

/// Every code (9-bit, either polarity) whose stream is a turn of codeword
/// `cw`'s, standard or not; at most `out.len()` are written. Returns how
/// many were found.
pub fn class(cw: u32, out: &mut [Code]) -> usize {
    let mut n = 0;
    for r in 0..23 {
        let x = golay::rotate(cw, r);
        for (v, inv) in [(x, false), (!x & MASK, true)] {
            if (v >> 9) & 7 == 0b100 {
                let c = Code {
                    code: (v & 0x1FF) as u16,
                    inverted: inv,
                };
                let have = out.iter().take(n).any(|o| *o == c);
                if !have {
                    if let Some(slot) = out.get_mut(n) {
                        *slot = c;
                        n += 1;
                    }
                }
            }
        }
    }
    n
}

/// Every code that is the same stream as `c` (including `c`), as
/// [`class`].
pub fn aliases(c: Code, out: &mut [Code]) -> usize {
    class(codeword(c), out)
}

/// The detector.
#[derive(Clone, Debug)]
pub struct Dcs {
    rate: u32,
    front: Front,
    fs: f32,
    // slicer
    m1: f32,
    m0: f32,
    started: bool,
    prev_side: bool,
    // bit clock
    ph: f32,
    step: f32,
    integ: f32,
    // words
    w: u32,
    nbits: u32,
    prev_c: u32,
    run: u32,
    good: u32,
    // state
    target: Option<Code>,
    open: Option<Code>,
    miss_bits: u32,
    hang_ms: u32,
    last_close: Option<Close>,
    lockout: u32,
    // turn-off detector
    to_rot: [f32; 2],
    to_osc: [f32; 2],
    to_acc: [f32; 2],
    to_e: f32,
    to_n: u32,
    to_bn: u32,
    to_hits: u32,
    bits: u32,
}

impl Dcs {
    /// Receive audio or FM discriminator samples at `rate` Hz (8000 to
    /// 96000). `None` if refused. Searches all standard codes until
    /// [`Dcs::set_target`].
    pub fn new(rate: u32) -> Option<Self> {
        let front = Front::new(rate)?;
        let fs = front.out_rate();
        let w = 2.0 * PI * TURN_OFF_HZ / fs;
        Some(Self {
            rate,
            front,
            fs,
            m1: 0.0,
            m0: 0.0,
            started: false,
            prev_side: false,
            ph: 0.0,
            step: BAUD / fs,
            integ: 0.0,
            w: 0,
            nbits: 0,
            prev_c: 0,
            run: 0,
            good: 0,
            target: None,
            open: None,
            miss_bits: 0,
            hang_ms: DEFAULT_HANG_MS,
            last_close: None,
            lockout: 0,
            to_rot: [libm::cosf(w), libm::sinf(w)],
            to_osc: [1.0, 0.0],
            to_acc: [0.0; 2],
            to_e: 0.0,
            to_n: 0,
            to_bn: libm::roundf(fs * 0.045) as u32,
            to_hits: 0,
            bits: 0,
        })
    }

    /// Open only for this code (any 9-bit code, standard or not), or
    /// `None` to search the standard codes.
    pub fn set_target(&mut self, t: Option<Code>) {
        self.target = t.map(|c| Code {
            code: c.code & 0x1FF,
            inverted: c.inverted,
        });
        self.open = None;
        self.run = 0;
        self.good = 0;
    }

    /// Hang time in ms (cut to 5000).
    pub fn set_hang_ms(&mut self, ms: u32) {
        self.hang_ms = ms.min(5000);
    }

    /// Forget everything but the target and hang (the channel changed).
    pub fn reset(&mut self) {
        if let Some(mut n) = Self::new(self.rate) {
            n.target = self.target;
            n.hang_ms = self.hang_ms;
            *self = n;
        }
    }

    /// The code now detected.
    pub fn code(&self) -> Option<Code> {
        self.open
    }

    /// Why it last closed.
    pub fn last_close(&self) -> Option<Close> {
        self.last_close
    }

    /// Bits decided since the start.
    pub fn bits(&self) -> u32 {
        self.bits
    }

    /// Samples in (signed 16-bit).
    pub fn push(&mut self, x: &[i16]) {
        for &s in x {
            if let Some(y) = self.front.push(s) {
                self.low(y);
            }
        }
    }

    fn low(&mut self, y: f32) {
        if !self.started {
            self.m1 = y;
            self.m0 = y;
            self.started = true;
        }
        let thr = 0.5 * (self.m1 + self.m0);
        let a = 1.0 / (0.05 * self.fs);
        let side = y > thr;
        if side {
            self.m1 += a * (y - self.m1);
        } else {
            self.m0 += a * (y - self.m0);
        }
        let v = y - thr;
        self.turn_off(v);
        // Bit clock: a level change should fall on a bit boundary (ph 0).
        if side != self.prev_side {
            let err = if self.ph > 0.5 {
                self.ph - 1.0
            } else {
                self.ph
            };
            self.ph -= 0.12 * err;
        }
        self.prev_side = side;
        self.integ += v;
        self.ph += self.step;
        if self.ph >= 1.0 {
            self.ph -= 1.0;
            let b = self.integ > 0.0;
            self.integ = 0.0;
            self.bit(b);
        } else if self.ph < 0.0 {
            self.ph += 1.0;
        }
    }

    fn turn_off(&mut self, v: f32) {
        let o = self.to_osc;
        self.to_acc[0] += v * o[0];
        self.to_acc[1] -= v * o[1];
        self.to_e += v * v;
        let r = self.to_rot;
        self.to_osc = [o[0] * r[0] - o[1] * r[1], o[0] * r[1] + o[1] * r[0]];
        self.to_n += 1;
        if self.to_n < self.to_bn {
            return;
        }
        let m = libm::sqrtf(self.to_osc[0] * self.to_osc[0] + self.to_osc[1] * self.to_osc[1]);
        if m > 0.0 {
            self.to_osc = [self.to_osc[0] / m, self.to_osc[1] / m];
        } else {
            self.to_osc = [1.0, 0.0];
        }
        let p = self.to_acc[0] * self.to_acc[0] + self.to_acc[1] * self.to_acc[1];
        let share = if self.to_e > 1e-20 {
            p / (0.5 * self.to_n as f32 * self.to_e)
        } else {
            0.0
        };
        self.to_acc = [0.0; 2];
        self.to_e = 0.0;
        self.to_n = 0;
        if share >= 0.6 {
            self.to_hits += 1;
        } else {
            self.to_hits = 0;
        }
        if self.to_hits >= 2 && self.open.is_some() {
            self.open = None;
            self.last_close = Some(Close::TurnOff);
            self.run = 0;
            self.good = 0;
            // Stay shut for about a word after the turn-off.
            self.lockout = 23;
        }
    }

    fn pick(&self, cw: u32) -> Option<Code> {
        let mut cl = [Code {
            code: 0,
            inverted: false,
        }; 8];
        let n = class(cw, &mut cl);
        let cl = cl.get(..n).unwrap_or(&[]);
        match self.target {
            Some(t) => cl.iter().copied().find(|c| *c == t),
            None => {
                let mut best: Option<Code> = None;
                for c in cl.iter().copied().filter(|c| dcs_is_standard(c.code)) {
                    let better = match best {
                        None => true,
                        Some(b) => (c.inverted, c.code) < (b.inverted, b.code),
                    };
                    if better {
                        best = Some(c);
                    }
                }
                best
            }
        }
    }

    fn bit(&mut self, b: bool) {
        self.bits = self.bits.wrapping_add(1);
        self.w = (self.w >> 1) | (u32::from(b) << 22);
        if self.nbits < 23 {
            self.nbits += 1;
            if self.nbits < 23 {
                return;
            }
        }
        if self.lockout > 0 {
            self.lockout -= 1;
        }
        let (c, e) = golay::correct(self.w);
        let consistent = c == golay::rotate(self.prev_c, 1);
        self.prev_c = c;
        if consistent {
            self.run = self.run.saturating_add(1);
            self.good = if e <= 2 {
                self.good.saturating_add(1)
            } else {
                0
            };
        } else {
            self.run = 0;
            self.good = 0;
        }
        let hang_bits = (self.hang_ms as f32 * BAUD / 1000.0) as u32;
        match self.open {
            Some(o) => {
                if consistent && self.miss_bits == 0 {
                    return;
                }
                if consistent && self.run >= RESUME_RUN && self.pick(c) == Some(o) {
                    self.miss_bits = 0;
                    return;
                }
                self.miss_bits += 1;
                if self.miss_bits > hang_bits {
                    self.open = None;
                    self.last_close = Some(Close::Hang);
                    self.miss_bits = 0;
                }
            }
            None => {
                if self.lockout == 0 && self.good >= OPEN_RUN {
                    if let Some(code) = self.pick(c) {
                        self.open = Some(code);
                        self.miss_bits = 0;
                    }
                }
            }
        }
    }
}

/// All 104 standard codes, normal then inverted (208).
pub fn all_standard() -> impl Iterator<Item = Code> {
    [false, true].into_iter().flat_map(|inv| {
        DCS_CODES.iter().map(move |&code| Code {
            code,
            inverted: inv,
        })
    })
}
