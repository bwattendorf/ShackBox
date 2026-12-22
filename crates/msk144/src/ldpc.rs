//! Our own (128,80) LDPC code: systematic encoder and a normalized min-sum
//! belief-propagation decoder.
//!
//! The matrix lives in [`crate::tables`] (built by `gen_ldpc.py`). The paper
//! describes WSJT-X's code as a (3,8)-regular (128,80) LDPC but does not
//! publish the matrix; ours is built to the same shape (see the crate docs
//! and `docs/PROVENANCE.md`). Codewords are `[info(80) | parity(48)]`.

use crate::tables::{CHK, GEN, K, M, N};

/// Min-sum scaling factor.
const NORM: f32 = 0.75;
/// Belief-propagation iterations.
const ITERS: usize = 50;

/// Systematic encode: the 80 information bits, then 48 parity bits.
pub fn encode(info: &[u8; K]) -> [u8; N] {
    let mut code = [0u8; N];
    for (o, &b) in code.iter_mut().zip(info.iter()) {
        *o = b & 1;
    }
    for (i, row) in GEN.iter().enumerate() {
        let mut p = 0u8;
        for &j in row.iter() {
            p ^= code[j as usize] & 1;
        }
        code[K + i] = p;
    }
    code
}

/// True when every parity check is satisfied by the 0/1 code bits.
pub fn parity_ok(code: &[u8; N]) -> bool {
    for row in CHK.iter() {
        let mut acc = 0u8;
        for &v in row.iter() {
            acc ^= code[v as usize] & 1;
        }
        if acc != 0 {
            return false;
        }
    }
    true
}

fn posterior(llr: &[f32; N], m: &[[f32; 8]; M]) -> [f32; N] {
    let mut post = *llr;
    for (c, row) in CHK.iter().enumerate() {
        for (s, &v) in row.iter().enumerate() {
            post[v as usize] += m[c][s];
        }
    }
    post
}

fn hard(post: &[f32; N]) -> [u8; N] {
    // Convention: LLR > 0 means bit 0 is more likely.
    let mut bits = [0u8; N];
    for (o, &p) in bits.iter_mut().zip(post.iter()) {
        *o = u8::from(p < 0.0);
    }
    bits
}

/// Decode 128 channel LLRs (positive = bit 0 more likely). Writes the hard
/// decision into `out` and returns `true` if every parity check passed
/// (the usual signal that the decode is valid; callers also check the CRC).
pub fn decode(llr: &[f32; N], out: &mut [u8; N]) -> bool {
    let mut m = [[0.0f32; 8]; M]; // check -> variable messages

    for _ in 0..ITERS {
        let post = posterior(llr, &m);
        let bits = hard(&post);
        if parity_ok(&bits) {
            *out = bits;
            return true;
        }
        for (c, row) in CHK.iter().enumerate() {
            let mut q = [0.0f32; 8];
            let mut prod = 1.0f32;
            let mut min1 = f32::INFINITY;
            let mut min2 = f32::INFINITY;
            let mut imin = 0usize;
            for (s, &v) in row.iter().enumerate() {
                let qj = post[v as usize] - m[c][s];
                q[s] = qj;
                if qj < 0.0 {
                    prod = -prod;
                }
                let a = libm::fabsf(qj);
                if a < min1 {
                    min2 = min1;
                    min1 = a;
                    imin = s;
                } else if a < min2 {
                    min2 = a;
                }
            }
            for (s, slot) in m[c].iter_mut().enumerate() {
                let sgn = if q[s] < 0.0 { -1.0 } else { 1.0 };
                let mag = if s == imin { min2 } else { min1 };
                *slot = NORM * prod * sgn * mag;
            }
        }
    }

    let post = posterior(llr, &m);
    *out = hard(&post);
    parity_ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::tables::{COL_W, ROW_W, VAR};

    fn lcg(s: &mut u32) -> u32 {
        *s = s.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
        *s
    }

    #[test]
    fn matrix_is_regular_3_8() {
        // Every check has ROW_W variables.
        for row in CHK.iter() {
            assert_eq!(row.len(), ROW_W);
        }
        // Column (variable) weights are all COL_W, and CHK/VAR agree.
        let mut colw = [0u32; N];
        for (c, row) in CHK.iter().enumerate() {
            for &v in row.iter() {
                colw[v as usize] += 1;
                assert!(
                    VAR[v as usize].contains(&(c as u8)),
                    "VAR missing check {c} for var {v}"
                );
            }
        }
        for (v, &w) in colw.iter().enumerate() {
            assert_eq!(w, COL_W as u32, "variable {v} weight {w}");
        }
    }

    #[test]
    fn encoded_codewords_satisfy_all_checks() {
        let mut s = 7u32;
        for _ in 0..1000 {
            let mut info = [0u8; K];
            for b in info.iter_mut() {
                *b = (lcg(&mut s) & 1) as u8;
            }
            let code = encode(&info);
            assert!(parity_ok(&code));
            // systematic: first K bits are the message
            assert_eq!(&code[..K], &info[..]);
        }
    }

    fn llr_of(code: &[u8; N], conf: f32) -> [f32; N] {
        let mut llr = [0.0f32; N];
        for (o, &b) in llr.iter_mut().zip(code.iter()) {
            // bit 0 -> +conf, bit 1 -> -conf
            *o = if b == 0 { conf } else { -conf };
        }
        llr
    }

    #[test]
    fn decodes_clean_codeword() {
        let mut info = [0u8; K];
        for (i, b) in info.iter_mut().enumerate() {
            *b = ((i * 3 + 1) % 2) as u8;
        }
        let code = encode(&info);
        let llr = llr_of(&code, 4.0);
        let mut out = [0u8; N];
        assert!(decode(&llr, &mut out));
        assert_eq!(out, code);
    }

    #[test]
    fn corrects_a_few_bit_flips() {
        let mut s = 99u32;
        let mut ok = 0;
        let trials = 200;
        for _ in 0..trials {
            let mut info = [0u8; K];
            for b in info.iter_mut() {
                *b = (lcg(&mut s) & 1) as u8;
            }
            let code = encode(&info);
            let mut llr = llr_of(&code, 3.0);
            // flip 4 random bits (set their LLR to the wrong, weak value)
            for _ in 0..4 {
                let v = (lcg(&mut s) as usize) % N;
                llr[v] = -llr[v] * 0.5;
            }
            let mut out = [0u8; N];
            if decode(&llr, &mut out) && out == code {
                ok += 1;
            }
        }
        // a (128,80) code should fix 4 errors the large majority of the time
        assert!(
            ok as f32 / trials as f32 > 0.8,
            "only {ok}/{trials} corrected"
        );
    }
}
