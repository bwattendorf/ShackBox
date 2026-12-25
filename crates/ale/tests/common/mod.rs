//! A test-only ALE transmitter: words to phase-continuous 8-FSK audio with
//! optional Gaussian noise. Used only by the integration tests to make the
//! audio the receiver decodes; it is not part of the shipped library.

use ale::code::{encode, FREQ_HZ};
use ale::word::{Word, WordType};

/// A deterministic Gaussian noise source (Box-Muller over a 64-bit LCG).
pub struct Noise {
    state: u64,
    spare: Option<f32>,
}

impl Noise {
    pub fn new(seed: u64) -> Noise {
        Noise {
            state: seed.wrapping_mul(0x9E37_79B9_7F4A_7C15).wrapping_add(1),
            spare: None,
        }
    }
    fn uniform(&mut self) -> f32 {
        self.state = self
            .state
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        // top 24 bits -> (0,1)
        ((self.state >> 40) as f32 + 1.0) / (1u64 << 24) as f32
    }
    pub fn normal(&mut self) -> f32 {
        if let Some(z) = self.spare.take() {
            return z;
        }
        let u1 = self.uniform();
        let u2 = self.uniform();
        let r = (-2.0 * u1.ln()).sqrt();
        let a = core::f32::consts::TAU * u2;
        self.spare = Some(r * a.sin());
        r * a.cos()
    }
}

/// Synthesise phase-continuous 8-FSK audio for a run of words.
///
/// `lead_tones` tones of a 0-1-2-... ramp are sent first so the receiver's
/// symbol timing settles before the words. `sigma` is the standard
/// deviation of added Gaussian noise (0 for none); `amp` is the tone
/// amplitude.
pub fn ale_audio(
    words: &[(WordType, [u8; 3])],
    rate: u32,
    amp: f32,
    lead_tones: usize,
    sigma: f32,
    seed: u64,
) -> Vec<i16> {
    let l = (rate / 125) as usize;
    let mut tones: Vec<u8> = (0..lead_tones).map(|i| (i % 8) as u8).collect();
    for &(k, c) in words {
        tones.extend_from_slice(&encode(Word::to_bits(k, c)));
    }
    let mut noise = Noise::new(seed);
    let mut out = Vec::with_capacity(tones.len() * l + l);
    let mut ph = 0.0f32;
    for &t in &tones {
        let f = FREQ_HZ[t as usize] as f32;
        for _ in 0..l {
            ph += core::f32::consts::TAU * f / rate as f32;
            let s = amp * ph.sin() + sigma * noise.normal();
            out.push(s.clamp(-32767.0, 32767.0) as i16);
        }
    }
    // A little trailing noise/silence so the receiver flushes the last word.
    for _ in 0..(l * 70) {
        out.push((sigma * noise.normal()).clamp(-32767.0, 32767.0) as i16);
    }
    out
}

/// Pure Gaussian noise, no signal.
pub fn noise_only(rate: u32, secs: f32, sigma: f32, seed: u64) -> Vec<i16> {
    let n = (rate as f32 * secs) as usize;
    let mut noise = Noise::new(seed);
    (0..n)
        .map(|_| (sigma * noise.normal()).clamp(-32767.0, 32767.0) as i16)
        .collect()
}
