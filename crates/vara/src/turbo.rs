//! The error-correcting code: a turbo code of two 8-state recursive
//! convolutional codes, punctured, each terminated with three tail steps
//! (see [`crate::format`]), and its decoder (max-log BCJR, 8 iterations,
//! extrinsic values scaled by 0.75, as vara-by-ear does).
//!
//! Coded-bit order: for each information bit `t`, the bit itself, then the
//! first code's parity if kept, then the second's if kept; then for each
//! of the three tail steps the first code's input and parity and the
//! second's input and parity; then zeros up to the frame's size.

use crate::format::TAIL_STEPS;
use crate::tables::MAX_K;

const STEPS: usize = MAX_K + TAIL_STEPS;
const NEG: f32 = -1.0e30;
const ITERATIONS: usize = 8;
const EXTRINSIC_SCALE: f32 = 0.75;

/// Next state and parity of the constituent code for (state, input).
#[inline]
const fn trellis(s: usize, u: usize) -> (usize, usize) {
    let (r0, r1, r2) = (s & 1, (s >> 1) & 1, (s >> 2) & 1);
    let fb = u ^ r0 ^ r1;
    (r1 | (r2 << 1) | (fb << 2), fb ^ r2 ^ r0)
}

/// Whether information step `t` keeps the first (`second` false) or second
/// code's parity bit, with puncturing period `p`.
#[inline]
fn kept(t: usize, p: usize, second: bool) -> bool {
    p <= 1 || t % p == if second { p / 2 } else { 0 }
}

/// Encode `info` (k bits, one per byte) into `coded` (coded-bit order, see
/// the module comment). Returns the number of bits written before the
/// zeros, or None if `perm` or `coded` is too short.
pub fn encode(info: &[u8], perm: &[u16], period: usize, coded: &mut [u8]) -> Option<usize> {
    let k = info.len();
    if perm.len() < k || k > MAX_K {
        return None;
    }
    let mut s1 = [0u8; STEPS];
    let mut p1 = [0u8; STEPS];
    let mut s2 = [0u8; STEPS];
    let mut p2 = [0u8; STEPS];
    constituent(|t| info[t], k, &mut s1, &mut p1);
    constituent(
        |t| info.get(perm[t] as usize).copied().unwrap_or(0),
        k,
        &mut s2,
        &mut p2,
    );
    let mut at = 0;
    let mut put = |b: u8, coded: &mut [u8]| -> Option<()> {
        *coded.get_mut(at)? = b;
        at += 1;
        Some(())
    };
    for t in 0..k {
        put(s1[t], coded)?;
        if kept(t, period, false) {
            put(p1[t], coded)?;
        }
        if kept(t, period, true) {
            put(p2[t], coded)?;
        }
    }
    for j in 0..TAIL_STEPS {
        put(s1[k + j], coded)?;
        put(p1[k + j], coded)?;
        put(s2[k + j], coded)?;
        put(p2[k + j], coded)?;
    }
    let used = at;
    coded[used..].fill(0);
    Some(used)
}

fn constituent(
    input: impl Fn(usize) -> u8,
    k: usize,
    sys: &mut [u8; STEPS],
    par: &mut [u8; STEPS],
) {
    let mut s = 0usize;
    for t in 0..k + TAIL_STEPS {
        let u = if t < k {
            (input(t) & 1) as usize
        } else {
            (s & 1) ^ ((s >> 1) & 1)
        };
        let (n, p) = trellis(s, u);
        sys[t] = u as u8;
        par[t] = p as u8;
        s = n;
    }
}

/// Decoder working memory (about 10 kB for the 500 Hz levels).
pub struct Turbo {
    alpha: [[f32; 8]; STEPS + 1],
    sys: [f32; STEPS],
    par1: [f32; STEPS],
    par2: [f32; STEPS],
    sys2: [f32; STEPS],
    prior: [f32; STEPS],
    ext: [f32; STEPS],
    out1: [f32; STEPS],
    out2: [f32; STEPS],
}

