//! Reed-Solomon (63,15) over GF(64): a decodable stand-in for Q65's QRA
//! code (same 6-bit symbols, roughly the same dimension). Written from the
//! textbook algorithms (systematic encoding by polynomial division;
//! Berlekamp-Massey with erasures, Chien search, Forney). Our own code; no
//! RS library was read. This is **not** Q65's forward error correction.
//!
//! The field is [`crate::gf`]. The generator has the 48 roots
//! alpha^1 .. alpha^48 (first consecutive root 1). A codeword is 63 symbols,
//! entry `j` the coefficient of `x^j`: 48 parity symbols (0..48) then the
//! 15 message symbols (48..63, entry `48 + i` is `msg[i]`).
//!
//! The decoder corrects `e` errors and `s` erasures when `2 e + s <= 48`;
//! otherwise it reports failure or (rarely) returns another codeword. It
//! never returns a word that is not a codeword, so a caller that tries many
//! erasure patterns must still check the result against the signal and the
//! CRC.

use crate::gf::{alpha_pow, inv, mul};
use crate::{DATA_SYMBOLS, MESSAGE_SYMBOLS};

/// Check (parity) symbols.
pub const NROOTS: usize = DATA_SYMBOLS - MESSAGE_SYMBOLS;
/// First consecutive root: alpha^FCR.
pub const FCR: usize = 1;
const N: usize = DATA_SYMBOLS;

const fn build_gen() -> [u8; NROOTS + 1] {
    // g(x) = prod (x + alpha^(FCR + i)), i = 0..NROOTS; g[j] = coeff of x^j.
    let mut g = [0u8; NROOTS + 1];
    g[0] = 1;
    let mut i = 0;
    while i < NROOTS {
        let r = alpha_pow(FCR + i);
        let mut j = i + 1;
        while j > 0 {
            g[j] = g[j - 1] ^ mul(r, g[j]);
            j -= 1;
        }
        g[0] = mul(r, g[0]);
        i += 1;
    }
    g
}

/// The generator polynomial, `GEN[j]` the coefficient of x^j (monic).
pub const GEN: [u8; NROOTS + 1] = build_gen();

/// Encode 15 message symbols (each 0..=63) to the 63-symbol codeword:
/// parity in entries 0..48, the message in 48..63.
pub fn encode(msg: &[u8; MESSAGE_SYMBOLS]) -> [u8; DATA_SYMBOLS] {
    let mut rem = [0u8; NROOTS];
    for &d in msg.iter().rev() {
        let fb = (d & 63) ^ rem[NROOTS - 1];
        for j in (1..NROOTS).rev() {
            rem[j] = rem[j - 1] ^ mul(fb, GEN[j]);
        }
        rem[0] = mul(fb, GEN[0]);
    }
    let mut c = [0u8; DATA_SYMBOLS];
    c[..NROOTS].copy_from_slice(&rem);
    for (o, &d) in c[NROOTS..].iter_mut().zip(msg) {
        *o = d & 63;
    }
    c
}

/// The message symbols carried by a codeword.
pub fn message_of(c: &[u8; DATA_SYMBOLS]) -> [u8; MESSAGE_SYMBOLS] {
    let mut m = [0u8; MESSAGE_SYMBOLS];
    m.copy_from_slice(&c[NROOTS..]);
    m
}

/// The 48 syndromes r(alpha^(FCR + i)); all zero exactly for a codeword.
pub fn syndromes(r: &[u8; DATA_SYMBOLS]) -> [u8; NROOTS] {
    let mut s = [0u8; NROOTS];
    for (i, si) in s.iter_mut().enumerate() {
        let x = alpha_pow(FCR + i);
        let mut acc = 0u8;
        for &c in r.iter().rev() {
            acc = mul(acc, x) ^ (c & 63);
        }
        *si = acc;
    }
    s
}

/// A decoded codeword and how much was changed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Decoded {
    pub codeword: [u8; DATA_SYMBOLS],
    /// Symbols actually changed (errors plus erasures that were wrong).
    pub corrected: usize,
    /// Errors found outside the erased positions.
    pub errors: usize,
}

