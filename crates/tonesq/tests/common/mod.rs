//! Test signals both test files use: random numbers, noise, levels.

use std::f32::consts::PI;

/// Small deterministic random numbers (xorshift64*).
pub struct Rng(u64);

impl Rng {
    pub fn new(seed: u64) -> Self {
        Rng(seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1)
    }
    pub fn next_u64(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        self.0 = x;
        x.wrapping_mul(0x2545_F491_4F6C_DD1D)
    }
    /// Uniform in [0, 1).
    pub fn uni(&mut self) -> f32 {
        (self.next_u64() >> 40) as f32 / (1u64 << 24) as f32
    }
    pub fn range(&mut self, a: f32, b: f32) -> f32 {
        a + (b - a) * self.uni()
    }
    /// Standard normal.
    pub fn gauss(&mut self) -> f32 {
        let u1 = self.uni().max(1e-9);
        let u2 = self.uni();
        (-2.0 * u1.ln()).sqrt() * (2.0 * PI * u2).cos()
    }
}

/// Full scale 1.0 to Q15, clipped.
pub fn to_q15(x: &[f32]) -> Vec<i16> {
    x.iter()
        .map(|v| (v * 32767.0).clamp(-32768.0, 32767.0) as i16)
        .collect()
}

/// White Gaussian noise of standard deviation `sd`.
pub fn noise(rng: &mut Rng, sd: f32, n: usize) -> Vec<f32> {
    (0..n).map(|_| sd * rng.gauss()).collect()
}

pub fn add(a: &mut [f32], b: &[f32]) {
    for (x, y) in a.iter_mut().zip(b) {
        *x += *y;
    }
}

pub fn rms(x: &[f32]) -> f32 {
    (x.iter().map(|v| v * v).sum::<f32>() / x.len().max(1) as f32).sqrt()
}
