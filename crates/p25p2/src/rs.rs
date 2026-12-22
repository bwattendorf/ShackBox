//! Reed-Solomon over GF(64), the hexbit code behind P25 Phase 2's
//! signalling. The base code is RS(63,35,29): 28 parity symbols, roots
//! alpha^1..alpha^28, so it corrects up to 14 symbol errors, or `e` errors
//! and `f` erasures with `2e + f <= 28`. The ESS, SACCH and FACCH use
//! shortened and punctured forms of it; puncturing a parity symbol is the
//! same as an erasure at a known position, which the decoder handles.
//!
//! Encode is a systematic LFSR; decode is the extended-Euclidean key-
//! equation solver (errata locator and evaluator), a Chien search and
//! Forney's formula. Our own code; no decoder source was read.

use crate::gf64;

/// Parity symbols in the base code (and 2t, the error-correction budget).
pub const NROOTS: usize = 28;
/// Length of a full (unshortened) codeword, in symbols.
pub const N: usize = 63;

/// The monic generator polynomial g(x) = prod_{i=1}^{28} (x + alpha^i),
/// low coefficient first; `g[NROOTS]` is the leading 1.
fn generator() -> [u8; NROOTS + 1] {
    let mut g = [0u8; NROOTS + 1];
    g[0] = 1;
    for i in 1..=NROOTS {
        let root = gf64::exp(i);
        // Multiply g by (x + root), high coefficient down; before this
        // iteration the degree is i-1, so the top coefficient is at index i.
        let mut j = i;
        while j >= 1 {
            g[j] = gf64::add(g[j - 1], gf64::mul(root, g[j]));
            j -= 1;
        }
        g[0] = gf64::mul(root, g[0]);
    }
    g
}

/// Systematic encode. `data` is the message, most-significant symbol first.
/// Returns the 28 parity symbols with `parity[j]` the coefficient of x^j
/// (so `parity[0]` is the least-significant, last-sent symbol). Up to 35
/// data symbols; longer input is ignored past the field.
pub fn encode_parity(data: &[u8]) -> [u8; NROOTS] {
    let g = generator();
    let mut par = [0u8; NROOTS];
    for &d in data {
        let fb = gf64::add(d, par[NROOTS - 1]);
        let mut j = NROOTS - 1;
        while j >= 1 {
            par[j] = gf64::add(par[j - 1], gf64::mul(fb, g[j]));
            j -= 1;
        }
        par[0] = gf64::mul(fb, g[0]);
    }
    par
}

// --- minimal fixed-size polynomials over GF(64) (c[0] = constant term) ---

const MAXP: usize = 96;

#[derive(Clone, Copy)]
struct Poly {
    c: [u8; MAXP],
    len: usize,
}

impl Poly {
    const fn zero() -> Self {
        Poly {
            c: [0; MAXP],
            len: 0,
        }
    }

    fn one() -> Self {
        let mut p = Poly::zero();
        p.c[0] = 1;
        p.len = 1;
        p
    }

    /// x^k.
    fn monomial(k: usize) -> Self {
        let mut p = Poly::zero();
        if k < MAXP {
            p.c[k] = 1;
            p.len = k + 1;
        }
        p
    }

    fn trim(&mut self) {
        while self.len > 0 && self.c[self.len - 1] == 0 {
            self.len -= 1;
        }
    }

    /// Degree, or -1 for the zero polynomial.
    fn deg(&self) -> isize {
        self.len as isize - 1
    }

    fn eval(&self, x: u8) -> u8 {
        gf64::poly_eval(&self.c[..self.len], x)
    }

    fn add(&self, o: &Poly) -> Poly {
        let mut r = Poly::zero();
        let n = self.len.max(o.len);
        for i in 0..n {
            let a = if i < self.len { self.c[i] } else { 0 };
            let b = if i < o.len { o.c[i] } else { 0 };
            r.c[i] = gf64::add(a, b);
        }
        r.len = n;
        r.trim();
        r
    }

