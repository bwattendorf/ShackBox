//! H-DQPSK from the radio's FM discriminator.
//!
//! The Phase 2 outbound signal is H-DQPSK, a pi/4-DQPSK. A frequency
//! discriminator differentiates its phase, so each 2-bit symbol appears as
//! one of four frequency levels: the phase steps +45, +135, -45, -135 deg
//! over one 6000 Hz symbol are +750, +2250, -750, -2250 Hz (TIA-102.BBAC /
//! the Viavi "Understanding and Testing P25 Phase 2 TDMA" note). So, like
//! C4FM in Phase 1, it is a 4-level signal the existing discriminator feed
//! can slice; the differential detection is done for free by the
//! discriminator. The dibit mapping is 00 -> +750, 01 -> +2250, 10 -> -750,
//! 11 -> -2250.
//!
//! The inbound (mobile) signal is H-CPM, a partial-response continuous-phase
//! modulation that the discriminator shows as seven levels with memory; a
//! follower listens to the outbound, so **H-CPM is not implemented here**
//! (it needs a CPM sequence detector). See `docs/cloud/p25-phase2.md`.
//!
//! The discriminator feed is 24 kHz at 5 units a Hz, as ShackBox's other FM
//! modes take it, so there are exactly 4 samples per 6000-baud symbol.

use crate::fec;

/// Samples per symbol on the 24 kHz discriminator feed.
pub const SPS: f32 = 4.0;
/// Inner frequency level in discriminator units (+/-750 Hz * 5).
pub const INNER_UNITS: f32 = 3750.0;
/// Outer frequency level in discriminator units (+/-2250 Hz * 5).
pub const OUTER_UNITS: f32 = 11250.0;

/// Discriminator polarity.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Polarity {
    /// +frequency reads positive.
    Normal,
    /// +frequency reads negative.
    Inverted,
}

/// Map a 4-level slice (level in {-3,-1,1,3}) to a dibit. +1 -> 00, +3 -> 01,
/// -1 -> 10, -3 -> 11.
pub fn level_to_dibit(level: i8) -> u8 {
    match level {
        1 => 0b00,
        3 => 0b01,
        -1 => 0b10,
        _ => 0b11, // -3
    }
}

/// Map a dibit to its 4-level symbol (the inverse of [`level_to_dibit`]).
pub fn dibit_to_level(d: u8) -> i8 {
    match d & 3 {
        0b00 => 1,
        0b01 => 3,
        0b10 => -1,
        _ => -3,
    }
}

/// Slice a value normalised so the outer level is +/-3 into {-3,-1,1,3}.
fn slice(v: f32) -> i8 {
    if v >= 2.0 {
        3
    } else if v >= 0.0 {
        1
    } else if v > -2.0 {
        -1
    } else {
        -3
    }
}

/// The dibit demodulator: feed discriminator samples, get dibits.
pub struct Demod {
    polarity: Polarity,
    // one-symbol box integrator (4 taps)
    box_buf: [i32; 4],
    box_i: usize,
    box_sum: i32,
    // filtered sample ring
    ring: [f32; 32],
    n: u32,
    // timing (in filtered samples)
    t_int: u32,
    t_frac: f32,
    per: f32,
    prev_sym: f32,
    // tracked outer level
    outer: f32,
}

impl Default for Demod {
    fn default() -> Self {
        Self::new(Polarity::Normal)
    }
}

const KP: f32 = 0.04;
const KI: f32 = 0.0004;
const RING: usize = 32;

impl Demod {
    /// A demodulator with a fixed polarity (the aligner/ISCH can resolve it
    /// on a radio; the default is Normal).
    pub const fn new(polarity: Polarity) -> Self {
        Demod {
            polarity,
            box_buf: [0; 4],
            box_i: 0,
            box_sum: 0,
            ring: [0.0; RING],
            n: 0,
            t_int: 2,
            t_frac: 0.0,
            per: SPS,
            prev_sym: 0.0,
            outer: OUTER_UNITS,
        }
    }

    fn at(&self, i: u32) -> f32 {
        self.ring[(i as usize) % RING]
    }

