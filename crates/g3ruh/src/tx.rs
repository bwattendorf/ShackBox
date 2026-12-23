//! 9600 baud G3RUH transmit: an AX.25 frame into the transmitter's
//! frequency, for direct FM.
//!
//! The chain is the one this crate's receiver undoes ([`crate::rx`]):
//! HDLC (flags, the frame, its FCS, bit stuffing), NRZI (a 0 changes the
//! level), the 1 + x^12 + x^17 scrambler ([`crate::scramble`]), and the
//! levels (+1/-1) shaped into a band-limited baseband that frequency
//! modulates the carrier. Source: James Miller G3RUH's published
//! description of his 9600 baud FSK modem (1988), from memory of the
//! published facts (docs/PROVENANCE.md): this scrambler, NRZI and direct
//! FM of a filtered baseband. **The pulse shape is our own**: a raised cosine (roll-off
//! [`ROLLOFF`]) under a Hann window, four symbols each side. G3RUH's
//! modem used its own EPROM filter, which is not reproduced; a raised
//! cosine has no intersymbol interference at the symbol centres, and its
//! baseband ends at (1 + roll-off) x 4800 Hz.
//!
//! Output: frequency samples as Q15 of 4000 Hz (Open705's frequency
//! path, `LINK_DEV_FULL`), at any rate from 24 kHz (2.5 samples a bit) to
//! 96 kHz; the firmware's path is 24 kHz. A steady level gives the set
//! deviation; overshoot between symbols is clamped at full scale.
//!
//! **Nothing here transmits.** Whether the SHARC's FM modulator passes a
//! 7 kHz baseband unfiltered is not known (the same DSP question as 9600
//! receive); any caller that keys goes through the firmware's transmit
//! check and stays locked until Bruce's bench check (deviation, spectrum,
//! a second 9600 TNC decoding). No float crosses the C interface.

use crate::scramble::{NrziEncoder, Scrambler};
use aprs::crc::crc16_x25;

/// Longest frame (without FCS) the modulator takes.
pub const FRAME_MAX: usize = 330;
/// Roll-off of the raised-cosine pulse.
pub const ROLLOFF: f32 = 0.5;
/// Symbols each side of a pulse's centre.
const SPAN: usize = 4;
/// Table points a symbol.
const RES: usize = 64;
const TAPS: usize = 2 * SPAN;
const TABLE: usize = TAPS * RES + 1;
/// Deviation limits, Hz.
pub const DEV_MIN_HZ: u16 = 1000;
pub const DEV_MAX_HZ: u16 = 3500;
/// Flag limits before and after the frame.
pub const FLAGS_MAX: u16 = 400;
/// Rates taken.
pub const RATE_MIN: u32 = 24_000;
pub const RATE_MAX: u32 = 96_000;

/// Why a call was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TxError {
    Busy,
    /// Empty or over [`FRAME_MAX`].
    Length,
    /// Rate, deviation or flag count out of range.
    Setting,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Stage {
    Idle,
    Pre,
    Data,
    Post,
    /// The last symbols' pulses dying away (level 0).
    Drain,
}

/// The modulator, about 2.5 KB.
pub struct Modulator {
    pulse: [f32; TABLE],
    frame: [u8; FRAME_MAX + 2],
    len: usize,
    rate: u32,
    step: u32,
    acc: u32,
    syms: [f32; TAPS],
    dev_q15: f32,
    pre: u16,
    post: u16,
    stage: Stage,
    left: u16,
    byte: usize,
    bit: u8,
    ones: u8,
    stuff: bool,
    drain: usize,
    nrzi: NrziEncoder,
    scr: Scrambler,
    symbols: u32,
}

impl Modulator {
    /// A modulator at `rate` Hz, 3 kHz deviation, 24 flags before the
    /// frame (20 ms) and 4 after. `None` if the rate is refused.
    pub fn new(rate: u32) -> Option<Self> {
        if !(RATE_MIN..=RATE_MAX).contains(&rate) {
            return None;
        }
        let mut pulse = [0f32; TABLE];
        for (i, p) in pulse.iter_mut().enumerate() {
            let x = i as f32 / RES as f32 - SPAN as f32;
            *p = raised_cosine(x) * hann(x);
        }
        let step = ((u64::from(crate::BAUD) << 32) / u64::from(rate)) as u32;
        Some(Modulator {
            pulse,
            frame: [0; FRAME_MAX + 2],
            len: 0,
            rate,
            step,
            acc: 0,
            syms: [0.0; TAPS],
            dev_q15: dev_q15(3000),
            pre: 24,
            post: 4,
            stage: Stage::Idle,
            left: 0,
            byte: 0,
            bit: 0,
            ones: 0,
            stuff: false,
            drain: 0,
            nrzi: NrziEncoder::new(),
            scr: Scrambler::new(),
            symbols: 0,
        })
    }

