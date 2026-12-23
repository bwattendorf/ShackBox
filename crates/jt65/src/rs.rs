//! Reed-Solomon (63,12) over GF(64), written from the textbook algorithms
//! (systematic encoding by polynomial division; Berlekamp-Massey with
//! erasures, Chien search and Forney's formula).
//!
//! The field is GF(2)[x] / (x^6 + x + 1), alpha = x. The generator has the
//! 51 roots alpha^3 .. alpha^53 (first root 3). A codeword is given as its
//! 63 coefficients, entry `j` the coefficient of `x^j`, in the order the
//! symbols are sent: the 51 parity symbols first, then the 12 message
//! symbols. These conventions are from memory of the JT65 description and
//! unchecked against another program (see `docs/PROVENANCE.md`).
//!
//! The decoder corrects `e` errors and `s` erasures when `2 e + s <= 51`,
//! and otherwise reports failure or (rarely, mostly with many erasures)
//! returns another codeword: it never returns a word that is not a
//! codeword. Callers that try many erasure patterns must check what comes
//! back against the received signal.

use crate::{CODE_SYMBOLS, MESSAGE_SYMBOLS};

/// Check symbols.
pub const NROOTS: usize = CODE_SYMBOLS - MESSAGE_SYMBOLS;
/// First root of the generator: alpha^FCR.
pub const FCR: usize = 3;
const N: usize = CODE_SYMBOLS;
const POLY: u32 = 0x43;

const fn build_exp() -> [u8; 2 * N] {
    let mut t = [0u8; 2 * N];
    let mut x: u32 = 1;
    let mut i = 0;
    while i < 2 * N {
        t[i] = x as u8;
        x <<= 1;
        if x & 64 != 0 {
            x ^= POLY;
        }
        i += 1;
    }
    t
}

/// alpha^i for i in 0..126.
const EXP: [u8; 2 * N] = build_exp();

const fn build_log() -> [u8; 64] {
    let mut t = [0u8; 64];
    let mut i = 0;
    while i < N {
        t[EXP[i] as usize] = i as u8;
        i += 1;
    }
    t
}

/// log_alpha of 1..=63 (entry 0 unused).
const LOG: [u8; 64] = build_log();

/// Product in GF(64).
pub const fn mul(a: u8, b: u8) -> u8 {
    if a == 0 || b == 0 {
        0
    } else {
        EXP[LOG[(a & 63) as usize] as usize + LOG[(b & 63) as usize] as usize]
    }
}

/// Inverse of a non-zero element (0 for 0).
pub const fn inv(a: u8) -> u8 {
    if a == 0 {
        0
    } else {
        EXP[N - LOG[(a & 63) as usize] as usize]
    }
}

/// alpha^k for any k >= 0.
pub const fn alpha_pow(k: usize) -> u8 {
    EXP[k % N]
}