    fn mul(&self, o: &Poly) -> Poly {
        let mut r = Poly::zero();
        if self.len == 0 || o.len == 0 {
            return r;
        }
        for i in 0..self.len {
            if self.c[i] == 0 {
                continue;
            }
            for j in 0..o.len {
                if i + j < MAXP {
                    r.c[i + j] = gf64::add(r.c[i + j], gf64::mul(self.c[i], o.c[j]));
                }
            }
        }
        r.len = (self.len + o.len - 1).min(MAXP);
        r.trim();
        r
    }

    fn scale(&self, s: u8) -> Poly {
        let mut r = *self;
        for i in 0..r.len {
            r.c[i] = gf64::mul(r.c[i], s);
        }
        r.trim();
        r
    }
}

/// a = q*b + r with deg(r) < deg(b). b must be non-zero. Returns (q, r).
fn divmod(a: &Poly, b: &Poly) -> (Poly, Poly) {
    let mut r = *a;
    let mut q = Poly::zero();
    if b.len == 0 {
        return (q, r);
    }
    let bdeg = b.deg();
    let blead = b.c[b.len - 1];
    let binv = gf64::inv(blead);
    while r.deg() >= bdeg && r.len > 0 {
        let shift = (r.deg() - bdeg) as usize;
        let coef = gf64::mul(r.c[r.len - 1], binv);
        if shift < MAXP {
            q.c[shift] = gf64::add(q.c[shift], coef);
            if shift + 1 > q.len {
                q.len = shift + 1;
            }
        }
        // r -= coef * x^shift * b
        for i in 0..b.len {
            if i + shift < MAXP {
                r.c[i + shift] = gf64::add(r.c[i + shift], gf64::mul(coef, b.c[i]));
            }
        }
        r.trim();
    }
    q.trim();
    (q, r)
}

/// Encode one shortened block. `data` is `k` message symbols, most-
/// significant first. `punctured` parity symbols at the least-significant
/// end are dropped. Writes the transmitted symbols (the `k` data symbols,
/// then the `NROOTS - punctured` kept parity symbols, each most-significant
/// first) into `out`, and returns how many were written.
pub fn encode_block(data: &[u8], punctured: usize, out: &mut [u8]) -> usize {
    let par = encode_parity(data);
    let k = data.len();
    let mut n = 0;
    for &d in data {
        if n < out.len() {
            out[n] = d;
        }
        n += 1;
    }
    // parity most-significant first: x^27 down to x^{punctured}
    let keep = NROOTS.saturating_sub(punctured);
    for j in 0..keep {
        let power = NROOTS - 1 - j; // 27, 26, ...
        if n < out.len() {
            out[n] = par[power];
        }
        n += 1;
    }
    let _ = k;
    n
}

/// Decode one shortened+punctured block. `rx` are the received transmitted
/// symbols: `k` data (most-significant first) then the kept parity (most-
/// significant first); the `punctured` least-significant parity symbols are
/// treated as erasures. On success writes the `k` recovered data symbols
/// (most-significant first) into `out[..k]` and returns Some(errata fixed).
pub fn decode_block(rx: &[u8], k: usize, punctured: usize, out: &mut [u8]) -> Option<usize> {
    if k > 35 || punctured > NROOTS || k + (NROOTS - punctured) > N {
        return None;
    }
    let keep = NROOTS - punctured;
    if rx.len() < k + keep || out.len() < k {
        return None;
    }
    let mut c = [0u8; N];
    // data at powers x^{27+k} down to x^28
    for i in 0..k {
        c[27 + k - i] = rx[i];
    }
    // kept parity at powers x^27 down to x^{punctured}
    for j in 0..keep {
        c[NROOTS - 1 - j] = rx[k + j];
    }
    let mut erasures = [0usize; NROOTS];
    for (i, e) in erasures.iter_mut().enumerate().take(punctured) {
        *e = i; // powers 0..punctured-1
    }
    let fixed = decode(&mut c, &erasures[..punctured])?;
    for i in 0..k {
        out[i] = c[27 + k - i];
    }
    Some(fixed)
}

