//! GF(64) arithmetic, the field GF(2)[x] / (x^6 + x + 1), alpha = x.
//!
//! Textbook: a log/antilog table over the 63 non-zero elements. Used by the
//! Reed-Solomon code in [`crate::rs`]. Our own code.

/// The reduction polynomial x^6 + x + 1 as the bits below x^6 (0b000011).
const POLY: u32 = 0x03;
/// Non-zero elements (the multiplicative group order).
pub const ORDER: usize = 63;

const fn build_exp() -> [u8; 2 * ORDER] {
    let mut t = [0u8; 2 * ORDER];
    let mut x: u32 = 1;
    let mut i = 0;
    while i < 2 * ORDER {
        t[i] = x as u8;
        x <<= 1;
        if x & 64 != 0 {
            x ^= 64 | POLY;
        }
        i += 1;
    }
    t
}

/// alpha^i for i in 0..126 (wraps with period 63).
pub const EXP: [u8; 2 * ORDER] = build_exp();

const fn build_log() -> [u8; 64] {
    let mut t = [0u8; 64];
    let mut i = 0;
    while i < ORDER {
        t[EXP[i] as usize] = i as u8;
        i += 1;
    }
    t
}

/// log_alpha of 1..=63 (entry 0 unused).
pub const LOG: [u8; 64] = build_log();

/// Product in GF(64).
pub const fn mul(a: u8, b: u8) -> u8 {
    if a == 0 || b == 0 {
        0
    } else {
        EXP[LOG[(a & 63) as usize] as usize + LOG[(b & 63) as usize] as usize]
    }
}

/// Inverse of a non-zero element (0 maps to 0).
pub const fn inv(a: u8) -> u8 {
    if a == 0 {
        0
    } else {
        EXP[ORDER - LOG[(a & 63) as usize] as usize]
    }
}

/// alpha^k for any k >= 0.
pub const fn alpha_pow(k: usize) -> u8 {
    EXP[k % ORDER]
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn alpha_generates_every_nonzero_element_once() {
        let mut seen = [false; 64];
        for i in 0..ORDER {
            let v = alpha_pow(i) as usize;
            assert!(v != 0 && !seen[v], "repeat at {i}");
            seen[v] = true;
        }
    }

    #[test]
    fn multiplication_is_a_group_on_nonzero_elements() {
        for a in 1..64u8 {
            assert_eq!(mul(a, inv(a)), 1, "inv {a}");
            for b in 1..64u8 {
                assert_eq!(mul(a, b), mul(b, a));
                for c in 1..64u8 {
                    assert_eq!(mul(mul(a, b), c), mul(a, mul(b, c)));
                }
            }
        }
    }

    #[test]
    fn distributes_over_addition() {
        for a in 0..64u8 {
            for b in 0..64u8 {
                for c in 0..64u8 {
                    assert_eq!(mul(a, b ^ c), mul(a, b) ^ mul(a, c));
                }
            }
        }
    }
}