impl Turbo {
    pub const fn new() -> Self {
        Turbo {
            alpha: [[0.0; 8]; STEPS + 1],
            sys: [0.0; STEPS],
            par1: [0.0; STEPS],
            par2: [0.0; STEPS],
            sys2: [0.0; STEPS],
            prior: [0.0; STEPS],
            ext: [0.0; STEPS],
            out1: [0.0; STEPS],
            out2: [0.0; STEPS],
        }
    }

    /// Decode coded-bit values (positive meaning 1, in coded-bit order) to
    /// `bits` (k of them, one per byte). False if the sizes do not fit.
    pub fn decode(&mut self, coded: &[f32], perm: &[u16], period: usize, bits: &mut [u8]) -> bool {
        let k = bits.len();
        let steps = k + TAIL_STEPS;
        if k > MAX_K || perm.len() < k || perm[..k].iter().any(|&p| p as usize >= k) {
            return false;
        }
        self.sys[..steps].fill(0.0);
        self.par1[..steps].fill(0.0);
        self.par2[..steps].fill(0.0);
        let mut at = 0;
        let take = |at: &mut usize| -> Option<f32> {
            let v = coded.get(*at).copied();
            *at += 1;
            v
        };
        let mut tail2 = [0.0f32; TAIL_STEPS];
        for t in 0..k {
            let Some(v) = take(&mut at) else { return false };
            self.sys[t] = v;
            if kept(t, period, false) {
                let Some(v) = take(&mut at) else { return false };
                self.par1[t] = v;
            }
            if kept(t, period, true) {
                let Some(v) = take(&mut at) else { return false };
                self.par2[t] = v;
            }
        }
        for (j, t2) in tail2.iter_mut().enumerate() {
            let (Some(a), Some(b), Some(c), Some(d)) =
                (take(&mut at), take(&mut at), take(&mut at), take(&mut at))
            else {
                return false;
            };
            self.sys[k + j] = a;
            self.par1[k + j] = b;
            *t2 = c;
            self.par2[k + j] = d;
        }
        for (s2, &p) in self.sys2[..k].iter_mut().zip(perm) {
            *s2 = self.sys[p as usize];
        }
        self.sys2[k..steps].copy_from_slice(&tail2);
        self.ext[..k].fill(0.0);
        for _ in 0..ITERATIONS {
            self.prior[..k].copy_from_slice(&self.ext[..k]);
            self.prior[k..steps].fill(0.0);
            siso(
                &mut self.alpha,
                &self.sys[..steps],
                &self.par1[..steps],
                &self.prior[..steps],
                &mut self.out1[..steps],
            );
            // Hand the first decoder's new information to the second, in its order.
            for (j, &p) in perm.iter().enumerate().take(k) {
                let t = p as usize;
                self.prior[j] = EXTRINSIC_SCALE * (self.out1[t] - self.sys[t] - self.ext[t]);
            }
            self.prior[k..steps].fill(0.0);
            siso(
                &mut self.alpha,
                &self.sys2[..steps],
                &self.par2[..steps],
                &self.prior[..steps],
                &mut self.out2[..steps],
            );
            for (j, &p) in perm.iter().enumerate().take(k) {
                let t = p as usize;
                self.ext[t] = EXTRINSIC_SCALE * (self.out2[j] - self.sys2[j] - self.prior[j]);
            }
        }
        for (&o, &p) in self.out2[..k].iter().zip(perm) {
            bits[p as usize] = (o > 0.0) as u8;
        }
        true
    }
}

impl Default for Turbo {
    fn default() -> Self {
        Self::new()
    }
}

