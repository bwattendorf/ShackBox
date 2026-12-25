//! Audio for a frame's tones: continuous-phase 8-FSK at 12 kHz, the tones
//! `12000 / sym` Hz apart above a base frequency, as JS8Core's
//! `tx::Modulator` sends them (no frequency shaping), with a 5 ms ramp in
//! and out. A library generator for tests and for a transmit path that
//! goes through ShackBox's tx_guard; nothing here keys a radio.

use crate::{Submode, SAMPLE_RATE, SYMBOLS};

/// Ramp length at each end, samples (5 ms).
const RAMP: usize = 60;

/// Makes the samples of one frame, one at a time.
#[derive(Clone, Copy, Debug)]
pub struct Modulator {
    tones: [u8; SYMBOLS],
    sym: usize,
    base_hz: f32,
    tone_hz: f32,
    amplitude: f32,
    phase: f32,
    n: usize,
}

impl Modulator {
    /// A frame's tones in a submode, tone 0 at `base_hz`, peak `amplitude`
    /// (of 32767).
    pub fn new(sub: Submode, tones: &[u8; SYMBOLS], base_hz: f32, amplitude: f32) -> Modulator {
        let sym = sub.symbol_samples();
        Modulator {
            tones: *tones,
            sym,
            base_hz,
            tone_hz: SAMPLE_RATE as f32 / sym as f32,
            amplitude: amplitude.clamp(0.0, 32767.0),
            phase: 0.0,
            n: 0,
        }
    }

    /// Samples in the whole frame.
    pub fn len(&self) -> usize {
        SYMBOLS * self.sym
    }

    pub fn is_empty(&self) -> bool {
        false
    }

    /// The next sample, or `None` after the last.
    pub fn next_sample(&mut self) -> Option<i16> {
        let total = self.len();
        if self.n >= total {
            return None;
        }
        let t = self.tones[self.n / self.sym] as f32;
        let f = self.base_hz + t * self.tone_hz;
        let gain = if self.n < RAMP {
            0.5 - 0.5 * libm::cosf(core::f32::consts::PI * self.n as f32 / RAMP as f32)
        } else if total - self.n <= RAMP {
            0.5 - 0.5 * libm::cosf(core::f32::consts::PI * (total - self.n) as f32 / RAMP as f32)
        } else {
            1.0
        };
        let v = self.amplitude * gain * libm::sinf(self.phase);
        self.phase += 2.0 * core::f32::consts::PI * f / SAMPLE_RATE as f32;
        if self.phase > 2.0 * core::f32::consts::PI {
            self.phase -= 2.0 * core::f32::consts::PI;
        }
        self.n += 1;
        Some(v as i16)
    }

    /// Fill `out` with the next samples; how many were written.
    pub fn fill(&mut self, out: &mut [i16]) -> usize {
        let mut k = 0;
        for o in out.iter_mut() {
            match self.next_sample() {
                Some(v) => *o = v,
                None => break,
            }
            k += 1;
        }
        k
    }
}
