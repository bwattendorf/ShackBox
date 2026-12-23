//! Tone numbers to samples: frequency samples for Open705's transmit path
//! and plain audio. Nothing here keys a radio.
//!
//! Open705's SHARC FM-modulates a frequency given at 24 kHz as Q15 of
//! 4000 Hz (8.192 units a hertz). A JT65 symbol is 4096/11025 s, which is
//! 8916.46 samples at 24 kHz, so symbol boundaries are found with exact
//! integer arithmetic (sample `n` is in symbol `n * 11025 / (4096 * 24000)`)
//! and never drift. The JT65A tone step, 11025/4096 Hz, is 22.05 units; each
//! tone is rounded to the nearest unit (error under 0.07 Hz). JT65 is plain
//! FSK: the frequency steps at symbol edges, and FM keeps the phase
//! continuous.

use crate::{Submode, SYMBOLS};

/// Frequency-path sample rate.
pub const RATE: u32 = 24_000;
/// Frequency samples in a transmission (46.8 s).
pub const TOTAL_SAMPLES: u32 = samples_at(RATE);

/// Samples of a whole transmission at `rate`.
pub const fn samples_at(rate: u32) -> u32 {
    ((SYMBOLS as u64 * 4096 * rate as u64) / 11025) as u32
}

/// The symbol sample `n` falls in at `rate`.
pub const fn symbol_at(n: u32, rate: u32) -> usize {
    ((n as u64 * 11025) / (4096 * rate as u64)) as usize
}

/// Tone `k` (0..=65) above the sync tone, Q15 of 4000 Hz, for a spacing
/// of `spacing` steps: round(22.05 k spacing).
pub const fn tone_q15(k: u32, spacing: u32) -> i32 {
    ((k * spacing * 2205 + 50) / 100) as i32
}

/// Hands out the frequency samples of one transmission.
#[derive(Clone, Debug)]
pub struct Modulator {
    tones: [u8; SYMBOLS],
    spacing: u32,
    pos: u32,
    offset_q15: i32,
}

impl Modulator {
    pub const fn new() -> Self {
        Modulator {
            tones: [0; SYMBOLS],
            spacing: 1,
            pos: TOTAL_SAMPLES, // finished until `start`
            offset_q15: 0,
        }
    }

    /// The sync tone's offset from the dial frequency, Hz (+-3000).
    pub fn set_offset_hz(&mut self, hz: i32) {
        self.offset_q15 = hz.clamp(-3000, 3000) * 8192 / 1000;
    }

    /// Begin a transmission of `tones` (from [`crate::tones`]).
    pub fn start(&mut self, tones: &[u8; SYMBOLS], mode: Submode) {
        self.tones = *tones;
        self.spacing = mode.spacing();
        self.pos = 0;
    }

    /// Stop now: no more samples.
    pub fn abort(&mut self) {
        self.pos = TOTAL_SAMPLES;
    }

    pub fn busy(&self) -> bool {
        self.pos < TOTAL_SAMPLES
    }

    /// Symbols finished so far (0..=126; 126 once finished or aborted).
    pub fn symbols_sent(&self) -> usize {
        if self.pos >= TOTAL_SAMPLES {
            SYMBOLS
        } else {
            symbol_at(self.pos, RATE)
        }
    }

    /// The next frequency sample, or `None` when the transmission is done.
    pub fn next_sample(&mut self) -> Option<i16> {
        if self.pos >= TOTAL_SAMPLES {
            return None;
        }
        let k = symbol_at(self.pos, RATE).min(SYMBOLS - 1);
        self.pos += 1;
        let t = self.tones[k] as u32;
        Some((self.offset_q15 + tone_q15(t, self.spacing)) as i16)
    }
}

impl Default for Modulator {
    fn default() -> Self {
        Self::new()
    }
}

/// Audio of one transmission at any rate: a phase-continuous sine.
#[derive(Clone, Debug)]
pub struct AudioModulator {
    tones: [u8; SYMBOLS],
    spacing: u32,
    rate: u32,
    base_hz: f32,
    amplitude: f32,
    phase: f32,
    pos: u32,
    total: u32,
}

impl AudioModulator {
    pub const fn new() -> Self {
        AudioModulator {
            tones: [0; SYMBOLS],
            spacing: 1,
            rate: 12_000,
            base_hz: 1270.5,
            amplitude: 0.0,
            phase: 0.0,
            pos: 0,
            total: 0,
        }
    }

