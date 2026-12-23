//! Tone numbers to samples: frequency samples for Open705's transmit path
//! and plain audio. Nothing here keys a radio.
//!
//! A JT9 symbol is 6912 samples at 12 kHz, exactly 13824 at 24 kHz; the
//! tone step 12000/6912 Hz is 128/9 units of Open705's Q15-of-4000-Hz
//! scale, rounded per tone (under 0.07 Hz off). Plain FSK: the frequency
//! steps at symbol edges and FM keeps the phase continuous.

use crate::SYMBOLS;

/// Frequency samples in a symbol (24 kHz).
pub const SAMPLES_PER_SYMBOL: u32 = 13_824;
/// Frequency samples in a transmission (48.96 s).
pub const TOTAL_SAMPLES: u32 = SYMBOLS as u32 * SAMPLES_PER_SYMBOL;

/// Tone `k` (0..=8) above the sync tone, Q15 of 4000 Hz.
pub const fn tone_q15(k: u32) -> i32 {
    ((k * 128 + 4) / 9) as i32
}

/// Hands out the frequency samples of one transmission.
#[derive(Clone, Debug)]
pub struct Modulator {
    tones: [u8; SYMBOLS],
    pos: u32,
    offset_q15: i32,
}

impl Modulator {
    pub const fn new() -> Self {
        Modulator {
            tones: [0; SYMBOLS],
            pos: TOTAL_SAMPLES,
            offset_q15: 0,
        }
    }

    /// The sync tone's offset from the dial frequency, Hz (+-3000).
    pub fn set_offset_hz(&mut self, hz: i32) {
        self.offset_q15 = hz.clamp(-3000, 3000) * 8192 / 1000;
    }

    pub fn start(&mut self, tones: &[u8; SYMBOLS]) {
        self.tones = *tones;
        self.pos = 0;
    }

    pub fn abort(&mut self) {
        self.pos = TOTAL_SAMPLES;
    }

    pub fn busy(&self) -> bool {
        self.pos < TOTAL_SAMPLES
    }

    /// Symbols finished so far (85 once finished or aborted).
    pub fn symbols_sent(&self) -> usize {
        (self.pos / SAMPLES_PER_SYMBOL) as usize
    }

    pub fn next_sample(&mut self) -> Option<i16> {
        if self.pos >= TOTAL_SAMPLES {
            return None;
        }
        let k = (self.pos / SAMPLES_PER_SYMBOL) as usize;
        self.pos += 1;
        Some((self.offset_q15 + tone_q15(self.tones[k] as u32)) as i16)
    }
}

impl Default for Modulator {
    fn default() -> Self {
        Self::new()
    }
}

/// Audio of one transmission at 12 kHz times `mult` (1..=8): a
/// phase-continuous sine.
#[derive(Clone, Debug)]
pub struct AudioModulator {
    tones: [u8; SYMBOLS],
    per_symbol: u32,
    rate: f32,
    base_hz: f32,
    amplitude: f32,
    phase: f32,
    pos: u32,
}

impl AudioModulator {
    pub const fn new() -> Self {
        AudioModulator {
            tones: [0; SYMBOLS],
            per_symbol: 6912,
            rate: 12_000.0,
            base_hz: 1500.0,
            amplitude: 0.0,
            phase: 0.0,
            pos: u32::MAX,
        }
    }

    /// Begin: samples at `12000 * mult` Hz, sync tone at `base_hz`, peak
    /// `amplitude`.
    pub fn start(&mut self, tones: &[u8; SYMBOLS], mult: u32, base_hz: f32, amplitude: i16) {
        let m = mult.clamp(1, 8);
        self.tones = *tones;
        self.per_symbol = 6912 * m;
        self.rate = 12_000.0 * m as f32;
        self.base_hz = base_hz;
        self.amplitude = amplitude.max(0) as f32;
        self.phase = 0.0;
        self.pos = 0;
    }

    pub fn busy(&self) -> bool {
        self.pos < SYMBOLS as u32 * self.per_symbol
    }

    pub fn next_sample(&mut self) -> Option<i16> {
        if !self.busy() {
            return None;
        }
        let k = (self.pos / self.per_symbol) as usize;
        self.pos += 1;
        let f = self.base_hz + self.tones[k] as f32 * crate::TONE_HZ;
        let y = self.amplitude * libm::sinf(self.phase);
        self.phase += 2.0 * core::f32::consts::PI * f / self.rate;
        if self.phase > core::f32::consts::PI {
            self.phase -= 2.0 * core::f32::consts::PI;
        }
        Some(y as i16)
    }
}

impl Default for AudioModulator {
    fn default() -> Self {
        Self::new()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn frequency_samples_follow_the_tones() {
        let t = crate::tones_for("CQ K1ABC FN42").unwrap();
        let mut m = Modulator::new();
        assert!(!m.busy());
        m.set_offset_hz(1500);
        m.start(&t);
        let mut n = 0u32;
        while let Some(v) = m.next_sample() {
            let k = (n / SAMPLES_PER_SYMBOL) as usize;
            assert_eq!(v as i32, 12288 + tone_q15(t[k] as u32));
            n += 1;
        }
        assert_eq!(n, TOTAL_SAMPLES);
        assert_eq!(m.symbols_sent(), SYMBOLS);
        // Tone 8 is 8 x 1.736 Hz.
        assert!((tone_q15(8) as f64 / 8.192 - 8.0 * 12000.0 / 6912.0).abs() < 0.07);
    }

    #[test]
    fn audio_length_and_level() {
        let t = crate::tones_for("K1ABC W9XYZ -15").unwrap();
        let mut a = AudioModulator::new();
        assert!(!a.busy());
        a.start(&t, 1, 1500.0, 8000);
        let mut n = 0;
        let mut peak = 0i16;
        while let Some(v) = a.next_sample() {
            peak = peak.max(v.abs());
            n += 1;
        }
        assert_eq!(n, 85 * 6912);
        assert!((7900..=8000).contains(&peak));
    }
}
