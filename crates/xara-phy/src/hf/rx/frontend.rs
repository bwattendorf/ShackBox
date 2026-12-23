use crate::dsp::{Track, kaiser_lowpass};
use crate::ofdm::FS;
use crate::prelude::*;
use core::f64::consts::PI;
use num_complex::Complex64;

pub struct FrontEnd {
    h1: Vec<f64>,
    h2: Vec<f64>,
    n_in: i64,
    z: Taps,
    stage1_next: i64,
    u: Taps,
    out_next: i64,
    mix: [Complex64; 32],
}

/// What XARA's front-end tracks kept (up to twice this).
const KEEP: usize = 8192;

/// A filter's input. XARA kept up to 16 384 samples of each stage's input
/// (256 kB each) and filtered a call's worth at a time. ShackBox port:
/// each output is made as soon as its last input arrives, so only a
/// filter's length of input is held; XARA's track start is still counted
/// (its trimming rule), so an input it had dropped is still left out.
struct Taps {
    held: Track<Complex64>,
    /// XARA's track range.
    base: i64,
    end: i64,
}

impl Taps {
    fn new(taps: usize) -> Self {
        Self {
            held: Track::exact(taps),
            base: 0,
            end: 0,
        }
    }

    /// Counts `n` more inputs into XARA's range, as its append did.
    fn count(&mut self, n: usize) {
        self.end += n as i64;
        if (self.end - self.base) as usize > 2 * KEEP {
            self.base = self.end - KEEP as i64;
        }
    }

    fn push(&mut self, v: Complex64) {
        let end = self.held.end();
        self.held.append(end, [v]);
    }

    fn fir(&self, h: &[f64], start: i64) -> Complex64 {
        let mut acc = Complex64::default();
        for (i, &c) in h.iter().enumerate() {
            let n = start + i as i64;
            if n >= self.base {
                acc += *self.held.at(n) * c;
            }
        }
        acc
    }
}

const N1: usize = 33;
const N2: usize = 273;
const D1: i64 = (N1 as i64 - 1) / 2;
const D2: i64 = (N2 as i64 - 1) / 2;

impl Default for FrontEnd {
    fn default() -> Self {
        Self::new()
    }
}

impl FrontEnd {
    pub fn new() -> Self {
        Self {
            h1: kaiser_lowpass(N1, 6000.0, FS, 5.65),
            h2: kaiser_lowpass(N2, 1520.0, FS / 4.0, 5.65),
            n_in: 0,
            z: Taps::new(N1),
            stage1_next: 0,
            u: Taps::new(N2),
            out_next: 0,
            mix: core::array::from_fn(|n| Complex64::from_polar(1.0, -PI * n as f64 / 16.0)),
        }
    }

