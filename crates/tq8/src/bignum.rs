//! A fixed-size big integer, enough for RSA up to 2048 bits (as the ARRL
//! logbook service and TQSL use 1024-bit keys, 2048 is headroom). It has
//! what the RSA private operation with CRT and the public self-check need:
//! big-endian in and out, compare, add, subtract, a schoolbook multiply,
//! a binary long-division remainder, and a Montgomery modular
//! exponentiation. No allocation, no panics, no floats.
//!
//! The exponentiation squares and multiplies on every exponent bit and
//! selects the result without branching on the bit, so its time does not
//! depend on the private exponent beyond its length (which the plain
//! square-and-multiply also reveals). The reduction and multiply time
//! depends on the operands as any plain big-integer code does.

use crate::{Error, Result};

/// Limbs in a number: 128 u32 limbs = 4096 bits, so a product of two
/// 2048-bit numbers fits. RSA operands here are at most 64 limbs.
pub const L: usize = 128;

/// Most limbs a modulus may have (2048 bits).
const MAXMOD: usize = 64;

/// A big unsigned integer, little-endian limbs (`v[0]` least significant).
#[derive(Clone, Copy)]
pub struct Big {
    pub v: [u32; L],
}

impl Big {
    pub const fn zero() -> Self {
        Big { v: [0; L] }
    }

    pub fn one() -> Self {
        let mut b = Big::zero();
        b.v[0] = 1;
        b
    }

    /// Read a big-endian byte string. Bytes past the capacity are an error.
    pub fn from_be(bytes: &[u8]) -> Result<Big> {
        let mut b = Big::zero();
        // Strip leading zero bytes for a tight length, but value is the same.
        if bytes.len() > L * 4 {
            // Only an error if the high bytes are non-zero.
            let extra = bytes.len() - L * 4;
            if bytes.get(..extra).map(|h| h.iter().any(|&x| x != 0)) != Some(false) {
                return Err(Error::NumberTooBig);
            }
        }
        // Fill from the least-significant end.
        let mut i = bytes.len();
        let mut limb = 0usize;
        while i > 0 && limb < L {
            let mut word = 0u32;
            let mut shift = 0u32;
            let mut taken = 0;
            while taken < 4 && i > 0 {
                i -= 1;
                let byte = *bytes.get(i).unwrap_or(&0) as u32;
                word |= byte << shift;
                shift += 8;
                taken += 1;
            }
            b.v[limb] = word;
            limb += 1;
        }
        Ok(b)
    }

    /// Write big-endian into `out` (left-padded with zeros to `out.len()`).
    /// An error if the number does not fit in `out`.
    pub fn to_be(&self, out: &mut [u8]) -> Result<()> {
        let need = self.byte_len();
        if need > out.len() {
            return Err(Error::OutputTooSmall);
        }
        for b in out.iter_mut() {
            *b = 0;
        }
        let olen = out.len();
        for i in 0..need {
            let byte = (self.v[i / 4] >> ((i % 4) * 8)) as u8;
            if let Some(cell) = out.get_mut(olen - 1 - i) {
                *cell = byte;
            }
        }
        Ok(())
    }

    pub fn is_zero(&self) -> bool {
        self.v.iter().all(|&x| x == 0)
    }

    pub fn is_odd(&self) -> bool {
        self.v[0] & 1 == 1
    }

    /// Number of 32-bit limbs actually used (at least 1).
    pub fn limbs(&self) -> usize {
        for i in (0..L).rev() {
            if self.v[i] != 0 {
                return i + 1;
            }
        }
        1
    }

    /// Number of significant bytes (0 for zero).
    pub fn byte_len(&self) -> usize {
        for i in (0..L * 4).rev() {
            if (self.v[i / 4] >> ((i % 4) * 8)) as u8 != 0 {
                return i + 1;
            }
        }
        0
    }

    /// Highest set bit index + 1 (0 for zero).
    fn bit_len(&self) -> usize {
        for i in (0..L).rev() {
            if self.v[i] != 0 {
                return i * 32 + (32 - self.v[i].leading_zeros() as usize);
            }
        }
        0
    }

