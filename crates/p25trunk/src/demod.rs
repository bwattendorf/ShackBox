//! C4FM receive from the radio's FM discriminator (24 kHz, 5 units a Hz,
//! as ShackBox's other FM modes take it): a one-symbol integrate filter
//! (the receive half of C4FM's shaping), a frame sync search on every
//! sample (so it does not wait for the symbol clock to settle), the
//! sync's own fit for the levels, the frequency offset and the symbol
//! timing to a quarter sample, then a Gardner symbol clock (on symmetric
//! transitions only) through the frame, and the NID (BCH) and, for
//! trunking frames, up to three TSBKs (soft trellis decode, CRC).
//! Status symbols (every 36th dibit from the start of the sync) are
//! dropped. Voice frames are only reported by their NID: the firmware's
//! own P25 voice decoder handles those.

use crate::{bch, crc, trellis};

/// Frame sync, 24 dibits (0x5575F5FF77FF): true = +3, false = -3.
const FS: u64 = 0x5575_F5FF_77FF;

/// Data unit IDs.
pub mod duid {
    /// Header data unit.
    pub const HDU: u8 = 0x0;
    /// Terminator without link control.
    pub const TDU: u8 = 0x3;
    /// Logical link data unit 1 (voice).
    pub const LDU1: u8 = 0x5;
    /// Trunking signalling data unit.
    pub const TSDU: u8 = 0x7;
    /// Logical link data unit 2 (voice).
    pub const LDU2: u8 = 0xA;
    /// Packet data unit.
    pub const PDU: u8 = 0xC;
    /// Terminator with link control.
    pub const TDULC: u8 = 0xF;
}

/// Polarity of the discriminator.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Polarity {
    /// Try both (the sync tells which).
    Auto,
    /// +1800 Hz reads positive.
    Normal,
    /// +1800 Hz reads negative.
    Inverted,
}

/// What the receiver found.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Frame {
    /// A network ID was decoded.
    Nid {
        /// Network access code (12 bits).
        nac: u16,
        /// Data unit ID.
        duid: u8,
        /// Bits corrected by the BCH code.
        corrected: u8,
        /// The sync was found inverted.
        inverted: bool,
    },
    /// A sync was found but its NID could not be decoded.
    NidFail,
    /// A TSBK, with its CRC result.
    Tsbk {
        /// The 12 bytes (opcode, MFID, arguments, CRC).
        bytes: [u8; 12],
        /// CRC right.
        ok: bool,
        /// Dibits the trellis corrected.
        corrected: u8,
    },
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Parse {
    Search,
    Nid,
    Tsbk,
}

/// Timing loop gains (proportional, integral), per symbol.
const KP: f32 = 0.05;
const KI: f32 = 0.0005;

/// Filtered samples kept (the sync spans 116).
const RING: usize = 256;

/// Sync fit limits: sign errors, and squared error relative to the level.
const SYNC_WRONG: u32 = 2;
const SYNC_REL: f32 = 0.25;
/// Smallest outer level accepted (units): about 300 Hz.
const SYNC_MIN: f32 = 1500.0;

/// A sync fit: relative error, centre, outer level, inverted.
#[derive(Clone, Copy)]
struct Fit {
    rel: f32,
    center: f32,
    outer: f32,
    inverted: bool,
}

/// The receiver.
pub struct Receiver {
    polarity: Polarity,
    // integrate filter
    box_buf: [i32; 5],
    box_i: usize,
    box_sum: i32,
    // filtered samples
    ring: [f32; RING],
    n: u32,
    // timing
    t_int: u32,
    t_frac: f32,
    per: f32,
    prev_sym: f32,
    // sync candidate: fit and the sample of its last symbol
    cand: Option<(Fit, u32)>,
    // frame
    parse: Parse,
    pos: u32,
    center: f32,
    outer: f32,
    sign: f32,
    inverted: bool,
    nid_bits: u64,
    nid_n: u32,
    blk: [f32; trellis::CODED],
    blk_n: usize,
    blk_count: u8,
    blk_failed: bool,
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

fn fabs(x: f32) -> f32 {
    libm::fabsf(x)
}

/// True when sync symbol `k` (0 = first sent) is +3.
fn fs_plus(k: usize) -> bool {
    (FS >> (2 * (23 - k))) & 2 == 0
}

impl Receiver {
    /// A receiver in its start state (automatic polarity).
    pub const fn new() -> Self {
        Self {
            polarity: Polarity::Auto,
            box_buf: [0; 5],
            box_i: 0,
            box_sum: 0,
            ring: [0.0; RING],
            n: 0,
            t_int: 2,
            t_frac: 0.0,
            per: 5.0,
            prev_sym: 0.0,
            cand: None,
            parse: Parse::Search,
            pos: 0,
            center: 0.0,
            outer: 9000.0,
            sign: 1.0,
            inverted: false,
            nid_bits: 0,
            nid_n: 0,
            blk: [0.0; trellis::CODED],
            blk_n: 0,
            blk_count: 0,
            blk_failed: false,
        }
    }