    /// XARA appended the whole call's input, then filtered stage 1 over
    /// it, appended that, then filtered stage 2. Here each output is made
    /// when its last input arrives (an output reads no later input), with
    /// the ranges XARA's tracks had after their appends.
    pub fn process(&mut self, x: &[f64]) -> (i64, Vec<Complex64>) {
        let n0 = self.n_in;
        self.n_in += x.len() as i64;
        self.z.count(x.len());
        let k_hi = (self.n_in - 1 - D1).div_euclid(4);
        let k0 = self.stage1_next;
        if k_hi >= k0 {
            self.u.count((k_hi + 1 - k0) as usize);
        }
        let m_hi = (k_hi.max(k0 - 1) - D2).div_euclid(4);
        let m0 = self.out_next;
        let mut b3 = Vec::with_capacity(usize::try_from(m_hi + 1 - m0).unwrap_or(0));
        for (i, &v) in x.iter().enumerate() {
            let n = n0 + i as i64;
            self.z.push(self.mix[n.rem_euclid(32) as usize] * v);
            // Stage 1 output k reads inputs up to 4k + D1.
            if (n - D1).rem_euclid(4) != 0 {
                continue;
            }
            let k = (n - D1).div_euclid(4);
            if k < self.stage1_next || k > k_hi {
                continue;
            }
            self.u.push(self.z.fir(&self.h1, 4 * k - D1));
            self.stage1_next = k + 1;
            // Stage 2 output m reads stage 1 up to 4m + D2.
            if (k - D2).rem_euclid(4) != 0 {
                continue;
            }
            let m = (k - D2).div_euclid(4);
            if m >= m0 && m <= m_hi {
                b3.push(self.u.fir(&self.h2, 4 * m - D2) * if m % 2 == 1 { -2.0 } else { 2.0 });
            }
        }
        if m_hi >= m0 {
            self.out_next = m_hi + 1;
        }
        (m0, b3)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// XARA's front end, with its whole tracks.
    struct Xara {
        n_in: i64,
        z: Track<Complex64>,
        stage1_next: i64,
        u: Track<Complex64>,
        out_next: i64,
    }

    fn fir(t: &Track<Complex64>, h: &[f64], start: i64) -> Complex64 {
        let mut acc = Complex64::default();
        for (i, &c) in h.iter().enumerate() {
            let n = start + i as i64;
            if n >= t.base {
                acc += *t.at(n) * c;
            }
        }
        acc
    }

    impl Xara {
        fn process(&mut self, f: &FrontEnd, x: &[f64]) -> (i64, Vec<Complex64>) {
            let n0 = self.n_in;
            self.n_in += x.len() as i64;
            let z = x
                .iter()
                .enumerate()
                .map(|(i, &v)| f.mix[((n0 + i as i64) % 32) as usize] * v);
            let end = self.z.end();
            self.z.append(end, z);
            let k_hi = (self.n_in - 1 - D1).div_euclid(4);
            if k_hi >= self.stage1_next {
                let u: Vec<Complex64> = (self.stage1_next..=k_hi)
                    .map(|k| fir(&self.z, &f.h1, 4 * k - D1))
                    .collect();
                self.u.append(self.stage1_next, u);
                self.stage1_next = k_hi + 1;
            }
            let m_hi = (self.stage1_next - 1 - D2).div_euclid(4);
            let m0 = self.out_next;
            if m_hi < m0 {
                return (m0, Vec::new());
            }
            let b3 = (m0..=m_hi)
                .map(|m| fir(&self.u, &f.h2, 4 * m - D2) * if m % 2 == 1 { -2.0 } else { 2.0 })
                .collect();
            self.out_next = m_hi + 1;
            (m0, b3)
        }
    }

    #[test]
    fn sample_by_sample_filters_match_xaras_to_the_bit() {
        let mut seed = 5u32;
        let mut rnd = move || {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
            f64::from(seed >> 8) / f64::from(1u32 << 24) - 0.5
        };
        let mut f = FrontEnd::new();
        let mut x = Xara {
            n_in: 0,
            z: Track::new(KEEP),
            stage1_next: 0,
            u: Track::new(KEEP),
            out_next: 0,
        };
        // Calls of 0 to 300 000 samples: past both tracks' trims (z at
        // 16 384 inputs, u at 65 536), where XARA dropped filter inputs.
        let mut outputs = 0;
        for (i, n) in [
            0, 1, 3, 16, 17, 480, 4800, 20_000, 7, 70_000, 960, 300_000, 33, 4096, 1, 12_000,
        ]
        .into_iter()
        .enumerate()
        {
            let a: Vec<f64> = (0..n).map(|_| rnd()).collect();
            let (m0, y) = f.process(&a);
            let (w0, w) = x.process(&f, &a);
            assert_eq!(m0, w0, "call {i}");
            assert_eq!(y.len(), w.len(), "call {i}");
            for (k, (p, q)) in y.iter().zip(&w).enumerate() {
                assert!(
                    p.re.to_bits() == q.re.to_bits() && p.im.to_bits() == q.im.to_bits(),
                    "call {i} out {k}"
                );
            }
            outputs += y.len();
        }
        assert!(outputs > 25_000);
    }
}