/// Decode `r` given its syndromes and the positions (0..63, distinct) to
/// treat as erased. `None` when it cannot: too many erasures, a repeated or
/// out-of-range position, or more errors than the code can locate.
pub fn decode(r: &[u8; DATA_SYMBOLS], synd: &[u8; NROOTS], erasures: &[u8]) -> Option<Decoded> {
    let no_eras = erasures.len();
    if no_eras > NROOTS {
        return None;
    }
    let mut seen = 0u64;
    for &p in erasures {
        if p as usize >= N || seen & (1u64 << p) != 0 {
            return None;
        }
        seen |= 1u64 << p;
    }
    if synd.iter().all(|&s| s == 0) {
        return Some(Decoded {
            codeword: *r,
            corrected: 0,
            errors: 0,
        });
    }

    // Erasure locator: prod (1 + X x), X = alpha^p.
    let mut lambda = [0u8; NROOTS + 1];
    lambda[0] = 1;
    for (k, &p) in erasures.iter().enumerate() {
        let x = alpha_pow(p as usize);
        for j in (1..=k + 1).rev() {
            lambda[j] ^= mul(x, lambda[j - 1]);
        }
    }

    // Berlekamp-Massey, starting from the erasure locator.
    let mut b = lambda;
    let mut el = no_eras;
    for r1 in no_eras + 1..=NROOTS {
        let mut discr = 0u8;
        for i in 0..r1 {
            discr ^= mul(lambda[i], synd[r1 - 1 - i]);
        }
        let top = r1.min(NROOTS);
        if discr == 0 {
            for j in (1..=top).rev() {
                b[j] = b[j - 1];
            }
            b[0] = 0;
            continue;
        }
        let mut t = lambda;
        for i in 0..top {
            t[i + 1] ^= mul(discr, b[i]);
        }
        if 2 * el < r1 + no_eras {
            el = r1 + no_eras - el;
            let di = inv(discr);
            for (bj, &lj) in b.iter_mut().zip(&lambda) {
                *bj = mul(lj, di);
            }
        } else {
            for j in (1..=top).rev() {
                b[j] = b[j - 1];
            }
            b[0] = 0;
        }
        lambda = t;
    }

    let deg = lambda.iter().rposition(|&v| v != 0).unwrap_or(0);
    if deg == 0 || deg < no_eras {
        return None;
    }
    let errors = deg - no_eras;
    if 2 * errors + no_eras > NROOTS {
        return None;
    }

    // Chien search: position p is in error when lambda(alpha^-p) = 0.
    let mut pos = [0u8; NROOTS];
    let mut count = 0;
    for p in 0..N {
        let xinv = alpha_pow(N - p);
        let mut acc = 0u8;
        for &l in lambda[..=deg].iter().rev() {
            acc = mul(acc, xinv) ^ l;
        }
        if acc == 0 {
            if count == deg {
                return None;
            }
            pos[count] = p as u8;
            count += 1;
        }
    }
    if count != deg {
        return None;
    }

    // Omega = S lambda mod x^NROOTS.
    let mut omega = [0u8; NROOTS];
    for (i, o) in omega.iter_mut().enumerate() {
        let mut acc = 0u8;
        for j in 0..=i.min(deg) {
            acc ^= mul(lambda[j], synd[i - j]);
        }
        *o = acc;
    }

    let mut c = *r;
    let mut corrected = 0;
    for &p in &pos[..count] {
        let p = p as usize;
        let xinv = alpha_pow(N - p);
        let mut num = 0u8;
        for &o in omega.iter().rev() {
            num = mul(num, xinv) ^ o;
        }
        // lambda'(x): the odd terms, lambda_i x^(i-1).
        let mut den = 0u8;
        let mut xp = 1u8;
        let x2 = mul(xinv, xinv);
        let mut i = 1;
        while i <= deg {
            den ^= mul(lambda[i], xp);
            xp = mul(xp, x2);
            i += 2;
        }
        if den == 0 {
            return None;
        }
        // FCR = 1 so the Forney scale X^(1-FCR) is 1.
        let e = mul(num, inv(den));
        if e != 0 {
            corrected += 1;
        }
        c[p] ^= e;
    }
    if syndromes(&c).iter().any(|&s| s != 0) {
        return None;
    }
    Some(Decoded {
        codeword: c,
        corrected,
        errors,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Lcg(u64);
    impl Lcg {
        fn next(&mut self) -> u32 {
            self.0 = self
                .0
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            (self.0 >> 33) as u32
        }
        fn below(&mut self, n: u32) -> u32 {
            self.next() % n
        }
    }

    fn random_msg(g: &mut Lcg) -> [u8; MESSAGE_SYMBOLS] {
        let mut m = [0u8; MESSAGE_SYMBOLS];
        for v in m.iter_mut() {
            *v = g.below(64) as u8;
        }
        m
    }

    fn positions(g: &mut Lcg, k: usize) -> Vec<u8> {
        let mut all: Vec<u8> = (0..N as u8).collect();
        for i in 0..k {
            let j = i + g.below((N - i) as u32) as usize;
            all.swap(i, j);
        }
        all.truncate(k);
        all
    }

    #[test]
    fn generator_has_its_roots_and_codewords_are_clean() {
        for i in 0..NROOTS {
            let x = alpha_pow(FCR + i);
            let mut acc = 0u8;
            for &c in GEN.iter().rev() {
                acc = mul(acc, x) ^ c;
            }
            assert_eq!(acc, 0, "root {i}");
        }
        assert_eq!(GEN[NROOTS], 1);
        let mut g = Lcg(1);
        for _ in 0..200 {
            let m = random_msg(&mut g);
            let c = encode(&m);
            assert!(syndromes(&c).iter().all(|&s| s == 0));
            assert_eq!(message_of(&c), m);
        }
    }

    #[test]
    fn code_is_linear_with_minimum_distance_49() {
        let mut g = Lcg(2);
        for _ in 0..300 {
            let a = random_msg(&mut g);
            let mut b = a;
            b[g.below(MESSAGE_SYMBOLS as u32) as usize] ^= 1 + g.below(63) as u8;
            let (ca, cb) = (encode(&a), encode(&b));
            let d = ca.iter().zip(&cb).filter(|(x, y)| x != y).count();
            assert!(d > NROOTS, "distance {d}");
        }
    }

    #[test]
    fn corrects_every_mix_within_the_limit() {
        let mut g = Lcg(3);
        for s in (0..=NROOTS).step_by(4) {
            let emax = (NROOTS - s) / 2;
            for e in [0, emax / 2, emax] {
                for _ in 0..30 {
                    let m = random_msg(&mut g);
                    let c = encode(&m);
                    let pos = positions(&mut g, s + e);
                    let mut r = c;
                    for &p in &pos {
                        r[p as usize] ^= 1 + g.below(63) as u8;
                    }
                    let d = decode(&r, &syndromes(&r), &pos[..s]).expect("within the limit");
                    assert_eq!(d.codeword, c, "s {s} e {e}");
                    assert_eq!(message_of(&d.codeword), m);
                }
            }
        }
    }

    #[test]
    fn beyond_the_limit_never_returns_a_non_codeword() {
        let mut g = Lcg(4);
        for k in 0..2000 {
            let m = random_msg(&mut g);
            let c = encode(&m);
            let e = 25 + (k % 25); // 25..49 errors, no erasures
            let pos = positions(&mut g, e);
            let mut r = c;
            for &p in &pos {
                r[p as usize] ^= 1 + g.below(63) as u8;
            }
            if let Some(d) = decode(&r, &syndromes(&r), &[]) {
                assert!(syndromes(&d.codeword).iter().all(|&s| s == 0));
            }
        }
    }

    #[test]
    fn bad_erasure_lists_are_refused() {
        let c = encode(&[1; MESSAGE_SYMBOLS]);
        let mut r = c;
        r[5] ^= 3;
        let s = syndromes(&r);
        assert!(decode(&r, &s, &[5, 5]).is_none());
        assert!(decode(&r, &s, &[63]).is_none());
        let many: Vec<u8> = (0..49).collect();
        assert!(decode(&r, &s, &many).is_none());
        assert_eq!(decode(&r, &s, &[5]).map(|d| d.codeword), Some(c));
    }
}