    /// Back to the start state (after a retune), keeping the polarity.
    pub fn reset(&mut self) {
        let p = self.polarity;
        *self = Self::new();
        self.polarity = p;
    }

    /// Set the polarity rule.
    pub fn set_polarity(&mut self, p: Polarity) {
        self.polarity = p;
    }

    fn at(&self, i: u32) -> f32 {
        self.ring.get((i as usize) % RING).copied().unwrap_or(0.0)
    }

    /// Linear interpolation at sample `i` plus `f` (any real `f`).
    fn at_frac(&self, i: u32, f: f32) -> f32 {
        let w = libm::floorf(f);
        let i = i.wrapping_add_signed(w as i32);
        let f = f - w;
        self.at(i) * (1.0 - f) + self.at(i.wrapping_add(1)) * f
    }

    /// Fit the sync pattern to symbols at `end - 5 * (23 - k) + d`.
    fn fit(&self, end: u32, d: f32) -> Option<Fit> {
        let val = |k: usize| self.at_frac(end.wrapping_sub(5 * (23 - k as u32)), d);
        let mut sp = 0.0f32;
        let mut sn = 0.0f32;
        for k in 0..24usize {
            if fs_plus(k) {
                sp += val(k);
            } else {
                sn += val(k);
            }
        }
        // 11 symbols at +3, 13 at -3
        let mp = sp / 11.0;
        let mn = sn / 13.0;
        let spread = mp - mn;
        let inverted = spread < 0.0;
        match (self.polarity, inverted) {
            (Polarity::Normal, true) | (Polarity::Inverted, false) => return None,
            _ => {}
        }
        let half = fabs(spread) / 2.0;
        if half < SYNC_MIN {
            return None;
        }
        let center = (mp + mn) / 2.0;
        let mut wrong = 0u32;
        let mut err = 0.0f32;
        for k in 0..24usize {
            let want = if fs_plus(k) != inverted { half } else { -half };
            let v = val(k) - center;
            if (v > 0.0) != (want > 0.0) {
                wrong += 1;
            }
            err += (v - want) * (v - want);
        }
        let rel = err / (24.0 * half * half);
        (wrong <= SYNC_WRONG && rel < SYNC_REL).then_some(Fit {
            rel,
            center,
            outer: half,
            inverted,
        })
    }

    /// Feed one discriminator sample (24 kHz). Returns a frame event when
    /// one completes on this sample.
    pub fn push(&mut self, x: i16) -> Option<Frame> {
        // one-symbol integrate filter
        let old = self.box_buf.get(self.box_i).copied().unwrap_or(0);
        if let Some(b) = self.box_buf.get_mut(self.box_i) {
            *b = i32::from(x);
        }
        self.box_i = (self.box_i + 1) % 5;
        self.box_sum += i32::from(x) - old;
        let y = self.box_sum as f32 / 5.0;
        if let Some(r) = self.ring.get_mut((self.n as usize) % RING) {
            *r = y;
        }
        self.n = self.n.wrapping_add(1);
        let newest = self.n.wrapping_sub(1);
        if self.n < 130 {
            return None;
        }
        // sync search on every sample: keep the best fit of a run of
        // matching samples, take it two samples after the run peaks
        let here = self.fit(newest, 0.0);
        match (here, self.cand) {
            (Some(h), Some((c, _))) if h.rel < c.rel => self.cand = Some((h, newest)),
            (Some(h), None) => self.cand = Some((h, newest)),
            _ => {}
        }
        if let Some((_, at)) = self.cand {
            if newest.wrapping_sub(at) >= 2 {
                self.cand = None;
                self.take_sync(at);
                return None;
            }
        }
        // a strobe is due when t + 1 is a sample we have
        let ahead = newest.wrapping_sub(self.t_int.wrapping_add(1));
        if ahead >= 0x8000_0000 {
            return None;
        }
        if ahead > 8 {
            // fell behind (should not happen): skip forward
            self.t_int = newest.wrapping_sub(1);
            self.t_frac = 0.0;
        }
        let sym = self.at_frac(self.t_int, self.t_frac);
        let mid = self.at_frac(self.t_int, self.t_frac - self.per / 2.0);
        // Gardner timing error, used only on symmetric transitions (+3 to
        // -3, +1 to -1 and back), whose midpoint is the centre when the
        // timing is right; the others only add pattern noise at this
        // roll-off. Normalised by the level.
        let c = self.center;
        let o = self.outer.max(100.0);
        let lp = trellis::level(trellis::slice((self.prev_sym - c) / o * 3.0));
        let lc = trellis::level(trellis::slice((sym - c) / o * 3.0));
        let e = if lp == -lc && self.parse != Parse::Search {
            ((sym - self.prev_sym) * (mid - c) / (o * o)).clamp(-1.0, 1.0)
        } else {
            0.0
        };
        self.prev_sym = sym;
        self.per = (self.per - KI * e).clamp(4.9, 5.1);
        let mut nf = self.t_frac + self.per - KP * e;
        let whole = libm::floorf(nf);
        nf -= whole;
        self.t_int = self.t_int.wrapping_add(whole as u32);
        self.t_frac = nf;
        self.symbol(sym)
    }