    pub fn rate(&self) -> u32 {
        self.rate
    }

    /// Flags before (1..=[`FLAGS_MAX`]) and after (1..=[`FLAGS_MAX`]) the
    /// frame, and the deviation of a steady level in Hz.
    pub fn configure(&mut self, pre: u16, post: u16, dev_hz: u16) -> Result<(), TxError> {
        if self.busy() {
            return Err(TxError::Busy);
        }
        if !(1..=FLAGS_MAX).contains(&pre)
            || !(1..=FLAGS_MAX).contains(&post)
            || !(DEV_MIN_HZ..=DEV_MAX_HZ).contains(&dev_hz)
        {
            return Err(TxError::Setting);
        }
        self.pre = pre;
        self.post = post;
        self.dev_q15 = dev_q15(dev_hz);
        Ok(())
    }

    /// Queue an AX.25 frame (address field first, no FCS: it is added).
    pub fn send(&mut self, frame: &[u8]) -> Result<(), TxError> {
        if self.busy() {
            return Err(TxError::Busy);
        }
        let n = frame.len();
        if n == 0 || n > FRAME_MAX {
            return Err(TxError::Length);
        }
        let fcs = crc16_x25(frame).to_le_bytes();
        let (body, tail) = self.frame.split_at_mut(n);
        body.copy_from_slice(frame);
        tail.get_mut(..2)
            .ok_or(TxError::Length)?
            .copy_from_slice(&fcs);
        self.len = n + 2;
        self.stage = Stage::Pre;
        self.left = self.pre;
        self.byte = 0;
        self.bit = 0;
        self.ones = 0;
        self.stuff = false;
        // the first add wraps, so the first sample takes the first symbol
        self.acc = 0u32.wrapping_sub(self.step);
        self.syms = [0.0; TAPS];
        self.symbols = 0;
        // A new transmission: the receiver's descrambler locks by itself
        // within 17 bits of the flags.
        self.nrzi = NrziEncoder::new();
        self.scr = Scrambler::new();
        Ok(())
    }

    pub fn busy(&self) -> bool {
        self.stage != Stage::Idle
    }

    pub fn abort(&mut self) {
        self.stage = Stage::Idle;
    }

    /// Symbols (bits on the line) sent so far.
    pub fn symbols(&self) -> u32 {
        self.symbols
    }

    /// The next HDLC bit, stuffed; `None` when the postamble is out.
    fn hdlc_bit(&mut self) -> Option<u8> {
        loop {
            match self.stage {
                Stage::Idle | Stage::Drain => return None,
                Stage::Pre | Stage::Post => {
                    let b = (0x7Eu8 >> self.bit) & 1;
                    self.bit += 1;
                    if self.bit == 8 {
                        self.bit = 0;
                        self.left = self.left.saturating_sub(1);
                        if self.left == 0 {
                            if self.stage == Stage::Pre {
                                self.stage = Stage::Data;
                            } else {
                                self.stage = Stage::Drain;
                                self.drain = TAPS;
                            }
                        }
                    }
                    return Some(b);
                }
                Stage::Data => {
                    if self.stuff {
                        self.stuff = false;
                        self.ones = 0;
                        return Some(0);
                    }
                    if self.byte >= self.len {
                        self.stage = Stage::Post;
                        self.left = self.post;
                        self.bit = 0;
                        continue;
                    }
                    let b = (self.frame.get(self.byte).copied().unwrap_or(0) >> self.bit) & 1;
                    self.bit += 1;
                    if self.bit == 8 {
                        self.bit = 0;
                        self.byte += 1;
                    }
                    if b == 1 {
                        self.ones += 1;
                        if self.ones == 5 {
                            self.stuff = true;
                        }
                    } else {
                        self.ones = 0;
                    }
                    return Some(b);
                }
            }
        }
    }

    /// The next symbol level: +1/-1 while sending, 0 while draining;
    /// `None` at the end.
    fn next_symbol(&mut self) -> Option<f32> {
        if let Some(b) = self.hdlc_bit() {
            let level = self.scr.push(self.nrzi.push(b));
            self.symbols = self.symbols.saturating_add(1);
            return Some(if level == 1 { 1.0 } else { -1.0 });
        }
        if self.stage == Stage::Drain && self.drain > 0 {
            self.drain -= 1;
            return Some(0.0);
        }
        self.stage = Stage::Idle;
        None
    }

