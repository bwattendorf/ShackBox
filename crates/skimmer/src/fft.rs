//! A small in-place radix-2 FFT, N = 1024, with its twiddle table.

pub const N: usize = 1024;
const LOG2N: u32 = 10;

pub struct Fft {
    /// cos and sin of 2 pi k / N, k < N/2.
    cos: [f32; N / 2],
    sin: [f32; N / 2],
}

impl Fft {
    pub const fn new() -> Self {
        Fft {
            cos: [0.0; N / 2],
            sin: [0.0; N / 2],
        }
    }

    pub fn init(&mut self) {
        for k in 0..N / 2 {
            let a = 2.0 * core::f64::consts::PI * k as f64 / N as f64;
            self.cos[k] = libm::cos(a) as f32;
            self.sin[k] = libm::sin(a) as f32;
        }
    }

    /// cos(2 pi n / N) for any n < N.
    fn cos_any(&self, n: usize) -> f32 {
        if n < N / 2 {
            self.cos[n]
        } else {
            -self.cos[n - N / 2]
        }
    }

    /// The Hann window's value at sample `n` of `N`.
    pub fn hann(&self, n: usize) -> f32 {
        0.5 - 0.5 * self.cos_any(n % N)
    }

    /// Sum of the Hann window's squares over N samples.
    pub const HANN_POWER: f32 = 3.0 * N as f32 / 8.0;

    /// Forward transform in place.
    pub fn forward(&self, re: &mut [f32; N], im: &mut [f32; N]) {
        for i in 0..N {
            let j = (i as u32).reverse_bits() >> (32 - LOG2N);
            let j = j as usize;
            if j > i {
                re.swap(i, j);
                im.swap(i, j);
            }
        }
        let mut len = 2;
        while len <= N {
            let step = N / len;
            for start in (0..N).step_by(len) {
                for k in 0..len / 2 {
                    let (c, s) = (self.cos[k * step], -self.sin[k * step]);
                    let (a, b) = (start + k, start + k + len / 2);
                    let tr = re[b] * c - im[b] * s;
                    let ti = re[b] * s + im[b] * c;
                    re[b] = re[a] - tr;
                    im[b] = im[a] - ti;
                    re[a] += tr;
                    im[a] += ti;
                }
            }
            len *= 2;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn matches_a_direct_dft() {
        let mut f = Fft::new();
        f.init();
        let mut re = [0.0f32; N];
        let mut im = [0.0f32; N];
        for (i, r) in re.iter_mut().enumerate() {
            *r = libm::sinf(0.37 * i as f32) + 0.5 * libm::cosf(1.9 * i as f32 + 0.3);
        }
        let x = re;
        f.forward(&mut re, &mut im);
        for k in [0usize, 1, 60, 61, 302, 511, 700] {
            let (mut sr, mut si) = (0.0f64, 0.0f64);
            for (n, &v) in x.iter().enumerate() {
                let a = -2.0 * core::f64::consts::PI * (k * n) as f64 / N as f64;
                sr += v as f64 * a.cos();
                si += v as f64 * a.sin();
            }
            assert!((re[k] as f64 - sr).abs() < 0.05, "bin {k} re");
            assert!((im[k] as f64 - si).abs() < 0.05, "bin {k} im");
        }
    }

    #[test]
    fn hann_window_is_symmetric_and_zero_at_the_ends() {
        let mut f = Fft::new();
        f.init();
        assert!(f.hann(0).abs() < 1e-6);
        assert!((f.hann(N / 2) - 1.0).abs() < 1e-6);
        for n in 1..N {
            assert!((f.hann(n) - f.hann(N - n)).abs() < 1e-5);
        }
        let p: f32 = (0..N).map(|n| f.hann(n) * f.hann(n)).sum();
        assert!((p - Fft::HANN_POWER).abs() < 0.01);
    }
}
