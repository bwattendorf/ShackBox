//! Test-only SELCAL signal generator and helpers. Not part of the crate.
//!
//! The encoder here is written only to exercise the decoder; it is not a
//! transmitter and nothing in the crate keys a radio. All call signs,
//! codes and data are made up.

use selcal::Alphabet;
use std::f64::consts::PI;

/// A deterministic xorshift64* stream for reproducible noise.
pub struct Rng(u64);

impl Rng {
    pub fn new(seed: u64) -> Self {
        Rng(seed | 1)
    }
    pub fn next_u64(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        self.0 = x;
        x.wrapping_mul(0x2545F491_4F6CDD1D)
    }
    /// Uniform in [-1, 1).
    pub fn uniform(&mut self) -> f64 {
        (self.next_u64() >> 11) as f64 / (1u64 << 53) as f64 * 2.0 - 1.0
    }
    /// Standard normal (Box-Muller).
    pub fn normal(&mut self) -> f64 {
        let u1 = ((self.next_u64() >> 11) as f64 / (1u64 << 53) as f64).max(1e-12);
        let u2 = (self.next_u64() >> 11) as f64 / (1u64 << 53) as f64;
        (-2.0 * u1.ln()).sqrt() * (2.0 * PI * u2).cos()
    }
}

/// Timing for a generated transmission, in seconds.
#[derive(Clone, Copy)]
pub struct Timing {
    pub lead_s: f64,
    pub pulse_s: f64,
    pub gap_s: f64,
    pub tail_s: f64,
}

impl Default for Timing {
    fn default() -> Self {
        // The standard: pulse 1.0 s, gap 0.2 s.
        Timing {
            lead_s: 0.3,
            pulse_s: 1.0,
            gap_s: 0.2,
            tail_s: 0.3,
        }
    }
}

fn append_tone_pair(out: &mut Vec<i16>, f1: f64, f2: f64, amp: f64, secs: f64, rate: u32) {
    let n = (secs * rate as f64) as usize;
    let base = out.len();
    for k in 0..n {
        let t = (base + k) as f64 / rate as f64;
        let s = amp * ((2.0 * PI * f1 * t).sin() + (2.0 * PI * f2 * t).sin());
        out.push(clamp(s));
    }
}

fn append_silence(out: &mut Vec<i16>, secs: f64, rate: u32) {
    let n = (secs * rate as f64) as usize;
    for _ in 0..n {
        out.push(0);
    }
}

fn clamp(s: f64) -> i16 {
    if s > 32767.0 {
        32767
    } else if s < -32768.0 {
        -32768
    } else {
        s as i16
    }
}

/// Generate a SELCAL transmission for `code` (four designation chars) at
/// `rate` Hz, each tone at amplitude `amp`, with the given timing.
pub fn tx(alpha: Alphabet, code: &[u8; 4], amp: f64, t: Timing, rate: u32) -> Vec<i16> {
    let idx: Vec<usize> = code
        .iter()
        .map(|&c| alpha.index_of(c).expect("code char in alphabet"))
        .collect();
    let f: Vec<f64> = idx
        .iter()
        .map(|&i| alpha.freq_hz(i).unwrap() as f64)
        .collect();
    let mut out = Vec::new();
    append_silence(&mut out, t.lead_s, rate);
    append_tone_pair(&mut out, f[0], f[1], amp, t.pulse_s, rate);
    append_silence(&mut out, t.gap_s, rate);
    append_tone_pair(&mut out, f[2], f[3], amp, t.pulse_s, rate);
    append_silence(&mut out, t.tail_s, rate);
    out
}

/// Add white Gaussian noise of standard deviation `sigma` (in i16 units).
pub fn add_noise(sig: &mut [i16], sigma: f64, rng: &mut Rng) {
    for s in sig.iter_mut() {
        let v = *s as f64 + sigma * rng.normal();
        *s = clamp(v);
    }
}

/// Speech-like audio: a few slowly wandering formant tones in the SELCAL
/// band plus noise, with amplitude that rises and falls like syllables.
/// Never a clean, steady pair on exact SELCAL frequencies.
pub fn speech_like(secs: f64, rate: u32, rng: &mut Rng) -> Vec<i16> {
    let n = (secs * rate as f64) as usize;
    // Three formants that drift; start frequencies between the SELCAL tones.
    let mut f = [330.0f64, 770.0, 1250.0];
    let mut out = Vec::with_capacity(n);
    for k in 0..n {
        let t = k as f64 / rate as f64;
        // Drift each formant and let its amplitude pulse like syllables.
        for (j, fj) in f.iter_mut().enumerate() {
            *fj += (0.5 + 0.3 * rng.uniform()) * ((j as f64 + 1.0) * 0.001);
            if *fj > 1600.0 {
                *fj = 320.0;
            }
        }
        let env = 0.5 + 0.5 * (2.0 * PI * (3.0 + 2.0 * (t * 0.7).sin()) * t).sin();
        let voiced: f64 = f
            .iter()
            .enumerate()
            .map(|(j, &fj)| (1.0 / (j as f64 + 1.0)) * (2.0 * PI * fj * t).sin())
            .sum();
        let s = env * (5000.0 * voiced + 2500.0 * rng.normal());
        out.push(clamp(s));
    }
    out
}