    fn bit(&self, idx: usize) -> u32 {
        if idx >= L * 32 {
            return 0;
        }
        (self.v[idx / 32] >> (idx % 32)) & 1
    }
}

/// Compare `a` and `b` as unsigned (full width).
fn cmp(a: &Big, b: &Big) -> core::cmp::Ordering {
    for i in (0..L).rev() {
        if a.v[i] != b.v[i] {
            return a.v[i].cmp(&b.v[i]);
        }
    }
    core::cmp::Ordering::Equal
}

/// `a += b`, returning the carry out of the top limb.
fn add_assign(a: &mut Big, b: &Big) -> u32 {
    let mut carry = 0u64;
    for i in 0..L {
        let s = a.v[i] as u64 + b.v[i] as u64 + carry;
        a.v[i] = s as u32;
        carry = s >> 32;
    }
    carry as u32
}

/// `a -= b`, returning the borrow out of the top limb (1 if b > a).
fn sub_assign(a: &mut Big, b: &Big) -> u32 {
    let mut borrow = 0i64;
    for i in 0..L {
        let d = a.v[i] as i64 - b.v[i] as i64 - borrow;
        if d < 0 {
            a.v[i] = (d + (1i64 << 32)) as u32;
            borrow = 1;
        } else {
            a.v[i] = d as u32;
            borrow = 0;
        }
    }
    borrow as u32
}

/// `a <<= 1`, returning the bit shifted out of the top.
fn shl1(a: &mut Big) -> u32 {
    let mut carry = 0u32;
    for i in 0..L {
        let nc = a.v[i] >> 31;
        a.v[i] = (a.v[i] << 1) | carry;
        carry = nc;
    }
    carry
}

/// Schoolbook multiply: `a * b`. Both operands must use at most 64 limbs
/// (their product then fits in `L`).
pub fn mul(a: &Big, b: &Big) -> Result<Big> {
    let na = a.limbs();
    let nb = b.limbs();
    if na > MAXMOD || nb > MAXMOD {
        return Err(Error::NumberTooBig);
    }
    let mut out = Big::zero();
    for i in 0..na {
        let mut carry = 0u64;
        let ai = a.v[i] as u64;
        for j in 0..nb {
            let idx = i + j;
            if idx >= L {
                return Err(Error::NumberTooBig);
            }
            let cur = out.v[idx] as u64;
            let x = cur + ai * (b.v[j] as u64) + carry;
            out.v[idx] = x as u32;
            carry = x >> 32;
        }
        let mut idx = i + nb;
        while carry != 0 {
            if idx >= L {
                return Err(Error::NumberTooBig);
            }
            let x = out.v[idx] as u64 + carry;
            out.v[idx] = x as u32;
            carry = x >> 32;
            idx += 1;
        }
    }
    Ok(out)
}

/// Remainder `x mod m` by binary long division. `m` must be non-zero.
pub fn modreduce(x: &Big, m: &Big) -> Result<Big> {
    if m.is_zero() {
        return Err(Error::BadInput);
    }
    let mut r = Big::zero();
    let bits = x.bit_len();
    for i in (0..bits).rev() {
        let carry = shl1(&mut r);
        r.v[0] |= x.bit(i);
        // If there was a carry out (value >= 2^(L*32)), or r >= m, subtract m.
        if carry == 1 || cmp(&r, m) != core::cmp::Ordering::Less {
            sub_assign(&mut r, m);
        }
    }
    Ok(r)
}

// --- Montgomery -------------------------------------------------------------

/// -m^{-1} mod 2^32 for the least-significant limb of an odd modulus.
fn n0inv(m0: u32) -> u32 {
    let mut inv: u32 = 1;
    for _ in 0..5 {
        inv = inv.wrapping_mul(2u32.wrapping_sub(m0.wrapping_mul(inv)));
    }
    inv.wrapping_neg()
}

/// R^2 mod m, R = 2^(32*nl), by doubling 1 a total of 2*32*nl times.
fn r2(m: &Big, nl: usize) -> Big {
    let mut x = Big::one();
    let total = 2 * 32 * nl;
    for _ in 0..total {
        let carry = shl1(&mut x);
        if carry == 1 || cmp(&x, m) != core::cmp::Ordering::Less {
            sub_assign(&mut x, m);
        }
    }
    x
}