const fn build_gen() -> [u8; NROOTS + 1] {
    // g(x) = prod (x + alpha^(FCR + i)), i = 0..NROOTS; g[j] coefficient of x^j.
    let mut g = [0u8; NROOTS + 1];
    g[0] = 1;
    let mut i = 0;
    while i < NROOTS {
        let r = alpha_pow(FCR + i);
        // multiply by (x + r): new[j] = g[j-1] + r g[j]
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

/// The codeword of 12 message symbols (each 0..=63): parity in entries
/// 0..51, the message in 51..63 (entry `51 + i` is `msg[i]`).
pub fn encode(msg: &[u8; MESSAGE_SYMBOLS]) -> [u8; CODE_SYMBOLS] {
    // Remainder of m(x) x^51 divided by g(x), feeding the highest
    // coefficient first.
    let mut rem = [0u8; NROOTS];
    for &d in msg.iter().rev() {
        let fb = (d & 63) ^ rem[NROOTS - 1];
        for j in (1..NROOTS).rev() {
            rem[j] = rem[j - 1] ^ mul(fb, GEN[j]);
        }
        rem[0] = mul(fb, GEN[0]);
    }
    let mut c = [0u8; CODE_SYMBOLS];
    c[..NROOTS].copy_from_slice(&rem);
    for (o, &d) in c[NROOTS..].iter_mut().zip(msg) {
        *o = d & 63;
    }
    c
}

/// The message symbols of a codeword.
pub fn message_of(c: &[u8; CODE_SYMBOLS]) -> [u8; MESSAGE_SYMBOLS] {
    let mut m = [0u8; MESSAGE_SYMBOLS];
    m.copy_from_slice(&c[NROOTS..]);
    m
}

/// The 51 syndromes r(alpha^(FCR + i)); all zero for a codeword.
pub fn syndromes(r: &[u8; CODE_SYMBOLS]) -> [u8; NROOTS] {
    let mut s = [0u8; NROOTS];
    for (i, si) in s.iter_mut().enumerate() {
        let x = alpha_pow(FCR + i);
        // Horner from the highest power.
        let mut acc = 0u8;
        for &c in r.iter().rev() {
            acc = mul(acc, x) ^ (c & 63);
        }
        *si = acc;
    }
    s
}

/// A decoded codeword and how many symbols were changed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Decoded {
    pub codeword: [u8; CODE_SYMBOLS],
    /// Symbols corrected (errors plus erasures that were wrong).
    pub corrected: usize,
    /// Errors found outside the erasures.
    pub errors: usize,
}

/// Decode `r` given its syndromes (from [`syndromes`]) and the positions
/// (0..63, distinct) to treat as erased. `None` when it cannot: too many
/// erasures, a repeated or out-of-range position, or more errors than the
/// code can find.
pub fn decode(r: &[u8; CODE_SYMBOLS], synd: &[u8; NROOTS], erasures: &[u8]) -> Option<Decoded> {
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
        // Degrees of lambda and b stay at most r1 here.
        let top = r1.min(NROOTS);
        if discr == 0 {
            // b = x b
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
        let mut xp = 1u8; // xinv^(i-1) for i = 1, 3, 5...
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
        // e = X^(1 - FCR) omega(X^-1) / lambda'(X^-1)
        let scale = alpha_pow(((N - (FCR - 1)) * p) % N);
        let e = mul(scale, mul(num, inv(den)));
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

    fn random_msg(g: &mut Lcg) -> [u8; 12] {
        let mut m = [0u8; 12];
        for v in m.iter_mut() {
            *v = g.below(64) as u8;
        }
        m
    }

    /// `k` distinct positions.
    fn positions(g: &mut Lcg, k: usize) -> Vec<u8> {
        let mut all: Vec<u8> = (0..63).collect();
        for i in 0..k {
            let j = i + g.below((63 - i) as u32) as usize;
            all.swap(i, j);
        }
        all.truncate(k);
        all
    }

    #[test]
    fn the_field_is_a_field() {
        // alpha has order 63: all non-zero elements once.
        let mut seen = [false; 64];
        for i in 0..63 {
            let v = alpha_pow(i) as usize;
            assert!(v != 0 && !seen[v]);
            seen[v] = true;
        }
        for a in 1..64u8 {
            assert_eq!(mul(a, inv(a)), 1);
            for b in 1..64u8 {
                assert_eq!(mul(a, b), mul(b, a));
            }
        }
    }

    #[test]
    fn the_generator_has_its_roots_and_codewords_have_zero_syndromes() {
        for i in 0..NROOTS {
            let x = alpha_pow(FCR + i);
            let mut acc = 0u8;
            for &c in GEN.iter().rev() {
                acc = mul(acc, x) ^ c;
            }
            assert_eq!(acc, 0);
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
    fn the_code_is_linear_and_distinct_messages_differ_in_52_or_more() {
        let mut g = Lcg(2);
        for _ in 0..300 {
            let a = random_msg(&mut g);
            let mut b = a;
            b[g.below(12) as usize] ^= 1 + g.below(63) as u8;
            let (ca, cb) = (encode(&a), encode(&b));
            let d = ca.iter().zip(&cb).filter(|(x, y)| x != y).count();
            assert!(d >= 52, "distance {d}");
            let mut s = [0u8; 12];
            for i in 0..12 {
                s[i] = a[i] ^ b[i];
            }
            let cs = encode(&s);
            for j in 0..63 {
                assert_eq!(cs[j], ca[j] ^ cb[j]);
            }
        }
    }

    #[test]
    fn corrects_every_mix_of_errors_and_erasures_within_the_limit() {
        let mut g = Lcg(3);
        for s in (0..=51).step_by(3) {
            let emax = (51 - s) / 2;
            for e in [0, emax / 2, emax] {
                for _ in 0..40 {
                    let m = random_msg(&mut g);
                    let c = encode(&m);
                    let pos = positions(&mut g, s + e);
                    let mut r = c;
                    for &p in &pos {
                        r[p as usize] ^= 1 + g.below(63) as u8;
                    }
                    // Some erased symbols happen to be right: leave a few unchanged.
                    if s > 0 && g.below(2) == 0 {
                        r[pos[0] as usize] = c[pos[0] as usize];
                    }
                    let d = decode(&r, &syndromes(&r), &pos[..s]).expect("within the limit");
                    assert_eq!(d.codeword, c, "s {s} e {e}");
                    assert_eq!(d.errors, e);
                }
            }
        }
    }

    #[test]
    fn beyond_the_limit_it_fails_and_never_returns_a_non_codeword() {
        let mut g = Lcg(4);
        let (mut failed, mut wrong) = (0, 0);
        let trials = 3000;
        for k in 0..trials {
            let m = random_msg(&mut g);
            let c = encode(&m);
            let e = 26 + (k % 30); // 26..55 errors, no erasures
            let pos = positions(&mut g, e);
            let mut r = c;
            for &p in &pos {
                r[p as usize] ^= 1 + g.below(63) as u8;
            }
            match decode(&r, &syndromes(&r), &[]) {
                None => failed += 1,
                Some(d) => {
                    assert!(syndromes(&d.codeword).iter().all(|&s| s == 0));
                    assert_ne!(d.codeword, c);
                    wrong += 1;
                }
            }
        }
        // A wrong codeword within 25 of a random word is very unlikely.
        assert_eq!(wrong, 0, "failed {failed}");
        assert_eq!(failed, trials);
    }

    #[test]
    fn bad_erasure_lists_are_refused() {
        let c = encode(&[1; 12]);
        let mut r = c;
        r[5] ^= 3;
        let s = syndromes(&r);
        assert!(decode(&r, &s, &[5, 5]).is_none());
        assert!(decode(&r, &s, &[63]).is_none());
        let many: Vec<u8> = (0..52).collect();
        assert!(decode(&r, &s, &many).is_none());
        assert_eq!(decode(&r, &s, &[5]).map(|d| d.codeword), Some(c));
    }
}
