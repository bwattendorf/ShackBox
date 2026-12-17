//! Reed-Solomon codes over GF(2^8), systematic, with shortening.
//!
//! The field is built from the polynomial x^8 + x^4 + x^3 + x^2 + 1
//! (0x11D) with alpha = 2 as the primitive element. The generator has the
//! `nroots` consecutive roots alpha^fcr .. alpha^(fcr + nroots - 1).
//! A codeword is the data bytes followed by the check bytes; the first
//! byte is the highest-degree coefficient. A shortened code (n < 255) is
//! the full code with the missing leading data bytes taken as zero, so it
//! needs no padding in memory.
//!
//! FX.25's specification names RS(255, 239/223/191) and the shortened
//! sizes, but not the field polynomial or the roots: 0x11D with first root
//! 1 is what is commonly used with FX.25 and is **from memory, not checked
//! against another implementation's frames** (see docs/cloud/il2p.md).
//! Everything here is checked for self-consistency only: encoded words
//! have zero syndromes, and the decoder corrects up to nroots/2 errors.

/// The field polynomial, x^8 + x^4 + x^3 + x^2 + 1.
pub const GF_POLY: u16 = 0x11D;
/// Most check bytes supported.
pub const MAX_ROOTS: usize = 64;

const fn build_tables() -> ([u8; 512], [u8; 256]) {
    let mut exp = [0u8; 512];
    let mut log = [0u8; 256];
    let mut x: u16 = 1;
    let mut i = 0;
    while i < 255 {
        exp[i] = x as u8;
        log[x as usize] = i as u8;
        x <<= 1;
        if x & 0x100 != 0 {
            x ^= GF_POLY;
        }
        i += 1;
    }
    // A second copy so exp[a + b] needs no reduction for a, b < 255.
    while i < 512 {
        exp[i] = exp[i - 255];
        i += 1;
    }
    (exp, log)
}

const TABLES: ([u8; 512], [u8; 256]) = build_tables();
static EXP: [u8; 512] = TABLES.0;
static LOG: [u8; 256] = TABLES.1;

/// alpha^i, for any i.
pub fn alpha_pow(i: usize) -> u8 {
    EXP[i % 255]
}

/// Product in GF(256).
pub fn mul(a: u8, b: u8) -> u8 {
    if a == 0 || b == 0 {
        0
    } else {
        EXP[LOG[a as usize] as usize + LOG[b as usize] as usize]
    }
}

/// Quotient in GF(256); `b` must not be 0 (0 is returned then).
pub fn div(a: u8, b: u8) -> u8 {
    if a == 0 || b == 0 {
        0
    } else {
        EXP[LOG[a as usize] as usize + 255 - LOG[b as usize] as usize]
    }
}

/// Why a block could not be decoded.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum RsError {
    /// More errors than the code can correct (detected; nothing changed).
    Uncorrectable,
    /// The block length or root count is not allowed.
    BadLength,
}

/// One Reed-Solomon code: `nroots` check bytes, first root alpha^fcr.
#[derive(Clone, Copy, Debug)]
pub struct Rs {
    nroots: usize,
    fcr: usize,
    /// Generator g(x) = x^nroots + gen[nroots-1] x^(nroots-1) + ... + gen[0].
    gen: [u8; MAX_ROOTS],
}

impl Rs {
    /// A code with `nroots` (1..=64, even for full use) check bytes whose
    /// generator roots are alpha^fcr .. alpha^(fcr + nroots - 1).
    pub fn new(nroots: usize, fcr: usize) -> Result<Self, RsError> {
        if nroots == 0 || nroots > MAX_ROOTS {
            return Err(RsError::BadLength);
        }
        // Multiply out (x - r_0)(x - r_1)...; coefficients low first,
        // with an implicit leading 1 kept in `deg`.
        let mut g = [0u8; MAX_ROOTS + 1];
        g[0] = 1;
        for i in 0..nroots {
            let r = alpha_pow(fcr + i);
            // g := g * (x + r)
            let mut j = i + 1;
            while j > 0 {
                g[j] = g[j - 1] ^ mul(g[j], r);
                j -= 1;
            }
            g[0] = mul(g[0], r);
        }
        let mut gen = [0u8; MAX_ROOTS];
        gen[..nroots].copy_from_slice(&g[..nroots]);
        Ok(Rs { nroots, fcr, gen })
    }

