//! Tone and code generators for a later transmit path. They only make
//! samples: nothing here keys a radio, and a caller must still go through
//! the firmware's transmit check (switch, power cap, SWR trip, watchdog).

use crate::dcs::{self, Code};
use crate::filter::{Biquad, BUTTER4_Q, LOWPASS_HZ, RATE_MAX, RATE_MIN};
use crate::tables::ctcss_index;
use core::f32::consts::PI;

fn amp_scale(amplitude: i16) -> f32 {
    f32::from(amplitude.max(0))
}

/// A CTCSS tone, phase continuous.
#[derive(Clone, Debug)]
pub struct CtcssTx {
    ph: u32,
    inc: u32,
    amp: f32,
}

impl CtcssTx {
    /// Tone `dhz` tenths of a hertz (one of the 50) at `rate` Hz (8000
    /// to 96000), peak `amplitude`. `None` if refused.
    pub fn new(rate: u32, dhz: u16, amplitude: i16) -> Option<Self> {
        if !(RATE_MIN..=RATE_MAX).contains(&rate) || ctcss_index(dhz).is_none() {
            return None;
        }
        let inc = ((u64::from(dhz) << 32) / (10 * u64::from(rate))) as u32;
        Some(Self {
            ph: 0,
            inc,
            amp: amp_scale(amplitude),
        })
    }

    /// Next samples.
    pub fn fill(&mut self, out: &mut [i16]) {
        for o in out.iter_mut() {
            let a = self.ph as f32 * (2.0 * PI / 4_294_967_296.0);
            *o = (libm::sinf(a) * self.amp) as i16;
            self.ph = self.ph.wrapping_add(self.inc);
        }
    }

    /// Turn the phase 180 degrees (send about 180 ms more, then stop:
    /// the reverse burst that closes receivers at once).
    pub fn reverse(&mut self) {
        self.ph = self.ph.wrapping_add(0x8000_0000);
    }
}

/// A DCS code stream, low-passed at 300 Hz like a radio's DCS encoder.
#[derive(Clone, Debug)]
pub struct DcsTx {
    rate: u64,
    word: u32,
    bit: u32,
    acc: u64,
    lp: [Biquad; 2],
    amp: f32,
    turn_off: bool,
    sq: bool,
    sq_acc: u64,
}

impl DcsTx {
    /// Code `c` (any 9-bit code) at `rate` Hz (8000 to 96000), peak
    /// `amplitude`. `None` if the rate is refused.
    pub fn new(rate: u32, c: Code, amplitude: i16) -> Option<Self> {
        if !(RATE_MIN..=RATE_MAX).contains(&rate) {
            return None;
        }
        let fs = rate as f32;
        Some(Self {
            rate: u64::from(rate),
            word: dcs::codeword(c),
            bit: 0,
            acc: 0,
            lp: [
                Biquad::lowpass(fs, LOWPASS_HZ, BUTTER4_Q[0]),
                Biquad::lowpass(fs, LOWPASS_HZ, BUTTER4_Q[1]),
            ],
            amp: amp_scale(amplitude),
            turn_off: false,
            sq: false,
            sq_acc: 0,
        })
    }

    /// Switch to the turn-off code (a 134.4 Hz square wave); send
    /// [`dcs::TURN_OFF_MS`] of it, then stop.
    pub fn turn_off(&mut self) {
        self.turn_off = true;
    }

    /// Next samples.
    pub fn fill(&mut self, out: &mut [i16]) {
        // Bit timing in units of 1/10 Hz: 1344 per sample against
        // 10 * rate per bit (134.4 bit/s exactly, no drift).
        let per = 10 * self.rate;
        for o in out.iter_mut() {
            let level = if self.turn_off {
                self.sq_acc += 2688;
                if self.sq_acc >= per {
                    self.sq_acc -= per;
                    self.sq = !self.sq;
                }
                self.sq
            } else {
                (self.word >> self.bit) & 1 == 1
            };
            let x = if level { 1.0 } else { -1.0 };
            let y0 = self.lp[0].run(x);
            let y = self.lp[1].run(y0);
            *o = (y * self.amp).clamp(-32768.0, 32767.0) as i16;
            if !self.turn_off {
                self.acc += 1344;
                if self.acc >= per {
                    self.acc -= per;
                    self.bit = if self.bit >= 22 { 0 } else { self.bit + 1 };
                }
            }
        }
    }
}
