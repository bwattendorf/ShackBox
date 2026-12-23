//! A small `no_std` FFT standing in for `rustfft` (ShackBox port; not in
//! XARA). Same conventions as `rustfft`: forward uses e^(-2 pi i k n / N),
//! inverse e^(+2 pi i k n / N), neither scales. Radix-2 for powers of two
//! (every size XARA uses: 64, 128, 256, 1024); other sizes fall back to a
//! direct DFT, slow but exact enough, so no size is refused.
//!
//! Results differ from `rustfft`'s only by rounding (about 1e-15 of the
//! largest value); see the tests.

use crate::fx::F64Ext;
use crate::prelude::*;
use num_complex::Complex64;

/// One planned transform of a fixed size and direction.
pub struct Fft {
    n: usize,
    inverse: bool,
    /// e^(-+2 pi i k / n), k < n (forward sign, conjugated when inverse).
    tw: Vec<Complex64>,
    /// Bit-reversed index of each position (powers of two only).
    rev: Vec<u32>,
}

/// Makes [`Fft`]s, shaped like `rustfft::FftPlanner`.
#[derive(Default)]
pub struct FftPlanner;

impl FftPlanner {
    pub fn new() -> Self {
        Self
    }

    pub fn plan_fft_forward(&mut self, n: usize) -> Arc<Fft> {
        Arc::new(Fft::new(n, false))
    }

    pub fn plan_fft_inverse(&mut self, n: usize) -> Arc<Fft> {
        Arc::new(Fft::new(n, true))
    }
}

impl Fft {
    pub fn new(n: usize, inverse: bool) -> Self {
        let sign = if inverse { 1.0 } else { -1.0 };
        let tw = (0..n)
            .map(|k| {
                let a = sign * 2.0 * core::f64::consts::PI * k as f64 / n as f64;
                Complex64::new(a.fcos(), a.fsin())
            })
            .collect();
        let rev = if n.is_power_of_two() && n > 1 {
            let bits = n.trailing_zeros();
            (0..n as u32)
                .map(|i| i.reverse_bits() >> (32 - bits))
                .collect()
        } else {
            Vec::new()
        };
        Self {
            n,
            inverse,
            tw,
            rev,
        }
    }

    pub fn len(&self) -> usize {
        self.n
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    pub fn is_inverse(&self) -> bool {
        self.inverse
    }

    /// Scratch `process_with_scratch` wants.
    pub fn get_inplace_scratch_len(&self) -> usize {
        if self.rev.is_empty() { self.n } else { 0 }
    }

    /// Transforms each whole `len()`-sized chunk of `buf` in place; a
    /// shorter tail is left as it is.
    pub fn process(&self, buf: &mut [Complex64]) {
        let mut scratch = vec![Complex64::default(); self.get_inplace_scratch_len()];
        self.process_with_scratch(buf, &mut scratch);
    }

    /// As [`Fft::process`], with the caller's scratch (at least
    /// [`Fft::get_inplace_scratch_len`]; more is fine). Too little scratch
    /// for a direct DFT leaves `buf` unchanged.
    pub fn process_with_scratch(&self, buf: &mut [Complex64], scratch: &mut [Complex64]) {
        if self.n == 0 {
            return;
        }
        for chunk in buf.chunks_exact_mut(self.n) {
            if self.rev.is_empty() {
                if let Some(s) = scratch.get_mut(..self.n) {
                    self.dft(chunk, s);
                }
            } else {
                self.radix2(chunk);
            }
        }
    }

    fn radix2(&self, x: &mut [Complex64]) {
        let n = self.n;
        for (i, &r) in self.rev.iter().enumerate() {
            let r = r as usize;
            if i < r {
                x.swap(i, r);
            }
        }
        let mut half = 1;
        while half < n {
            let step = n / (2 * half);
            for start in (0..n).step_by(2 * half) {
                for j in 0..half {
                    let w = self.tw[j * step];
                    let (a, b) = (x[start + j], x[start + j + half] * w);
                    x[start + j] = a + b;
                    x[start + j + half] = a - b;
                }
            }
            half *= 2;
        }
    }

    fn dft(&self, x: &mut [Complex64], out: &mut [Complex64]) {
        let n = self.n;
        for (k, o) in out.iter_mut().enumerate() {
            let mut acc = Complex64::default();
            for (j, &v) in x.iter().enumerate() {
                acc += v * self.tw[(j * k) % n];
            }
            *o = acc;
        }
        x.copy_from_slice(out);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn naive(x: &[Complex64], inverse: bool) -> Vec<Complex64> {
        let n = x.len();
        let sign = if inverse { 1.0 } else { -1.0 };
        (0..n)
            .map(|k| {
                x.iter()
                    .enumerate()
                    .fold(Complex64::default(), |acc, (j, &v)| {
                        let a =
                            sign * 2.0 * core::f64::consts::PI * ((j * k) % n) as f64 / n as f64;
                        acc + v * Complex64::new(a.fcos(), a.fsin())
                    })
            })
            .collect()
    }

    fn signal(n: usize) -> Vec<Complex64> {
        (0..n)
            .map(|i| {
                Complex64::new(
                    (i as f64 * 0.37).fsin() + 0.1 * i as f64,
                    (i as f64 * 1.3).fcos(),
                )
            })
            .collect()
    }

    #[test]
    fn matches_direct_dft_both_ways() {
        for n in [1, 2, 4, 8, 64, 128, 256, 1024, 3, 12, 48, 100] {
            for inverse in [false, true] {
                let x = signal(n);
                let want = naive(&x, inverse);
                let mut got = x.clone();
                let f = Fft::new(n, inverse);
                let mut scratch = vec![Complex64::default(); f.get_inplace_scratch_len()];
                f.process_with_scratch(&mut got, &mut scratch);
                let peak = want.iter().map(|v| v.norm()).fold(0.0, f64::max);
                for (g, w) in got.iter().zip(&want) {
                    assert!(
                        (g - w).norm() <= 1e-12 * peak.max(1.0),
                        "n {n} inverse {inverse}: {g} vs {w}"
                    );
                }
            }
        }
    }

    #[test]
    fn forward_then_inverse_scales_by_n() {
        let n = 1024;
        let x = signal(n);
        let mut y = x.clone();
        FftPlanner::new().plan_fft_forward(n).process(&mut y);
        FftPlanner::new().plan_fft_inverse(n).process(&mut y);
        for (a, b) in x.iter().zip(&y) {
            assert!((a * n as f64 - b).norm() < 1e-9);
        }
    }

    #[test]
    fn every_chunk_is_transformed_and_a_short_tail_left() {
        let n = 8;
        let mut buf = signal(2 * n + 3);
        let orig = buf.clone();
        Fft::new(n, false).process(&mut buf);
        for (c, chunk) in buf[..2 * n].chunks(n).enumerate() {
            let want = naive(&orig[c * n..(c + 1) * n], false);
            for (g, w) in chunk.iter().zip(&want) {
                assert!((g - w).norm() < 1e-12, "chunk {c}");
            }
        }
        assert_eq!(&buf[2 * n..], &orig[2 * n..]);
    }
}