    pub fn nroots(&self) -> usize {
        self.nroots
    }

    /// The check bytes for `data` (at most 255 - nroots bytes) into
    /// `parity` (exactly nroots bytes).
    pub fn encode(&self, data: &[u8], parity: &mut [u8]) -> Result<(), RsError> {
        let nr = self.nroots;
        if data.len() + nr > 255 || parity.len() != nr {
            return Err(RsError::BadLength);
        }
        // Long division of data(x) * x^nr by g(x); parity[0] is the
        // highest-degree remainder coefficient.
        parity.fill(0);
        for &d in data {
            let coef = d ^ parity[0];
            parity.copy_within(1.., 0);
            parity[nr - 1] = 0;
            if coef != 0 {
                for (j, p) in parity.iter_mut().enumerate() {
                    *p ^= mul(coef, self.gen[nr - 1 - j]);
                }
            }
        }
        Ok(())
    }

    /// The syndromes of `block` (data then check bytes) into `s`; true if
    /// all are zero (a valid codeword).
    fn syndromes(&self, block: &[u8], s: &mut [u8; MAX_ROOTS]) -> bool {
        let mut clean = true;
        for (j, sj) in s.iter_mut().enumerate().take(self.nroots) {
            let r = alpha_pow(self.fcr + j);
            let mut acc = 0u8;
            for &b in block {
                acc = mul(acc, r) ^ b;
            }
            *sj = acc;
            clean &= acc == 0;
        }
        clean
    }

    /// Correct `block` (data then check bytes, 1 + nroots ..= 255 bytes)
    /// in place. Returns the number of bytes corrected. On error the block
    /// is left exactly as it was.
    pub fn decode(&self, block: &mut [u8]) -> Result<usize, RsError> {
        let nr = self.nroots;
        let n = block.len();
        if n <= nr || n > 255 {
            return Err(RsError::BadLength);
        }
        let mut s = [0u8; MAX_ROOTS];
        if self.syndromes(block, &mut s) {
            return Ok(0);
        }

        // Berlekamp-Massey: the error locator lambda (low first).
        let mut lambda = [0u8; MAX_ROOTS + 1];
        let mut prev = [0u8; MAX_ROOTS + 1];
        lambda[0] = 1;
        prev[0] = 1;
        let mut l = 0usize;
        let mut m = 1usize;
        let mut b = 1u8;
        for k in 0..nr {
            let mut d = s[k];
            for i in 1..=l {
                d ^= mul(lambda[i], s[k - i]);
            }
            if d == 0 {
                m += 1;
                continue;
            }
            let coef = div(d, b);
            let t = lambda;
            for i in 0..=nr {
                if i >= m {
                    lambda[i] ^= mul(coef, prev[i - m]);
                }
            }
            if 2 * l <= k {
                l = k + 1 - l;
                prev = t;
                b = d;
                m = 1;
            } else {
                m += 1;
            }
        }
        if l == 0 || 2 * l > nr {
            return Err(RsError::Uncorrectable);
        }

        // Omega = S(x) lambda(x) mod x^nr.
        let mut omega = [0u8; MAX_ROOTS];
        for i in 0..nr {
            let mut acc = 0u8;
            for j in 0..=i.min(l) {
                acc ^= mul(lambda[j], s[i - j]);
            }
            omega[i] = acc;
        }

        // Chien search over the positions present (degree p = n-1-index),
        // Forney for the values. Collected first, applied only if sound.
        let mut pos = [0usize; MAX_ROOTS / 2];
        let mut val = [0u8; MAX_ROOTS / 2];
        let mut found = 0usize;
        for p in 0..n {
            // X^-1 = alpha^-p
            let xinv = alpha_pow(255 - (p % 255));
            let mut acc = 0u8;
            let mut xp = 1u8;
            for &c in lambda.iter().take(l + 1) {
                acc ^= mul(c, xp);
                xp = mul(xp, xinv);
            }
            if acc != 0 {
                continue;
            }
            if found == l {
                return Err(RsError::Uncorrectable);
            }
            // Omega(X^-1)
            let mut om = 0u8;
            let mut xp = 1u8;
            for &c in omega.iter().take(nr) {
                om ^= mul(c, xp);
                xp = mul(xp, xinv);
            }
            // lambda'(X^-1): odd terms only in characteristic 2.
            let mut der = 0u8;
            let mut i = 1;
            while i <= l {
                der ^= mul(lambda[i], pow(xinv, i - 1));
                i += 2;
            }
            if der == 0 {
                return Err(RsError::Uncorrectable);
            }
            // e = X^(1 - fcr) Omega(X^-1) / lambda'(X^-1)
            let x = alpha_pow(p % 255);
            let scale = pow_signed(x, 1 - self.fcr as isize);
            pos[found] = n - 1 - p;
            val[found] = mul(scale, div(om, der));
            found += 1;
        }
        if found != l {
            return Err(RsError::Uncorrectable);
        }
        for i in 0..found {
            block[pos[i]] ^= val[i];
        }
        // Defensive re-check: never hand back a block that is not a
        // codeword.
        if !self.syndromes(block, &mut s) {
            for i in 0..found {
                block[pos[i]] ^= val[i];
            }
            return Err(RsError::Uncorrectable);
        }
        Ok(found)
    }
}