/// Max-log BCJR over one terminated constituent code: `out[t]` is the full
/// value of step `t`'s input bit.
fn siso(
    alpha: &mut [[f32; 8]; STEPS + 1],
    sys: &[f32],
    par: &[f32],
    prior: &[f32],
    out: &mut [f32],
) {
    let steps = sys.len();
    alpha[0] = [NEG; 8];
    alpha[0][0] = 0.0;
    for t in 0..steps {
        let one = sys[t] + prior[t];
        let mut next = [NEG; 8];
        for (s, &a) in alpha[t].iter().enumerate() {
            if a <= NEG * 0.5 {
                continue;
            }
            for u in 0..2 {
                let (n, p) = trellis(s, u);
                let v = a + u as f32 * one + p as f32 * par[t];
                if v > next[n] {
                    next[n] = v;
                }
            }
        }
        alpha[t + 1] = next;
    }
    let mut beta = [NEG; 8];
    beta[0] = 0.0;
    for t in (0..steps).rev() {
        let one = sys[t] + prior[t];
        let mut new = [NEG; 8];
        let mut best = [NEG; 2];
        for s in 0..8 {
            for (u, b) in best.iter_mut().enumerate() {
                let (n, p) = trellis(s, u);
                let through = u as f32 * one + p as f32 * par[t] + beta[n];
                if through > new[s] {
                    new[s] = through;
                }
                let total = alpha[t][s] + through;
                if total > *b {
                    *b = total;
                }
            }
        }
        beta = new;
        out[t] = best[1] - best[0];
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::format::{coded_bits, info_bits, puncture_period, ROWS_500};
    use crate::rng::Rnd;
    use crate::tables::{permutation, Seen};

    fn noise(r: &mut Rnd) -> f32 {
        // Sum of uniforms: roughly Gaussian, unit variance.
        let mut s = 0.0;
        for _ in 0..12 {
            s += r.draw(65535) as f32 / 65535.0;
        }
        s - 6.0
    }

    #[test]
    fn encoder_output_fits_each_frame() {
        for row in [&ROWS_500[0], &ROWS_500[1], &ROWS_500[2], &ROWS_500[14]] {
            let (n, k) = (coded_bits(row) as usize, info_bits(row) as usize);
            let p = puncture_period(row.rate).unwrap_or(1) as usize;
            let mut perm = [0u16; MAX_K];
            let mut seen = Seen::new();
            assert!(permutation(&mut Rnd::at(77), k, &mut seen, Some(&mut perm)));
            let info: std::vec::Vec<u8> = (0..k).map(|i| ((i * 7 + 3) % 5 < 2) as u8).collect();
            let mut coded = [9u8; 700];
            let used = encode(&info, &perm, p, &mut coded[..n]);
            assert!(used.is_some_and(|u| u <= n), "{row:?}");
        }
    }

    #[test]
    fn decodes_through_noise_that_breaks_hard_decisions() {
        let row = &ROWS_500[2]; // rate 1/2, punctured
        let (n, k) = (coded_bits(row) as usize, info_bits(row) as usize);
        let p = puncture_period(row.rate).unwrap_or(1) as usize;
        let mut perm = [0u16; MAX_K];
        let mut seen = Seen::new();
        assert!(permutation(
            &mut Rnd::at(1234),
            k,
            &mut seen,
            Some(&mut perm)
        ));
        let mut r = Rnd::at(99);
        let mut t = Turbo::new();
        let mut good = 0;
        for trial in 0..20 {
            let info: std::vec::Vec<u8> = (0..k).map(|_| r.draw(2) as u8).collect();
            let mut coded = [0u8; 700];
            assert!(encode(&info, &perm, p, &mut coded[..n]).is_some());
            // Eb/N0 about 3 dB at rate 1/2: hard decisions get a few percent wrong.
            let sigma = 0.7f32;
            let mut hard_errors = 0;
            let llr: std::vec::Vec<f32> = coded[..n]
                .iter()
                .map(|&b| {
                    let v = (2.0 * b as f32 - 1.0) + sigma * noise(&mut r);
                    hard_errors += ((v > 0.0) as u8 != b) as u32;
                    v
                })
                .collect();
            assert!(hard_errors > 0, "trial {trial}");
            let mut out = [0u8; MAX_K];
            assert!(t.decode(&llr, &perm, p, &mut out[..k]));
            good += (out[..k] == info[..]) as u32;
        }
        assert!(good >= 19, "{good} of 20");
    }

    #[test]
    fn rejects_bad_sizes() {
        let mut t = Turbo::new();
        let perm = [0u16, 1, 2];
        let mut bits = [0u8; 4];
        assert!(!t.decode(&[0.0; 30], &perm, 1, &mut bits));
        let mut bits = [0u8; 3];
        assert!(!t.decode(&[0.0; 5], &perm, 1, &mut bits));
        assert!(t.decode(&[0.0; 30], &perm, 1, &mut bits));
    }
}
