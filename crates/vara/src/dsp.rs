//! Receive front end: 12 kHz real audio to complex baseband at 750 Hz,
//! 1500 Hz mixed to 0 Hz.
//!
//! At 12 kHz the 1500 Hz mixer repeats every 8 samples, and 16 (the
//! decimation) is a multiple of 8, so the mixer folds into the filter's
//! taps: each output is a complex-tapped FIR of the real input. The filter
//! is a Blackman-windowed sinc, flat to about +-300 Hz and below -70 dB
//! from 440 Hz (which folds to -310 Hz), enough for the 500 Hz levels
//! (tones +-234 Hz, tuning +-60 Hz).

use crate::fsk::Cplx;

/// Input sample rate.
pub const SAMPLE_RATE: u32 = 12_000;
/// Decimation to baseband.
pub const DECIM: usize = 16;
const TAPS: usize = 481;
const CUTOFF_HZ: f32 = 370.0;

pub struct FrontEnd {
    re: [f32; TAPS],
    im: [f32; TAPS],
    hist: [f32; TAPS],
    head: usize,
    phase: usize,
}

impl FrontEnd {
    pub fn new() -> Self {
        let mut f = Self::zeroed();
        f.init();
        f
    }

    /// All zeros (for static placement); call [`Self::init`] before use.
    pub const fn zeroed() -> Self {
        FrontEnd {
            re: [0.0; TAPS],
            im: [0.0; TAPS],
            hist: [0.0; TAPS],
            head: 0,
            phase: 0,
        }
    }

    /// Design the filter.
    pub fn init(&mut self) {
        let f = self;
        let fc = CUTOFF_HZ / SAMPLE_RATE as f32;
        let m = (TAPS - 1) as f32 / 2.0;
        let pi = core::f32::consts::PI;
        let mut h = [0.0f32; TAPS];
        let mut sum = 0.0;
        for (i, v) in h.iter_mut().enumerate() {
            let x = i as f32 - m;
            let sinc = if x == 0.0 {
                2.0 * fc
            } else {
                libm::sinf(2.0 * pi * fc * x) / (pi * x)
            };
            let a = 2.0 * pi * i as f32 / (TAPS - 1) as f32;
            let w = 0.42 - 0.5 * libm::cosf(a) + 0.08 * libm::cosf(2.0 * a);
            *v = sinc * w;
            sum += *v;
        }
        // Tap i multiplies input sample n - i; output times are multiples
        // of 16, where the mixer is e^{+j pi i / 4} on that sample. Gain 2
        // makes up for the half a real tone loses in mixing.
        for (i, v) in h.iter().enumerate() {
            let a = pi * (i % 8) as f32 / 4.0;
            f.re[i] = 2.0 * v / sum * libm::cosf(a);
            f.im[i] = 2.0 * v / sum * libm::sinf(a);
        }
    }

    /// Clear the filter's memory.
    pub fn reset(&mut self) {
        self.hist = [0.0; TAPS];
        self.head = 0;
        self.phase = 0;
    }

    /// One 12 kHz sample in; every 16th call a baseband sample out.
    #[inline]
    pub fn push(&mut self, x: i16) -> Option<Cplx> {
        self.hist[self.head] = x as f32;
        self.head = if self.head + 1 == TAPS {
            0
        } else {
            self.head + 1
        };
        self.phase += 1;
        if self.phase < DECIM {
            return None;
        }
        self.phase = 0;
        // hist[head - 1] is the newest sample (tap 0).
        let (mut re, mut im) = (0.0f32, 0.0f32);
        let newest = if self.head == 0 {
            TAPS - 1
        } else {
            self.head - 1
        };
        let (a, b) = self.hist.split_at(newest + 1);
        // Taps 0..=newest run backwards through `a`, the rest through `b`.
        for (i, x) in a.iter().rev().chain(b.iter().rev()).enumerate() {
            re += self.re[i] * x;
            im += self.im[i] * x;
        }
        Some([sat(re), sat(im)])
    }
}

impl Default for FrontEnd {
    fn default() -> Self {
        Self::new()
    }
}

fn sat(v: f32) -> i16 {
    libm::roundf(v).clamp(i16::MIN as f32, i16::MAX as f32) as i16
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tone_level(hz: f32) -> (f32, f32) {
        let mut fe = FrontEnd::new();
        let mut out = std::vec::Vec::new();
        for n in 0..24_000 {
            let a = 2.0 * core::f32::consts::PI * hz * n as f32 / 12_000.0;
            if let Some(s) = fe.push((8000.0 * libm::cosf(a)) as i16) {
                out.push(s);
            }
        }
        let tail = &out[out.len() - 400..];
        let p: f32 = tail
            .iter()
            .map(|s| (s[0] as f32).powi(2) + (s[1] as f32).powi(2))
            .sum::<f32>()
            / tail.len() as f32;
        // Phase step of the baseband tone between outputs.
        let (a, b) = (tail[100], tail[101]);
        let ang = libm::atan2f(
            a[0] as f32 * b[1] as f32 - a[1] as f32 * b[0] as f32,
            a[0] as f32 * b[0] as f32 + a[1] as f32 * b[1] as f32,
        );
        (libm::sqrtf(p), ang * 750.0 / (2.0 * core::f32::consts::PI))
    }

    #[test]
    fn passband_keeps_level_and_frequency() {
        for hz in [1220.0f32, 1350.0, 1500.0, 1650.0, 1780.0] {
            let (amp, f) = tone_level(hz);
            assert!((amp - 8000.0).abs() < 200.0, "{hz}: {amp}");
            assert!((f - (hz - 1500.0)).abs() < 2.0, "{hz}: {f}");
        }
    }

    #[test]
    fn stopband_is_rejected() {
        for hz in [1000.0f32, 1060.0, 1940.0, 2300.0, 3000.0] {
            let (amp, _) = tone_level(hz);
            assert!(amp < 8000.0 * 0.001, "{hz}: {amp}");
        }
    }

    #[test]
    fn one_output_per_sixteen_inputs() {
        let mut fe = FrontEnd::new();
        let n = (0..1600).filter_map(|_| fe.push(0)).count();
        assert_eq!(n, 100);
    }
}
