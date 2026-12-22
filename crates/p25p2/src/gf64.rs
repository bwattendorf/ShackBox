//! GF(2^6) = GF(64) with primitive polynomial x^6 + x + 1 (0x43), the field
//! P25's Reed-Solomon hexbit codes use. Elements are the 6-bit values
//! 0..=63; alpha (the generator) is the element 2.

/// Primitive polynomial x^6 + x + 1 as a bit mask (bit k = x^k).
const PRIM: u8 = 0x43;
/// Number of non-zero elements (the multiplicative order).
pub const ORDER: usize = 63;

/// `EXP[i] = alpha^i`, for i in 0..ORDER, then wrapped so `EXP[i+63]==EXP[i]`
/// up to 2*ORDER-2 to save a modulo in multiplies.
const fn build_exp() -> [u8; 2 * ORDER] {
    let mut t = [0u8; 2 * ORDER];
    let mut v: u8 = 1;
    let mut i = 0;
    while i < ORDER {
        t[i] = v;
        // v = v * alpha (alpha = x = 2): shift up, reduce by PRIM.
        let mut n = (v as u16) << 1;
        if n & 0x40 != 0 {
            n ^= PRIM as u16;
        }
        v = (n & 0x3F) as u8;
        i += 1;
    }
    let mut j = ORDER;
    while j < 2 * ORDER {
        t[j] = t[j - ORDER];
        j += 1;
    }
    t
}

const fn build_log() -> [u8; 64] {
    let exp = build_exp();
    let mut t = [0u8; 64];
    let mut i = 0;
    while i < ORDER {
        t[exp[i] as usize] = i as u8;
        i += 1;
    }
    t // LOG[0] is unused (left 0)
}

static EXP: [u8; 2 * ORDER] = build_exp();
static LOG: [u8; 64] = build_log();

/// alpha^e, for any non-negative exponent.
#[inline]
pub fn exp(e: usize) -> u8 {
    EXP[e % ORDER]
}

/// The discrete log base alpha; the argument must be non-zero.
#[inline]
pub fn log(a: u8) -> usize {
    LOG[(a & 0x3F) as usize] as usize
}

/// Field addition (and subtraction): XOR.
#[inline]
pub const fn add(a: u8, b: u8) -> u8 {
    a ^ b
}

/// Field multiplication.
#[inline]
pub fn mul(a: u8, b: u8) -> u8 {
    if a == 0 || b == 0 {
        0
    } else {
        // log(a)+log(b) is in 0..=2*(ORDER-1); EXP is doubled so no modulo.
        EXP[LOG[a as usize] as usize + LOG[b as usize] as usize]
    }
}

/// Multiplicative inverse; the argument must be non-zero (returns 0 for 0).
#[inline]
pub fn inv(a: u8) -> u8 {
    if a == 0 {
        0
    } else {
        EXP[ORDER - LOG[a as usize] as usize]
    }
}

/// a / b; b must be non-zero (returns 0 for b == 0).
#[inline]
pub fn div(a: u8, b: u8) -> u8 {
    if a == 0 || b == 0 {
        0
    } else {
        EXP[(LOG[a as usize] as usize + ORDER - LOG[b as usize] as usize) % ORDER]
    }
}

/// Evaluate a polynomial (coefficient `p[0]` is the constant term) at x in
/// the field, by Horner's method.
pub fn poly_eval(p: &[u8], x: u8) -> u8 {
    let mut acc = 0u8;
    for &c in p.iter().rev() {
        acc = add(mul(acc, x), c);
    }
    acc
}
