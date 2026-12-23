//! A small radix-2 complex FFT (sizes 16 to [`MAX`]) with its own
//! twiddle table, no allocation.

use core::f32::consts::PI;

/// Largest size.
pub const MAX: usize = 1024;

/// A complex number.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct C {
    pub re: f32,
    pub im: f32,
}

impl C {
    pub const ZERO: C = C { re: 0.0, im: 0.0 };
    pub const fn new(re: f32, im: f32) -> C {
        C { re, im }
    }
    pub fn scale(self, k: f32) -> C {
        C {
            re: self.re * k,
            im: self.im * k,
        }
    }
    pub fn norm2(self) -> f32 {
        self.re * self.re + self.im * self.im
    }
}

impl core::ops::Mul for C {
    type Output = C;
    fn mul(self, o: C) -> C {
        C {
            re: self.re * o.re - self.im * o.im,
            im: self.re * o.im + self.im * o.re,
        }
    }
}

impl core::ops::Add for C {
    type Output = C;
    fn add(self, o: C) -> C {
        C {
            re: self.re + o.re,
            im: self.im + o.im,
        }
    }
}

impl core::ops::Sub for C {
    type Output = C;
    fn sub(self, o: C) -> C {
        C {
            re: self.re - o.re,
            im: self.im - o.im,
        }
    }
}

/// Forward FFT of one size.
pub struct Fft {
    n: usize,
    tw: [C; MAX / 2],
}

impl Fft {
    /// An unset FFT (size 0); call [`Fft::set_size`].
    pub const fn empty() -> Fft {
        Fft {
            n: 0,
            tw: [C::ZERO; MAX / 2],
        }
    }

    /// Make an unset FFT (as [`Fft::empty`]) at `p` in place, without
    /// building its 4 kB table on the stack.
    ///
    /// # Safety
    /// `p` is valid for writes and aligned for `Fft`.
    pub(crate) unsafe fn init_at(p: *mut Fft) {
        // SAFETY: the caller's promise; zero bytes are 0.0 in every twiddle.
        unsafe {
            core::ptr::addr_of_mut!((*p).n).write(0);
            core::ptr::addr_of_mut!((*p).tw).write_bytes(0, 1);
        }
    }

    /// Set the size (a power of two, 2..=MAX); `false` if refused.
    pub fn set_size(&mut self, n: usize) -> bool {
        if !n.is_power_of_two() || !(2..=MAX).contains(&n) {
            return false;
        }
        self.n = n;
        for (k, t) in self.tw[..n / 2].iter_mut().enumerate() {
            let a = -2.0 * PI * k as f32 / n as f32;
            *t = C::new(libm::cosf(a), libm::sinf(a));
        }
        true
    }

    /// The size.
    pub fn size(&self) -> usize {
        self.n
    }

    /// In place: `x[k] = sum_n x[n] e^{-2 pi i k n / N}`. Does nothing if
    /// `x` is shorter than the size.
    pub fn run(&self, x: &mut [C]) {
        let n = self.n;
        if n < 2 || x.len() < n {
            return;
        }
        let x = &mut x[..n];
        let bits = n.trailing_zeros();
        for i in 0..n {
            let j = i.reverse_bits() >> (usize::BITS - bits);
            if j > i {
                x.swap(i, j);
            }
        }
        let mut len = 2;
        while len <= n {
            let step = n / len;
            let half = len / 2;
            let mut s = 0;
            while s < n {
                for k in 0..half {
                    let w = self.tw[k * step];
                    let a = x[s + k];
                    let b = x[s + k + half] * w;
                    x[s + k] = a + b;
                    x[s + k + half] = a - b;
                }
                s += len;
            }
            len *= 2;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn matches_the_direct_dft() {
        let mut f = Fft::empty();
        assert!(!f.set_size(48));
        assert!(!f.set_size(2048));
        for n in [16usize, 64, 256] {
            assert!(f.set_size(n));
            let mut x: Vec<C> = (0..n)
                .map(|i| C::new((i * 7 % 13) as f32 - 6.0, (i * 3 % 5) as f32))
                .collect();
            let orig = x.clone();
            f.run(&mut x);
            for (k, got) in x.iter().enumerate() {
                let mut want = C::ZERO;
                for (i, v) in orig.iter().enumerate() {
                    let a = -2.0 * core::f64::consts::PI * (k * i) as f64 / n as f64;
                    want = want + *v * C::new(a.cos() as f32, a.sin() as f32);
                }
                assert!(
                    (*got - want).norm2().sqrt() < 1e-2 * n as f32,
                    "n {n} k {k}"
                );
            }
        }
    }
}