/// Decode a full 63-symbol codeword in place; `c[j]` is the coefficient of
/// x^j. `erasures` lists the powers (0..63) known to be missing (set them
/// to 0 before calling). Returns `Some(count)` of errata corrected and
/// leaves `c` a valid codeword, or `None` if it could not be decoded.
pub fn decode(c: &mut [u8; N], erasures: &[usize]) -> Option<usize> {
    // Syndromes S_i = c(alpha^i), i = 1..=NROOTS.
    let mut synd = [0u8; NROOTS + 1];
    let mut all_zero = true;
    for (k, sv) in synd[1..=NROOTS].iter_mut().enumerate() {
        let s = gf64::poly_eval(&c[..], gf64::exp(k + 1));
        *sv = s;
        if s != 0 {
            all_zero = false;
        }
    }
    if all_zero && erasures.is_empty() {
        return Some(0);
    }

    // Syndrome polynomial S(x) = sum_{i=1}^{NROOTS} S_i x^{i-1}.
    let mut sx = Poly::zero();
    sx.c[..NROOTS].copy_from_slice(&synd[1..=NROOTS]);
    sx.len = NROOTS;
    sx.trim();

    // Erasure locator sigma0(x) = prod (1 + X_e x), X_e = alpha^{pos}.
    let mut sig0 = Poly::one();
    for &p in erasures {
        if p >= N {
            return None;
        }
        let xe = gf64::exp(p);
        let mut factor = Poly::zero();
        factor.c[0] = 1;
        factor.c[1] = xe;
        factor.len = 2;
        sig0 = sig0.mul(&factor);
    }
    let f = erasures.len();
    if f > NROOTS {
        return None;
    }

    // Forney (modified) syndrome T(x) = S(x) sigma0(x) mod x^{NROOTS}.
    let mut t = sx.mul(&sig0);
    if t.len > NROOTS {
        t.len = NROOTS;
    }
    t.trim();

    // Extended Euclid on (x^{NROOTS}, T): stop when deg(r) < (NROOTS+f)/2.
    let mut r0 = Poly::monomial(NROOTS);
    let mut r1 = t;
    let mut v0 = Poly::zero();
    let mut v1 = Poly::one();
    let stop = ((NROOTS + f) / 2) as isize;
    let mut guard = 0;
    while r1.deg() >= stop {
        if r1.len == 0 {
            break;
        }
        let (q, r) = divmod(&r0, &r1);
        let v = v0.add(&q.mul(&v1));
        r0 = r1;
        r1 = r;
        v0 = v1;
        v1 = v;
        guard += 1;
        if guard > 2 * NROOTS {
            return None;
        }
    }

    // Errata locator sigma = sigma0 * v1, evaluator omega = r1; normalise so
    // sigma(0) = 1.
    let mut sigma = sig0.mul(&v1);
    let mut omega = r1;
    let s0 = sigma.c.first().copied().unwrap_or(0);
    if s0 == 0 {
        return None;
    }
    let inv0 = gf64::inv(s0);
    sigma = sigma.scale(inv0);
    omega = omega.scale(inv0);

    // sigma'(x): formal derivative over GF(2^m) keeps odd-power terms.
    let mut dsigma = Poly::zero();
    for i in (1..sigma.len).step_by(2) {
        dsigma.c[i - 1] = sigma.c[i];
        if i > dsigma.len {
            dsigma.len = i;
        }
    }
    dsigma.trim();

    // Chien search: a root at alpha^{-p} means an errata at power p.
    let mut corrected = 0usize;
    let mut found = 0usize;
    let errata_count = sigma.deg().max(0) as usize;
    for (p, cp) in c.iter_mut().enumerate() {
        let xinv = gf64::exp((N - (p % N)) % N); // alpha^{-p}
        if sigma.eval(xinv) == 0 {
            found += 1;
            // Forney: value = omega(xinv) / sigma'(xinv) (FCR = 1).
            let num = omega.eval(xinv);
            let den = dsigma.eval(xinv);
            if den == 0 {
                return None;
            }
            *cp = gf64::add(*cp, gf64::div(num, den));
            corrected += 1;
        }
    }
    if found != errata_count {
        return None; // locator degree and root count disagree: give up
    }

    // Verify: a corrected codeword has zero syndromes.
    for i in 1..=NROOTS {
        if gf64::poly_eval(&c[..], gf64::exp(i)) != 0 {
            return None;
        }
    }
    Some(corrected)
}