    fn at_frac(&self, i: u32, f: f32) -> f32 {
        let w = libm::floorf(f);
        let i = i.wrapping_add_signed(w as i32);
        let f = f - w;
        self.at(i) * (1.0 - f) + self.at(i.wrapping_add(1)) * f
    }

    /// Feed one discriminator sample; returns a dibit when a symbol strobes.
    pub fn push(&mut self, x: i16) -> Option<u8> {
        // Light 2-tap smoothing for noise; the raised-cosine symbol centres
        // are sampled by the timing loop below.
        let old = self.box_buf[self.box_i];
        self.box_buf[self.box_i] = i32::from(x);
        self.box_i = (self.box_i + 1) % 2;
        self.box_sum += i32::from(x) - old;
        let y = self.box_sum as f32 / 2.0;
        self.ring[(self.n as usize) % RING] = y;
        self.n = self.n.wrapping_add(1);
        let newest = self.n.wrapping_sub(1);
        if self.n < 8 {
            return None;
        }
        // is a strobe (t+1) available?
        let ahead = newest.wrapping_sub(self.t_int.wrapping_add(1));
        if ahead >= 0x8000_0000 {
            return None;
        }
        if ahead > 8 {
            self.t_int = newest.wrapping_sub(1);
            self.t_frac = 0.0;
        }
        let sym = self.at_frac(self.t_int, self.t_frac);
        let mid = self.at_frac(self.t_int, self.t_frac - self.per / 2.0);
        // Gardner timing on symmetric transitions only.
        let sgn = if self.polarity == Polarity::Inverted {
            -1.0
        } else {
            1.0
        };
        let o = self.outer.max(100.0);
        let lp = slice(self.prev_sym / o * 3.0 * sgn);
        let lc = slice(sym / o * 3.0 * sgn);
        let e = if lp == -lc {
            ((sym - self.prev_sym) * mid / (o * o)).clamp(-1.0, 1.0)
        } else {
            0.0
        };
        self.prev_sym = sym;
        self.per = (self.per - KI * e).clamp(3.9, 4.1);
        let mut nf = self.t_frac + self.per - KP * e;
        let whole = libm::floorf(nf);
        nf -= whole;
        self.t_int = self.t_int.wrapping_add(whole as u32);
        self.t_frac = nf;
        // level tracking toward the measured outer magnitude.
        let mag = libm::fabsf(sym);
        if mag > o * 0.5 {
            self.outer += (mag - self.outer) * 0.02;
        }
        let level = slice(sym / self.outer * 3.0 * sgn);
        Some(level_to_dibit(level))
    }

    /// Set the polarity.
    pub fn set_polarity(&mut self, p: Polarity) {
        self.polarity = p;
    }
}

/// Correlate the two S-ISCH sync patterns against a 0/1 bit stream to find
/// superframe/burst alignment. The ISCH field (40 bits) straddles each burst
/// boundary (the previous burst's last 10 symbols plus this burst's first
/// 10), so it is contiguous in the symbol stream; an S-ISCH match at bit
/// offset `k` means the following burst (one of 2,3,6,7,10,11) begins
/// 20 bits (10 symbols) after `k`.
pub struct SyncSearch;

impl SyncSearch {
    /// Scan `bits` for the nearest S-ISCH sync within [`fec::ISCH_RADIUS`]
    /// bit errors. Returns (bit offset, which pattern, errors) of the first
    /// match, or `None`.
    pub fn find(bits: &[u8]) -> Option<(usize, u8, u32)> {
        if bits.len() < fec::ISCH_BITS {
            return None;
        }
        for start in 0..=(bits.len() - fec::ISCH_BITS) {
            let mut word = 0u64;
            for &b in &bits[start..start + fec::ISCH_BITS] {
                word = (word << 1) | u64::from(b & 1);
            }
            for which in 0..2u8 {
                let d = (word ^ fec::isch_sync(which)).count_ones();
                if d <= fec::ISCH_RADIUS {
                    return Some((start, which, d));
                }
            }
        }
        None
    }
}
