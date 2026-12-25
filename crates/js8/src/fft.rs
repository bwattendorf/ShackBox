//! A mixed-radix (4, 2, 3, 5) Stockham FFT in buffers the caller lends.
//!
//! JS8's transforms are twice a symbol: 3840 (Normal), 2400 (Fast), 1200
//! (Turbo), 7680 (Slow), 768 (Ultra) points, all of the form
//! 2^a 3^b 5^c. Each stage of radix `p` takes `x` to `y` (self-sorting, no
//! bit reversal), the next stage back; the twiddles are one table of the
//! `n` roots of unity. Our own code.

/// Most stages (7680 = 4^4 * 2 * 3 * 5 needs 7).
const MAX_STAGES: usize = 16;

/// The plan of an `n`-point transform.
#[derive(Clone, Copy, Debug)]
pub struct Plan {
    n: usize,
    radix: [u8; MAX_STAGES],
    stages: usize,
}

impl Plan {
    /// The plan for `n` points, if `n` is a product of 2, 3 and 5.
    pub fn new(n: usize) -> Option<Plan> {
        if n < 2 {
            return None;
        }
        let mut radix = [0u8; MAX_STAGES];
        let mut stages = 0;
        let mut r = n;
        for p in [4usize, 2, 3, 5] {
            while r.is_multiple_of(p) {
                if stages == MAX_STAGES {
                    return None;
                }
                radix[stages] = p as u8;
                stages += 1;
                r /= p;
            }
        }
        if r != 1 {
            return None;
        }
        Some(Plan { n, radix, stages })
    }

    pub fn len(&self) -> usize {
        self.n
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    /// Fill the twiddle table (`2n` floats: cos, sin of `-2 pi k / n`).
    pub fn twiddles(&self, tw: &mut [f32]) {
        let n = self.n;
        for k in 0..n.min(tw.len() / 2) {
            let a = -2.0 * core::f64::consts::PI * k as f64 / n as f64;
            tw[2 * k] = libm::cos(a) as f32;
            tw[2 * k + 1] = libm::sin(a) as f32;
        }
    }

    /// Transform `x` (`2n` floats, re/im interleaved) in place, using `y`
    /// (`2n` floats) as scratch and `tw` from [`twiddles`](Self::twiddles).
    /// Nothing happens if a slice is too short.
    pub fn run(&self, x: &mut [f32], y: &mut [f32], tw: &[f32]) {
        let n = self.n;
        if x.len() < 2 * n || y.len() < 2 * n || tw.len() < 2 * n {
            return;
        }
        let (mut src, mut dst) = (&mut x[..2 * n], &mut y[..2 * n]);
        let mut in_x = true;
        let mut s = 1; // product of the radices done
        let mut len = n; // the sub-transform length still to do
        for st in 0..self.stages {
            let p = self.radix[st] as usize;
            let m = len / p;
            // Roots of the stage's length and of the radix, as strides into
            // the n-point table.
            let w_len = n / len;
            let w_p = n / p;
            for q in 0..m {
                for t in 0..s {
                    let mut a = [(0.0f32, 0.0f32); 5];
                    for (k, ak) in a.iter_mut().enumerate().take(p) {
                        let i = 2 * (t + s * (q + k * m));
                        *ak = (src[i], src[i + 1]);
                    }
                    for j in 0..p {
                        let (mut br, mut bi) = (0.0f32, 0.0f32);
                        for (k, &(ar, ai)) in a.iter().enumerate().take(p) {
                            let w = ((j * k) % p) * w_p;
                            let (wr, wi) = (tw[2 * w], tw[2 * w + 1]);
                            br += ar * wr - ai * wi;
                            bi += ar * wi + ai * wr;
                        }
                        let w = (j * q * w_len) % n;
                        let (wr, wi) = (tw[2 * w], tw[2 * w + 1]);
                        let o = 2 * (t + s * (p * q + j));
                        dst[o] = br * wr - bi * wi;
                        dst[o + 1] = br * wi + bi * wr;
                    }
                }
            }
            core::mem::swap(&mut src, &mut dst);
            in_x = !in_x;
            s *= p;
            len = m;
        }
        if !in_x {
            // The result is in y: copy it home.
            dst.copy_from_slice(src);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn check(n: usize) {
        let plan = Plan::new(n).unwrap();
        let mut tw = vec![0.0f32; 2 * n];
        plan.twiddles(&mut tw);
        let x: Vec<(f64, f64)> = (0..n)
            .map(|i| {
                let t = i as f64;
                (
                    (t * 0.37).sin() + ((i * 7919) % 101) as f64 / 101.0 - 0.5,
                    (i % 13) as f64 * 0.1,
                )
            })
            .collect();
        let mut buf: Vec<f32> = x.iter().flat_map(|&(a, b)| [a as f32, b as f32]).collect();
        let mut y = vec![0.0f32; 2 * n];
        plan.run(&mut buf, &mut y, &tw);
        let mut worst = 0.0f64;
        let mut scale = 0.0f64;
        for k in (0..n).step_by(7).chain([0, 1, n - 1]) {
            let (mut sr, mut si) = (0.0f64, 0.0f64);
            for (i, (a, b)) in x.iter().enumerate() {
                let ang = -2.0 * std::f64::consts::PI * ((i * k) % n) as f64 / n as f64;
                sr += a * ang.cos() - b * ang.sin();
                si += a * ang.sin() + b * ang.cos();
            }
            let e =
                ((buf[2 * k] as f64 - sr).powi(2) + (buf[2 * k + 1] as f64 - si).powi(2)).sqrt();
            worst = worst.max(e);
            scale = scale.max((sr * sr + si * si).sqrt());
        }
        assert!(
            worst < 1e-4 * scale.max(1.0) * (n as f64).log2(),
            "{n}: worst {worst} of {scale}"
        );
    }

    #[test]
    fn every_js8_size_matches_a_direct_transform() {
        for n in [3840, 2400, 1200, 7680, 768, 2, 3, 5, 60] {
            check(n);
        }
    }

    #[test]
    fn sizes_with_other_factors_have_no_plan() {
        assert!(Plan::new(7 * 64).is_none());
        assert!(Plan::new(1).is_none());
        assert!(Plan::new(0).is_none());
    }
}