    /// The next frequency sample (Q15 of 4000 Hz), `None` at the end.
    pub fn next_q15(&mut self) -> Option<i16> {
        if self.stage == Stage::Idle {
            return None;
        }
        let (acc, wrapped) = self.acc.overflowing_add(self.step);
        if wrapped {
            let s = self.next_symbol()?;
            self.syms.rotate_left(1);
            if let Some(last) = self.syms.last_mut() {
                *last = s;
            }
        }
        self.acc = acc;
        // Where we are inside the newest symbol, 0..1, in table steps.
        let frac = ((u64::from(acc) * RES as u64) >> 32) as usize;
        let v = self.shape(frac) * self.dev_q15;
        Some(if !v.is_finite() {
            0
        } else {
            v.clamp(-32767.0, 32767.0) as i16
        })
    }

    /// The shaped baseband (1.0 = a steady level) `frac` table steps into
    /// the newest symbol.
    fn shape(&self, frac: usize) -> f32 {
        let mut y = 0f32;
        for (j, s) in self.syms.iter().enumerate() {
            // pulse of the symbol j (0 oldest) at offset frac/RES + 3 - j
            // symbols from its centre: table index (x + SPAN) * RES
            let idx = (TAPS - 1 - j) * RES + frac;
            y += s * self.pulse.get(idx).copied().unwrap_or(0.0);
        }
        y
    }

    /// Fill `out`; the count written (fewer only at the end).
    pub fn fill(&mut self, out: &mut [i16]) -> usize {
        let mut n = 0;
        for o in out.iter_mut() {
            match self.next_q15() {
                Some(v) => {
                    *o = v;
                    n += 1;
                }
                None => break,
            }
        }
        n
    }
}

fn dev_q15(hz: u16) -> f32 {
    f32::from(hz) * 32768.0 / 4000.0
}

fn sinc(x: f32) -> f32 {
    if x.abs() < 1e-6 {
        1.0
    } else {
        let a = core::f32::consts::PI * x;
        libm::sinf(a) / a
    }
}

fn raised_cosine(x: f32) -> f32 {
    let d = 2.0 * ROLLOFF * x;
    let c = if (1.0 - d * d).abs() < 1e-4 {
        // the limit at x = +-1/(2 roll-off)
        core::f32::consts::FRAC_PI_4
    } else {
        libm::cosf(core::f32::consts::PI * ROLLOFF * x) / (1.0 - d * d)
    };
    sinc(x) * c
}

fn hann(x: f32) -> f32 {
    let r = x / SPAN as f32;
    if r.abs() >= 1.0 {
        0.0
    } else {
        0.5 + 0.5 * libm::cosf(core::f32::consts::PI * r)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn pulse_has_no_isi_at_the_centres() {
        let m = Modulator::new(24_000).unwrap();
        for k in 0..=TAPS {
            let v = m.pulse[k * RES];
            if k == SPAN {
                assert!((v - 1.0).abs() < 1e-6);
            } else {
                assert!(v.abs() < 1e-6, "tap {k}: {v}");
            }
        }
    }

    #[test]
    fn refusals() {
        assert!(Modulator::new(RATE_MIN - 1).is_none());
        assert!(Modulator::new(RATE_MAX + 1).is_none());
        let mut m = Modulator::new(24_000).unwrap();
        assert_eq!(m.send(&[]), Err(TxError::Length));
        assert_eq!(m.send(&[0u8; FRAME_MAX + 1]), Err(TxError::Length));
        assert_eq!(m.configure(0, 1, 3000), Err(TxError::Setting));
        assert_eq!(m.configure(1, 1, DEV_MAX_HZ + 1), Err(TxError::Setting));
        m.send(&[1, 2, 3]).unwrap();
        assert_eq!(m.send(&[1]), Err(TxError::Busy));
        assert_eq!(m.configure(1, 1, 3000), Err(TxError::Busy));
        m.abort();
        assert_eq!(m.next_q15(), None);
    }

    #[test]
    fn symbol_centres_give_each_symbol_alone() {
        // At a symbol's centre every other pulse is zero: the baseband is
        // that symbol's level, whatever its neighbours are.
        let mut m = Modulator::new(24_000).unwrap();
        let mut r = 12345u32;
        for _ in 0..200 {
            for s in m.syms.iter_mut() {
                r ^= r << 13;
                r ^= r >> 17;
                r ^= r << 5;
                *s = if r & 1 == 1 { 1.0 } else { -1.0 };
            }
            // frac 0: the symbol SPAN - 1 places from the oldest is centred
            assert!((m.shape(0) - m.syms[SPAN - 1]).abs() < 1e-5);
        }
    }
}