/// Montgomery product: a*b*R^{-1} mod m (CIOS). `a` and `b` are < m,
/// `m` has `nl` limbs, `n0 = -m^{-1} mod 2^32`.
fn mont_mul(a: &Big, b: &Big, m: &Big, nl: usize, n0: u32) -> Big {
    let mut t = [0u64; MAXMOD + 2];
    for i in 0..nl {
        let ai = a.v[i] as u64;
        // t = t + a[i]*b
        let mut carry = 0u64;
        for (tj, bj) in t.iter_mut().take(nl).zip(b.v.iter()) {
            let x = *tj + ai * (*bj as u64) + carry;
            *tj = x & 0xffff_ffff;
            carry = x >> 32;
        }
        let x = t[nl] + carry;
        t[nl] = x & 0xffff_ffff;
        t[nl + 1] += x >> 32;

        // m-reduce
        let u = ((t[0] as u32).wrapping_mul(n0)) as u64;
        let mut carry2 = 0u64;
        for (tj, mj) in t.iter_mut().take(nl).zip(m.v.iter()) {
            let x = *tj + u * (*mj as u64) + carry2;
            *tj = x & 0xffff_ffff;
            carry2 = x >> 32;
        }
        let x = t[nl] + carry2;
        t[nl] = x & 0xffff_ffff;
        t[nl + 1] += x >> 32;

        // shift right by one limb (divide by 2^32)
        t.copy_within(1..nl + 2, 0);
        t[nl + 1] = 0;
    }
    // t now holds nl+1 limbs. Reduce once if >= m.
    let mut res = Big::zero();
    for (rj, tj) in res.v.iter_mut().take(nl).zip(t.iter()) {
        *rj = *tj as u32;
    }
    let top = t[nl];
    if top != 0 || cmp(&res, m) != core::cmp::Ordering::Less {
        sub_assign(&mut res, m);
    }
    res
}

/// Copy `src` into `dst` if `flag` is 1 (no branch on `flag`'s meaning).
fn cmov(dst: &mut Big, src: &Big, flag: u32) {
    let mask = 0u32.wrapping_sub(flag & 1);
    for i in 0..L {
        dst.v[i] = (dst.v[i] & !mask) | (src.v[i] & mask);
    }
}

/// `base^exp mod m`. `m` must be odd and at most 2048 bits; `base`, `exp`
/// and `m` fit in `Big`. `base` is reduced mod `m` first.
pub fn modexp(base: &Big, exp: &Big, m: &Big) -> Result<Big> {
    if m.is_zero() {
        return Err(Error::BadInput);
    }
    if !m.is_odd() {
        // RSA p, q and n are odd; an even modulus is a damaged key.
        return Err(Error::BadInput);
    }
    let nl = m.limbs();
    if nl > MAXMOD {
        return Err(Error::NumberTooBig);
    }
    let n0 = n0inv(m.v[0]);
    let rr = r2(m, nl);

    let base_r = modreduce(base, m)?;
    let a_m = mont_mul(&base_r, &rr, m, nl, n0);
    let one_m = mont_mul(&Big::one(), &rr, m, nl, n0); // R mod m
    let mut acc = one_m;

    let bits = exp.bit_len();
    for i in (0..bits).rev() {
        acc = mont_mul(&acc, &acc, m, nl, n0);
        let prod = mont_mul(&acc, &a_m, m, nl, n0);
        cmov(&mut acc, &prod, exp.bit(i));
    }
    // out of Montgomery form
    let out = mont_mul(&acc, &Big::one(), m, nl, n0);
    Ok(out)
}

/// Compare for callers outside this module.
pub fn eq(a: &Big, b: &Big) -> bool {
    cmp(a, b) == core::cmp::Ordering::Equal
}

/// `a >= b`.
pub fn ge(a: &Big, b: &Big) -> bool {
    cmp(a, b) != core::cmp::Ordering::Less
}