    /// A sync ended at sample `at`: refine its timing to a quarter sample,
    /// take the levels from it and start reading the frame.
    fn take_sync(&mut self, at: u32) {
        let mut best: Option<(Fit, f32)> = None;
        for q in -4i32..=4 {
            let d = q as f32 / 4.0;
            if let Some(f) = self.fit(at, d) {
                if best.map(|b| f.rel < b.0.rel).unwrap_or(true) {
                    best = Some((f, d));
                }
            }
        }
        let Some((f, d)) = best else { return };
        // next strobe: one symbol after the sync's last
        let next = d + self.per;
        let w = libm::floorf(next);
        self.t_int = at.wrapping_add_signed(w as i32);
        self.t_frac = next - w;
        self.prev_sym = self.at_frac(at, d);
        self.center = f.center;
        self.outer = f.outer;
        self.inverted = f.inverted;
        self.sign = if f.inverted { -1.0 } else { 1.0 };
        self.parse = Parse::Nid;
        self.pos = 24;
        self.nid_bits = 0;
        self.nid_n = 0;
    }

    fn symbol(&mut self, s: f32) -> Option<Frame> {
        if self.parse == Parse::Search {
            return None;
        }
        let here = self.pos;
        self.pos = self.pos.wrapping_add(1);
        if here % 36 == 35 {
            return None; // status symbol
        }
        let v = (s - self.center) / self.outer * 3.0 * self.sign;
        let d = trellis::slice(v);
        // slow decision-directed centre tracking
        self.center += (s - self.center - trellis::level(d) * self.outer / 3.0 * self.sign) * 0.01;
        match self.parse {
            Parse::Search => None,
            Parse::Nid => {
                self.nid_bits = self.nid_bits << 2 | u64::from(d);
                self.nid_n += 1;
                if self.nid_n < 32 {
                    return None;
                }
                // 64 bits; the last is the parity bit, not used
                let word = self.nid_bits >> 1;
                match bch::decode(word) {
                    Some((info, n)) => {
                        let duid = (info & 0xF) as u8;
                        self.parse = if duid == duid::TSDU {
                            self.blk_n = 0;
                            self.blk_count = 0;
                            self.blk_failed = false;
                            Parse::Tsbk
                        } else {
                            Parse::Search
                        };
                        Some(Frame::Nid {
                            nac: info >> 4,
                            duid,
                            corrected: n as u8,
                            inverted: self.inverted,
                        })
                    }
                    None => {
                        self.parse = Parse::Search;
                        Some(Frame::NidFail)
                    }
                }
            }
            Parse::Tsbk => {
                if let Some(b) = self.blk.get_mut(self.blk_n) {
                    *b = v;
                }
                self.blk_n += 1;
                if self.blk_n < trellis::CODED {
                    return None;
                }
                self.blk_n = 0;
                self.blk_count += 1;
                let (bytes, corr) = trellis::decode(&self.blk);
                let ok = crc::tsbk_ok(&bytes);
                if (ok && bytes[0] & 0x80 != 0) || self.blk_count >= 3 {
                    self.parse = Parse::Search;
                }
                if ok {
                    Some(Frame::Tsbk {
                        bytes,
                        ok,
                        corrected: corr.min(255) as u8,
                    })
                } else if !self.blk_failed {
                    self.blk_failed = true;
                    Some(Frame::Tsbk {
                        bytes,
                        ok,
                        corrected: corr.min(255) as u8,
                    })
                } else {
                    None
                }
            }
        }
    }
}