fn pow(x: u8, e: usize) -> u8 {
    if e == 0 {
        return 1;
    }
    if x == 0 {
        return 0;
    }
    EXP[(LOG[x as usize] as usize * e) % 255]
}

fn pow_signed(x: u8, e: isize) -> u8 {
    if x == 0 {
        return if e == 0 { 1 } else { 0 };
    }
    let lg = LOG[x as usize] as isize * e;
    EXP[lg.rem_euclid(255) as usize]
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn alpha_is_primitive_for_0x11d() {
        let mut seen = [false; 256];
        for i in 0..255 {
            let v = alpha_pow(i);
            assert!(!seen[v as usize], "alpha^{i} repeats");
            seen[v as usize] = true;
        }
        assert!(!seen[0]);
    }

    #[test]
    fn field_rules() {
        for a in 1..=255u8 {
            assert_eq!(mul(a, div(1, a)), 1);
            for b in [1u8, 2, 3, 0x53, 0xCA, 0xFF] {
                assert_eq!(div(mul(a, b), b), a);
                assert_eq!(mul(a, b), mul(b, a));
            }
        }
    }

    #[test]
    fn generator_has_the_stated_roots() {
        for (nr, fcr) in [(16, 1), (32, 1), (64, 1), (16, 0), (2, 0)] {
            let rs = Rs::new(nr, fcr).unwrap();
            for i in 0..nr + 3 {
                let r = alpha_pow(fcr + i);
                // g(r) with the leading 1.
                let mut acc = 1u8;
                for j in (0..nr).rev() {
                    acc = mul(acc, r) ^ rs.gen[j];
                }
                if i < nr {
                    assert_eq!(acc, 0, "alpha^{} not a root", fcr + i);
                } else {
                    assert_ne!(acc, 0, "alpha^{} should not be a root", fcr + i);
                }
            }
        }
    }

    #[test]
    fn encoded_words_have_zero_syndromes() {
        let rs = Rs::new(16, 1).unwrap();
        let data: [u8; 40] = core::array::from_fn(|i| (i * 37 + 5) as u8);
        let mut par = [0u8; 16];
        rs.encode(&data, &mut par).unwrap();
        let mut word = [0u8; 56];
        word[..40].copy_from_slice(&data);
        word[40..].copy_from_slice(&par);
        let mut s = [0u8; MAX_ROOTS];
        assert!(rs.syndromes(&word, &mut s));
        assert_eq!(rs.decode(&mut word), Ok(0));
    }

    #[test]
    fn shortened_equals_full_with_leading_zeros() {
        let rs = Rs::new(32, 1).unwrap();
        let data: [u8; 64] = core::array::from_fn(|i| (i * 11 + 1) as u8);
        let mut p1 = [0u8; 32];
        rs.encode(&data, &mut p1).unwrap();
        let mut full = [0u8; 223];
        full[223 - 64..].copy_from_slice(&data);
        let mut p2 = [0u8; 32];
        rs.encode(&full, &mut p2).unwrap();
        assert_eq!(p1, p2);
    }

    #[test]
    fn corrects_up_to_t_for_other_roots_and_sizes() {
        let mut seed = 0x9E37_79B9u32;
        let mut rnd = move || {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            seed
        };
        for (nr, fcr, k) in [(2, 0, 13), (4, 0, 20), (16, 0, 239), (6, 1, 50), (64, 1, 3)] {
            let rs = Rs::new(nr, fcr).unwrap();
            for _ in 0..50 {
                let mut word = [0u8; 255];
                for b in word.iter_mut().take(k) {
                    *b = rnd() as u8;
                }
                let (data, par) = word.split_at_mut(k);
                rs.encode(data, &mut par[..nr]).unwrap();
                let clean = word;
                let n = k + nr;
                let errs = 1 + (rnd() as usize) % (nr / 2);
                let mut hit = [false; 255];
                let mut made = 0;
                while made < errs {
                    let p = rnd() as usize % n;
                    if !hit[p] {
                        hit[p] = true;
                        word[p] ^= 1 + (rnd() % 255) as u8;
                        made += 1;
                    }
                }
                assert_eq!(rs.decode(&mut word[..n]), Ok(errs), "nr {nr} fcr {fcr}");
                assert_eq!(word, clean);
            }
        }
    }

    #[test]
    fn failed_decode_leaves_block_unchanged() {
        let rs = Rs::new(4, 1).unwrap();
        let mut word = [0u8; 30];
        for (i, b) in word.iter_mut().enumerate().take(26) {
            *b = i as u8;
        }
        let (d, p) = word.split_at_mut(26);
        rs.encode(d, p).unwrap();
        let mut refused = 0;
        for a in 0..30 {
            for b in a + 1..30 {
                for c in b + 1..30 {
                    let mut w = word;
                    w[a] ^= 0x11;
                    w[b] ^= 0x22;
                    w[c] ^= 0x44;
                    let before = w;
                    match rs.decode(&mut w) {
                        Err(RsError::Uncorrectable) => {
                            assert_eq!(w, before);
                            refused += 1;
                        }
                        // A miscorrection to another codeword is possible
                        // beyond t; it must at least be a codeword.
                        Ok(_) => {
                            let mut s = [0u8; MAX_ROOTS];
                            assert!(rs.syndromes(&w, &mut s));
                        }
                        Err(e) => panic!("{e:?}"),
                    }
                }
            }
        }
        assert!(refused > 3000, "{refused} of 4060 refused");
    }

    #[test]
    fn bad_lengths_refused() {
        let rs = Rs::new(16, 1).unwrap();
        let mut p = [0u8; 16];
        assert_eq!(rs.encode(&[0u8; 240], &mut p), Err(RsError::BadLength));
        assert_eq!(rs.encode(&[0u8; 4], &mut p[..15]), Err(RsError::BadLength));
        assert_eq!(rs.decode(&mut [0u8; 16]), Err(RsError::BadLength));
        assert_eq!(rs.decode(&mut [0u8; 256]), Err(RsError::BadLength));
        assert!(Rs::new(0, 1).is_err());
        assert!(Rs::new(65, 1).is_err());
    }
}