    /// Begin: sync tone at `base_hz`, samples at `rate` (8000..=96000),
    /// peak `amplitude` (0..=32767).
    pub fn start(
        &mut self,
        tones: &[u8; SYMBOLS],
        mode: Submode,
        rate: u32,
        base_hz: f32,
        amplitude: i16,
    ) {
        self.tones = *tones;
        self.spacing = mode.spacing();
        self.rate = rate.clamp(8_000, 96_000);
        self.base_hz = base_hz;
        self.amplitude = amplitude.max(0) as f32;
        self.phase = 0.0;
        self.pos = 0;
        self.total = samples_at(self.rate);
    }

    pub fn busy(&self) -> bool {
        self.pos < self.total
    }

    pub fn abort(&mut self) {
        self.pos = self.total;
    }

    /// The next sample, or `None` when done.
    pub fn next_sample(&mut self) -> Option<i16> {
        if self.pos >= self.total {
            return None;
        }
        let k = symbol_at(self.pos, self.rate).min(SYMBOLS - 1);
        self.pos += 1;
        let f = self.base_hz + (self.tones[k] as u32 * self.spacing) as f32 * crate::TONE_HZ;
        let y = self.amplitude * libm::sinf(self.phase);
        self.phase += 2.0 * core::f32::consts::PI * f / self.rate as f32;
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

/// Seconds from `unix_seconds` until the next JT65 start, one second into a
/// UTC minute (0 when it is that second now).
pub const fn seconds_to_start(unix_seconds: u32) -> u32 {
    let into = unix_seconds % 60;
    if into <= 1 {
        1 - into
    } else {
        61 - into
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_frequency_path_gives_each_symbol_its_tone_for_its_length() {
        let tones = crate::tones_for("CQ K1ABC FN42").unwrap();
        for mode in [Submode::A, Submode::B, Submode::C] {
            let mut m = Modulator::new();
            assert!(!m.busy());
            m.set_offset_hz(1000);
            m.start(&tones, mode);
            let mut n = 0u32;
            let mut counts = [0u32; SYMBOLS];
            while let Some(v) = m.next_sample() {
                let s = symbol_at(n, RATE);
                counts[s] += 1;
                assert_eq!(v as i32, 8192 + tone_q15(tones[s] as u32, mode.spacing()));
                n += 1;
            }
            assert_eq!(n, TOTAL_SAMPLES);
            // 8916.46 samples a symbol: every symbol 8916 or 8917.
            assert!(counts.iter().all(|&c| c == 8916 || c == 8917));
            assert_eq!(m.symbols_sent(), SYMBOLS);
        }
    }

    #[test]
    fn tone_steps_are_the_tone_spacing() {
        // 1 Hz is 8.192 units: tone 65 of JT65C is 65 * 4 * 2.6917 Hz.
        let hz = tone_q15(65, 4) as f64 / 8.192;
        assert!((hz - 65.0 * 4.0 * 11025.0 / 4096.0).abs() < 0.07);
        let hz1 = tone_q15(1, 1) as f64 / 8.192;
        assert!((hz1 - 11025.0 / 4096.0).abs() < 0.07);
    }

    #[test]
    fn abort_ends_at_once() {
        let mut m = Modulator::new();
        m.start(&[0; SYMBOLS], Submode::A);
        assert!(m.next_sample().is_some());
        m.abort();
        assert!(m.next_sample().is_none());
    }

    #[test]
    fn audio_has_the_length_and_level_asked() {
        let tones = crate::tones_for("K1ABC W9XYZ -15").unwrap();
        let mut a = AudioModulator::new();
        a.start(&tones, Submode::A, 12_000, 1270.5, 10_000);
        let mut n = 0;
        let mut peak = 0i16;
        while let Some(v) = a.next_sample() {
            peak = peak.max(v.abs());
            n += 1;
        }
        assert_eq!(n, samples_at(12_000));
        assert!((9_900..=10_000).contains(&peak));
    }

    #[test]
    fn start_times() {
        assert_eq!(seconds_to_start(60), 1);
        assert_eq!(seconds_to_start(61), 0);
        assert_eq!(seconds_to_start(62), 59);
        assert_eq!(seconds_to_start(119), 2);
    }
}
