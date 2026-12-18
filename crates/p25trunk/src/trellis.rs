//! The TSBK's rate-1/2 trellis code and its interleaver (TIA-102.BAAA:
//! 4-state code, input dibit and previous input dibit pick one of 16
//! constellation points, each sent as two dibits; 48 data dibits plus one
//! flush dibit of 0 give 98 dibits, interleaved in four groups of
//! constellation points, stride 4). Decoded here with a soft-decision
//! Viterbi on the symbol values (a per-bit cost, see `bit_cost`: the code
//! is built for bit errors, and a squared distance to the four levels
//! measured worse: 13% of single dibit errors were not corrected), the
//! path forced to end in state 0.

/// Constellation point for (previous input, input).
pub(crate) const NEXT: [[u8; 4]; 4] =
    [[0, 15, 12, 3], [4, 11, 8, 7], [13, 2, 1, 14], [9, 6, 5, 10]];

/// The two dibits sent for each constellation point.
pub(crate) const PAIR: [[u8; 2]; 16] = [
    [0, 2],
    [2, 2],
    [1, 3],
    [3, 3],
    [3, 2],
    [1, 2],
    [2, 3],
    [0, 3],
    [3, 1],
    [1, 1],
    [2, 0],
    [0, 0],
    [0, 1],
    [2, 1],
    [1, 0],
    [3, 0],
];

/// Dibits in a coded TSBK.
pub const CODED: usize = 98;
/// Constellation points (trellis stages) in a TSBK.
const STAGES: usize = 49;

/// Ideal symbol value of a dibit (C4FM: 01 +3, 00 +1, 10 -1, 11 -3).
pub fn level(d: u8) -> f32 {
    match d & 3 {
        0 => 1.0,
        1 => 3.0,
        2 => -1.0,
        _ => -3.0,
    }
}

/// Hard decision of a symbol value scaled to +-1/+-3.
pub fn slice(v: f32) -> u8 {
    if v > 2.0 {
        1
    } else if v > 0.0 {
        0
    } else if v > -2.0 {
        2
    } else {
        3
    }
}

/// Soft cost of reading symbol value `v` (levels +-1, +-3) as dibit `d`.
/// The code is built for bit errors, and the level map is Gray coded: the
/// first bit is the sign (0 positive), the second says outer (1) or
/// inner (0). Each bit that disagrees costs its distance from the
/// decision boundary (0 for the sign, 2 for outer/inner), so a clean
/// symbol costs as hard decisions would, and a doubtful one less.
fn bit_cost(v: f32, d: u8) -> f32 {
    let s1 = v; // > 0: first bit 0
    let s2 = libm::fabsf(v) - 2.0; // > 0: second bit 1
    let c1 = if d & 2 == 0 {
        (-s1).max(0.0)
    } else {
        s1.max(0.0)
    };
    let c2 = if d & 1 == 1 {
        (-s2).max(0.0)
    } else {
        s2.max(0.0)
    };
    c1.min(1.0) + c2.min(1.0)
}

/// Coded constellation point sent at transmitted point position `t`.
fn point_at(t: usize) -> usize {
    // groups: points 0,4,..,48 (13), then 1,5,..,45, 2,..,46, 3,..,47 (12 each)
    if t < 13 {
        t * 4
    } else {
        let u = t - 13;
        (u / 12) + 1 + (u % 12) * 4
    }
}

/// Undo the interleave: `rx` in transmitted order, out in coded order.
pub fn deinterleave(rx: &[f32; CODED]) -> [f32; CODED] {
    let mut out = [0.0f32; CODED];
    for t in 0..STAGES {
        let p = point_at(t);
        for k in 0..2 {
            if let (Some(o), Some(&v)) = (out.get_mut(2 * p + k), rx.get(2 * t + k)) {
                *o = v;
            }
        }
    }
    out
}

/// Viterbi decode of one TSBK: `rx` holds the 98 symbol values in
/// transmitted order, scaled so the levels are +-1 and +-3. Returns the 12
/// decoded bytes and the number of received dibits that differ from the
/// re-encoded best path (a measure of the errors corrected).
pub fn decode(rx: &[f32; CODED]) -> ([u8; 12], u32) {
    let c = deinterleave(rx);
    const BIG: f32 = 1.0e30;
    let mut metric = [0.0f32, BIG, BIG, BIG];
    let mut from = [[0u8; 4]; STAGES];
    for s in 0..STAGES {
        let r0 = c.get(2 * s).copied().unwrap_or(0.0);
        let r1 = c.get(2 * s + 1).copied().unwrap_or(0.0);
        let mut next = [BIG; 4];
        let mut back = [0u8; 4];
        for (st, &m) in metric.iter().enumerate() {
            if m >= BIG {
                continue;
            }
            for inp in 0..4usize {
                let pt = NEXT.get(st).and_then(|r| r.get(inp)).copied().unwrap_or(0);
                let [d0, d1] = PAIR.get(usize::from(pt)).copied().unwrap_or([0, 0]);
                let cand = m + bit_cost(r0, d0) + bit_cost(r1, d1);
                if let (Some(n), Some(b)) = (next.get_mut(inp), back.get_mut(inp)) {
                    if cand < *n {
                        *n = cand;
                        *b = st as u8;
                    }
                }
            }
        }
        metric = next;
        if let Some(f) = from.get_mut(s) {
            *f = back;
        }
    }
    // Trace back from state 0 (the flush dibit is 0).
    let mut inputs = [0u8; STAGES];
    let mut st = 0usize;
    for s in (0..STAGES).rev() {
        if let Some(i) = inputs.get_mut(s) {
            *i = st as u8;
        }
        st = usize::from(from.get(s).and_then(|f| f.get(st)).copied().unwrap_or(0));
    }
    // Bytes from the first 48 input dibits.
    let mut out = [0u8; 12];
    for (k, &d) in inputs.iter().take(48).enumerate() {
        if let Some(b) = out.get_mut(k / 4) {
            *b |= (d & 3) << (6 - 2 * (k % 4));
        }
    }
    // Count differences against the re-encoded path.
    let mut diffs = 0u32;
    let mut prev = 0usize;
    for (s, &d) in inputs.iter().enumerate() {
        let pt = NEXT
            .get(prev)
            .and_then(|r| r.get(usize::from(d)))
            .copied()
            .unwrap_or(0);
        let [d0, d1] = PAIR.get(usize::from(pt)).copied().unwrap_or([0, 0]);
        if slice(c.get(2 * s).copied().unwrap_or(0.0)) != d0 {
            diffs += 1;
        }
        if slice(c.get(2 * s + 1).copied().unwrap_or(0.0)) != d1 {
            diffs += 1;
        }
        prev = usize::from(d);
    }
    (out, diffs)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn interleave_is_a_permutation_of_points() {
        let mut seen = [false; STAGES];
        for t in 0..STAGES {
            let p = point_at(t);
            assert!(p < STAGES);
            assert!(!seen[p]);
            seen[p] = true;
        }
        assert_eq!(point_at(0), 0);
        assert_eq!(point_at(1), 4);
        assert_eq!(point_at(12), 48);
        assert_eq!(point_at(13), 1);
        assert_eq!(point_at(25), 2);
        assert_eq!(point_at(48), 47);
    }

    #[test]
    fn every_point_has_two_distinct_pairs_from_a_state() {
        // Each state's four points are different, and each point is used
        // by exactly one (state, input).
        let mut used = [0u8; 16];
        for row in NEXT {
            for p in row {
                used[usize::from(p)] += 1;
            }
        }
        assert!(used.iter().all(|&u| u == 1));
    }
}
