//! Ordered statistics decoding of the (174,87) code, order 2: the last try
//! for a candidate belief propagation could not decode. Ported from
//! JS8Core's `ordered_statistics_decode` in `src/decoder/ldpc.cpp` (MIT;
//! see `LICENSE-js8core`), without its order 3 and 4 searches. Method: Lin
//! and Costello, "Error Control Coding", 2nd ed., 2004.
//!
//! The generator's rows are reduced over the 87 most reliable independent
//! positions; candidates re-encode the hard decisions there with up to two
//! flips, and the one with the smallest discrepancy (the sum of |llr| over
//! the bits that disagree with the hard decisions) wins. It always returns
//! its closest codeword, so the caller must judge it ([`Osd`]) before the
//! CRC.

use crate::code::{K, N, PARITY};

const WORDS: usize = N.div_ceil(64);

#[derive(Clone, Copy, PartialEq, Eq, Default)]
struct Row([u64; WORDS]);

impl Row {
    fn set(&mut self, k: usize) {
        self.0[k / 64] |= 1 << (k % 64);
    }
    fn test(&self, k: usize) -> bool {
        (self.0[k / 64] >> (k % 64)) & 1 != 0
    }
    fn xor(mut self, o: &Row) -> Row {
        for (a, b) in self.0.iter_mut().zip(o.0) {
            *a ^= b;
        }
        self
    }
}

/// Generator row `r`: payload bit `r` sets its own position `K + r` and the
/// parity bits whose rows hold it.
const fn generator() -> [Row; K] {
    let mut rows = [Row([0; WORDS]); K];
    let mut r = 0;
    while r < K {
        let mut p = 0;
        while p < K {
            if (PARITY[p][r / 8] >> (7 - r % 8)) & 1 != 0 {
                rows[r].0[p / 64] |= 1 << (p % 64);
            }
            p += 1;
        }
        let k = K + r;
        rows[r].0[k / 64] |= 1 << (k % 64);
        r += 1;
    }
    rows
}

const GENERATOR: [Row; K] = generator();

/// The answer: the codeword, its discrepancy and the runner-up's (both as
/// sums of |llr|) and the total |llr|.
pub struct Osd {
    pub bits: [u8; N],
    pub cost: f32,
    pub runner_up: f32,
    pub total: f32,
}

impl Osd {
    /// JS8Core's tests for a last-try answer: a discrepancy of at most
    /// 6.5% of the total |llr|, and at least 0.25% of it below the
    /// runner-up.
    pub fn credible(&self) -> bool {
        self.cost <= 0.065 * self.total && self.runner_up - self.cost >= 0.0025 * self.total
    }
}

/// Decode `llr` (positive = 1). `None` only if the reliable positions do
/// not span the code (they always do for real soft bits).
pub fn decode(llr: &[f32; N]) -> Option<Osd> {
    let mut order = [0u8; N];
    for (i, o) in order.iter_mut().enumerate() {
        *o = i as u8;
    }
    // Most reliable first; ties by position, as a stable sort would.
    order.sort_unstable_by(|&a, &b| {
        let (x, y) = (libm::fabsf(llr[a as usize]), libm::fabsf(llr[b as usize]));
        y.partial_cmp(&x)
            .unwrap_or(core::cmp::Ordering::Equal)
            .then(a.cmp(&b))
    });
    let mut received = Row::default();
    for (k, &l) in llr.iter().enumerate() {
        if l > 0.0 {
            received.set(k);
        }
    }
    // Gauss-Jordan elimination, pivots in reliability order.
    let mut rows = GENERATOR;
    let mut pivot = [0u8; K];
    let mut rank = 0;
    for &pos in order.iter() {
        if rank == K {
            break;
        }
        let col = pos as usize;
        let Some(found) = (rank..K).find(|&r| rows[r].test(col)) else {
            continue;
        };
        rows.swap(rank, found);
        let p = rows[rank];
        for (r, row) in rows.iter_mut().enumerate() {
            if r != rank && row.test(col) {
                *row = row.xor(&p);
            }
        }
        pivot[rank] = pos;
        rank += 1;
    }
    if rank != K {
        return None;
    }
    let mut base = Row::default();
    for (r, row) in rows.iter().enumerate() {
        if received.test(pivot[r] as usize) {
            base = base.xor(row);
        }
    }
    let cost = |c: &Row| -> f32 {
        let d = c.xor(&received);
        let mut total = 0.0f32;
        for (w, &word) in d.0.iter().enumerate() {
            let mut bits = word;
            while bits != 0 {
                let k = w * 64 + bits.trailing_zeros() as usize;
                total += libm::fabsf(llr[k]);
                bits &= bits - 1;
            }
        }
        total
    };
    let mut best = base;
    let mut best_cost = cost(&base);
    let mut second = f32::MAX;
    let mut consider = |c: Row, cc: f32, best: &mut Row| {
        if c == *best {
            return;
        }
        if cc < best_cost {
            second = best_cost;
            best_cost = cc;
            *best = c;
        } else if cc < second {
            second = cc;
        }
    };
    for a in 0..K {
        let one = base.xor(&rows[a]);
        consider(one, cost(&one), &mut best);
        for row in &rows[a + 1..] {
            let two = one.xor(row);
            consider(two, cost(&two), &mut best);
        }
    }
    let mut bits = [0u8; N];
    for (k, b) in bits.iter_mut().enumerate() {
        *b = best.test(k) as u8;
    }
    Some(Osd {
        bits,
        cost: best_cost,
        runner_up: second,
        total: llr.iter().map(|l| libm::fabsf(*l)).sum(),
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::code::{codeword, failed_checks, payload, Frame};

    #[test]
    fn generator_rows_are_codewords() {
        for row in &GENERATOR {
            let mut cw = [0u8; N];
            for (k, b) in cw.iter_mut().enumerate() {
                *b = row.test(k) as u8;
            }
            assert_eq!(failed_checks(&cw), 0);
        }
    }

    #[test]
    fn finds_a_codeword_through_errors_bp_would_need_luck_for() {
        let f = Frame::from_text(b"QA1BC-QB2DEF", 1).unwrap();
        let cw = codeword(&payload(&f));
        let mut llr = [0.0f32; N];
        let mut seed = 7u32;
        for (i, l) in llr.iter_mut().enumerate() {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12345);
            let mag = 0.5 + ((seed >> 16) % 1000) as f32 / 250.0;
            *l = if cw[i] == 1 { mag } else { -mag };
        }
        // Ten weak bits wrong.
        let mut weak: [usize; N] = core::array::from_fn(|i| i);
        weak.sort_by(|&a, &b| llr[a].abs().partial_cmp(&llr[b].abs()).unwrap());
        for &i in &weak[..10] {
            llr[i] = -llr[i];
        }
        let d = decode(&llr).unwrap();
        assert_eq!(d.bits, cw);
        assert!(d.credible());
    }
}
