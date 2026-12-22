//! Tone numbers to samples: 4-GFSK audio for a bench or a test, and
//! frequency samples for Open705's transmit path. Nothing here keys a radio.
//!
//! FST4W is 4-GFSK: the four tones are a symbol apart in frequency and the
//! tone changes are smoothed by a Gaussian frequency pulse so the spectrum
//! stays narrow. The smoothing here is a Gaussian weighting of the
//! neighbouring symbols' tone frequencies (`BT` sets its width); the phase is
//! the running integral of that frequency, so it is continuous.

use crate::{Submode, SYMBOLS};

/// Gaussian bandwidth-time product: smaller is smoother (a narrower
/// spectrum, more inter-symbol smearing). About the published FST4W value.
const BT: f32 = 2.0;
/// Neighbouring symbols each side that the Gaussian pulse reaches.
const SPREAD: usize = 2;

/// Samples in one symbol at `rate` Hz for a sub-mode.
pub fn samples_per_symbol(mode: Submode, rate: u32) -> u32 {
    ((mode.symbol_us() as u64 * rate as u64) / 1_000_000) as u32
}

/// 4-GFSK audio of one transmission: a phase-continuous sine, sync tone (the
/// lowest) at `base_hz`, peak `amplitude`, at `rate` Hz.
#[derive(Clone)]
pub struct AudioModulator {
    tones: [u8; SYMBOLS],
    spb: u32,
    rate: f32,
    base_hz: f32,
    tone_hz: f32,
    sigma: f32,
    amplitude: f32,
    phase: f32,
    pos: u32,
    total: u32,
}

impl AudioModulator {
    pub const fn new() -> Self {
        AudioModulator {
            tones: [0; SYMBOLS],
            spb: 8192,
            rate: 12_000.0,
            base_hz: 1500.0,
            tone_hz: 1.46,
            sigma: 1.0,
            amplitude: 0.0,
            phase: 0.0,
            pos: 0,
            total: 0,
        }
    }

    /// Begin a transmission of `tones` (0..=3 each).
    pub fn start(
        &mut self,
        tones: &[u8; SYMBOLS],
        mode: Submode,
        rate: u32,
        base_hz: f32,
        amplitude: i16,
    ) {
        self.tones = *tones;
        self.spb = samples_per_symbol(mode, rate).max(1);
        self.rate = rate as f32;
        self.base_hz = base_hz;
        self.tone_hz = mode.tone_hz();
        // Gaussian pulse: sigma in samples from the bandwidth-time product.
        self.sigma = (self.spb as f32) / (BT * core::f32::consts::PI);
        self.amplitude = amplitude.max(0) as f32;
        self.phase = 0.0;
        self.pos = 0;
        self.total = self.spb * SYMBOLS as u32;
    }

    pub fn busy(&self) -> bool {
        self.pos < self.total
    }

    /// The smoothed tone frequency (in units of the tone spacing) at sample
    /// `n`: a Gaussian-weighted blend of the symbols around it.
    fn level(&self, n: u32) -> f32 {
        let spb = self.spb as f32;
        let t = n as f32;
        let k = (n / self.spb) as i64;
        let mut num = 0.0f32;
        let mut den = 0.0f32;
        for j in (k - SPREAD as i64)..=(k + SPREAD as i64) {
            if j < 0 || j as usize >= SYMBOLS {
                continue;
            }
            // Symbol j's centre time, in samples.
            let centre = (j as f32 + 0.5) * spb;
            let d = (t - centre) / self.sigma;
            let w = libm::expf(-0.5 * d * d);
            num += w * self.tones[j as usize] as f32;
            den += w;
        }
        if den > 0.0 {
            num / den
        } else {
            0.0
        }
    }

    pub fn next_sample(&mut self) -> Option<i16> {
        if self.pos >= self.total {
            return None;
        }
        let f = self.base_hz + self.level(self.pos) * self.tone_hz;
        let y = self.amplitude * libm::sinf(self.phase);
        self.phase += 2.0 * core::f32::consts::PI * f / self.rate;
        if self.phase > core::f32::consts::PI {
            self.phase -= 2.0 * core::f32::consts::PI;
        }
        self.pos += 1;
        Some(y as i16)
    }

    /// Symbols begun so far.
    pub fn symbols_sent(&self) -> usize {
        (self.pos / self.spb) as usize
    }
}

impl Default for AudioModulator {
    fn default() -> Self {
        Self::new()
    }
}

/// Tone `k` (0..=3) above the sync tone, Q15 of 4000 Hz, for a sub-mode's
/// tone spacing (Open705's transmit scale). Rounded to the nearest unit.
pub fn tone_q15(mode: Submode, k: u32) -> i32 {
    // tone_mhz is millihertz; Q15 of 4000 Hz is 8.192 units per Hz.
    ((k as i64 * mode.tone_mhz() as i64 * 8192 + 500_000) / 1_000_000) as i32
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn audio_length_and_level() {
        let t = crate::tones_for("K1ABC", "FN20", 30).unwrap();
        let mut a = AudioModulator::new();
        assert!(!a.busy());
        a.start(&t, Submode::S120, 12_000, 1500.0, 8000);
        let mut n = 0u32;
        let mut peak = 0i16;
        while let Some(v) = a.next_sample() {
            peak = peak.max(v.abs());
            n += 1;
        }
        assert_eq!(n, 8192 * SYMBOLS as u32);
        assert!((7000..=8000).contains(&peak), "peak {peak}");
        assert_eq!(a.symbols_sent(), SYMBOLS);
    }

    #[test]
    fn samples_per_symbol_are_whole_at_12k() {
        assert_eq!(samples_per_symbol(Submode::S120, 12_000), 8192);
        assert_eq!(samples_per_symbol(Submode::S300, 12_000), 21_504);
        assert_eq!(samples_per_symbol(Submode::S900, 12_000), 66_564);
        assert_eq!(samples_per_symbol(Submode::S1800, 12_000), 134_400);
    }

    #[test]
    fn tone_q15_tracks_the_spacing() {
        // Tone 1 of the 120 s mode: 1.465 Hz is about 12 units of 8.192/Hz.
        assert_eq!(tone_q15(Submode::S120, 1), 12);
        assert_eq!(tone_q15(Submode::S120, 0), 0);
        // Three tones up is three times one tone, within rounding.
        assert!((tone_q15(Submode::S120, 3) - 3 * tone_q15(Submode::S120, 1)).abs() <= 1);
    }
}