/// `dst = a + b` into a fresh number (returns carry too, usually 0 for RSA).
pub fn add(a: &Big, b: &Big) -> (Big, u32) {
    let mut r = *a;
    let c = add_assign(&mut r, b);
    (r, c)
}

/// `dst = a - b` (a must be >= b for a meaningful result; borrow returned).
pub fn sub(a: &Big, b: &Big) -> (Big, u32) {
    let mut r = *a;
    let bo = sub_assign(&mut r, b);
    (r, bo)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn big(n: u128) -> Big {
        let mut b = Big::zero();
        b.v[0] = n as u32;
        b.v[1] = (n >> 32) as u32;
        b.v[2] = (n >> 64) as u32;
        b.v[3] = (n >> 96) as u32;
        b
    }
    fn val(b: &Big) -> u128 {
        (b.v[0] as u128)
            | ((b.v[1] as u128) << 32)
            | ((b.v[2] as u128) << 64)
            | ((b.v[3] as u128) << 96)
    }

    #[test]
    fn be_round_trip() {
        let bytes = [0x12u8, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0, 0x11];
        let b = Big::from_be(&bytes).unwrap();
        let mut out = [0u8; 9];
        b.to_be(&mut out).unwrap();
        assert_eq!(out, bytes);
        // Left padding.
        let mut wide = [0u8; 12];
        b.to_be(&mut wide).unwrap();
        assert_eq!(&wide[..3], &[0, 0, 0]);
        assert_eq!(&wide[3..], &bytes);
    }

    #[test]
    fn add_sub_small() {
        let (s, c) = add(&big(0xffff_ffff), &big(1));
        assert_eq!(c, 0);
        assert_eq!(val(&s), 0x1_0000_0000);
        let (d, bo) = sub(&big(100), &big(37));
        assert_eq!(bo, 0);
        assert_eq!(val(&d), 63);
    }

    #[test]
    fn mul_small() {
        let p = mul(&big(0xdead_beef), &big(0x1234_5678)).unwrap();
        assert_eq!(val(&p), 0xdead_beefu128 * 0x1234_5678u128);
    }

    #[test]
    fn modreduce_matches_u128() {
        let cases = [
            (0u128, 7u128),
            (10, 7),
            (123456789, 1000),
            (0xffff_ffff_ffff_ffff, 0xfffd),
            (0x1234_5678_9abc_def0_1111, 0x1_0000_0001),
        ];
        for (x, m) in cases {
            let r = modreduce(&big(x), &big(m)).unwrap();
            assert_eq!(val(&r), x % m, "x={x} m={m}");
        }
    }

    #[test]
    fn modexp_matches_u128() {
        // small odd moduli
        let cases = [
            (2u128, 10u128, 1001u128),
            (3, 7, 13),
            (7, 0, 11), // x^0 = 1
            (123, 45, 0x1_0000_0001),
            (65537, 17, 0xffff_fffb),
        ];
        for (b, e, m) in cases {
            let r = modexp(&big(b), &big(e), &big(m)).unwrap();
            let mut want = 1u128;
            let bb = b % m;
            for _ in 0..e {
                want = (want * bb) % m;
            }
            assert_eq!(val(&r), want, "b={b} e={e} m={m}");
        }
    }

    #[test]
    fn modexp_even_modulus_refused() {
        assert!(matches!(
            modexp(&big(3), &big(5), &big(8)),
            Err(Error::BadInput)
        ));
    }

    #[test]
    fn modexp_larger() {
        // A 128-bit-ish check: (a^e mod m) with m odd, verified by a second
        // route a^e mod m == ((a mod m)^e) computed stepwise in u128 when it
        // fits. Use small enough numbers.
        let a = big(0xabcd_ef12);
        let e = big(0x1_0001); // 65537
        let m = big(0xffff_fffb); // a prime near 2^32
        let r = modexp(&a, &e, &m).unwrap();
        // stepwise
        let (a0, mm) = (0xabcd_ef12u128, 0xffff_fffbu128);
        let mut want = 1u128;
        let base = a0 % mm;
        for _ in 0..65537u128 {
            want = (want * base) % mm;
        }
        assert_eq!(val(&r), want);
    }
}
