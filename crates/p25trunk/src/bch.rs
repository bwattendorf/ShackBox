//! The NID's BCH(63,16,23) code: GF(64) from x^6 + x + 1, generator with
//! roots alpha^1 .. alpha^22 (octal 6331141367235453, the value published
//! for the P25 NID; [`generator`] rebuilds it from the minimal polynomials
//! and a test checks the two agree). Systematic, first transmitted bit =
//! highest power: 16 information bits (NAC 12, DUID 4), then 47 parity
//! bits. Decoding: syndromes, Berlekamp-Massey, Chien search; up to 11
//! bit errors are corrected, more are refused (or, rarely, miscorrected to
//! another codeword: the caller should check the NAC).

const PRIM: u16 = 0x43;

struct Gf {
    exp: [u8; 126],
    log: [u8; 64],
}

const fn build() -> Gf {
    let mut exp = [0u8; 126];
    let mut log = [0u8; 64];
    let mut x: u16 = 1;
    let mut i = 0;
    while i < 63 {
        exp[i] = x as u8;
        log[x as usize] = i as u8;
        x <<= 1;
        if x & 64 != 0 {
            x ^= PRIM;
        }
        i += 1;
    }
    while i < 126 {
        exp[i] = exp[i - 63];
        i += 1;
    }
    Gf { exp, log }
}

static GF: Gf = build();

fn exp(i: usize) -> u8 {
    GF.exp.get(i % 63).copied().unwrap_or(0)
}

fn log(x: u8) -> usize {
    usize::from(GF.log.get(usize::from(x & 63)).copied().unwrap_or(0))
}

fn mul(a: u8, b: u8) -> u8 {
    if a == 0 || b == 0 {
        0
    } else {
        exp(log(a) + log(b))
    }
}

fn div(a: u8, b: u8) -> u8 {
    if a == 0 || b == 0 {
        0
    } else {
        exp(log(a) + 63 - log(b))
    }
}

/// Carry-less product of two binary polynomials.
fn pmul(a: u64, mut b: u64) -> u64 {
    let mut r = 0u64;
    let mut a = a;
    while b != 0 {
        if b & 1 != 0 {
            r ^= a;
        }
        a <<= 1;
        b >>= 1;
    }
    r
}

/// Minimal polynomial of alpha^i (binary coefficients, bit k = x^k).
fn minimal(i: usize) -> u64 {
    // coefficients in GF(64), product of (x + alpha^j) over the class of i
    let mut p = [0u8; 8];
    p[0] = 1;
    let mut deg = 0usize;
    let mut j = i % 63;
    loop {
        let a = exp(j);
        // multiply p by (x + a)
        let mut q = [0u8; 8];
        for k in 0..=deg {
            let c = p.get(k).copied().unwrap_or(0);
            if let Some(s) = q.get_mut(k + 1) {
                *s ^= c;
            }
            if let Some(s) = q.get_mut(k) {
                *s ^= mul(c, a);
            }
        }
        p = q;
        deg += 1;
        j = (j * 2) % 63;
        if j == i % 63 || deg >= 7 {
            break;
        }
    }
    let mut v = 0u64;
    for (k, &c) in p.iter().enumerate().take(deg + 1) {
        if c & 1 != 0 {
            v |= 1 << k;
        }
    }
    v
}

/// The generator polynomial, built from the minimal polynomials of
/// alpha^1 .. alpha^22 (bit k = x^k; degree 47).
pub fn generator() -> u64 {
    let mut g = 1u64;
    let mut used = [false; 63];
    for i in 1..=22usize {
        // skip i if an earlier class already holds it
        let mut j = i;
        let mut seen = false;
        for _ in 0..6 {
            if used.get(j).copied().unwrap_or(false) {
                seen = true;
            }
            j = (j * 2) % 63;
        }
        if seen {
            continue;
        }
        let mut j = i;
        for _ in 0..6 {
            if let Some(u) = used.get_mut(j) {
                *u = true;
            }
            j = (j * 2) % 63;
        }
        g = pmul(g, minimal(i));
    }
    g
}

/// Decode a received 63-bit word (bit 62 = first transmitted). Returns the
/// 16 information bits (NAC << 4 | DUID) and the number of bits corrected,
/// or `None` when the errors cannot be corrected.
pub fn decode(word: u64) -> Option<(u16, u32)> {
    let r = word & ((1u64 << 63) - 1);
    // Syndromes S_j = r(alpha^j), j = 1..22.
    let mut s = [0u8; 23];
    let mut any = false;
    for (j, sj) in s.iter_mut().enumerate().skip(1) {
        let mut acc = 0u8;
        let mut bits = r;
        while bits != 0 {
            let k = bits.trailing_zeros() as usize;
            acc ^= exp(j * k);
            bits &= bits - 1;
        }
        *sj = acc;
        any |= acc != 0;
    }
    if !any {
        return Some(((r >> 47) as u16, 0));
    }
    // Berlekamp-Massey.
    let mut lam = [0u8; 24];
    let mut b = [0u8; 24];
    lam[0] = 1;
    b[0] = 1;
    let mut l = 0usize;
    let mut m = 1usize;
    let mut bb = 1u8;
    for n in 0..22usize {
        let mut d = s.get(n + 1).copied().unwrap_or(0);
        for i in 1..=l {
            d ^= mul(
                lam.get(i).copied().unwrap_or(0),
                s.get(n + 1 - i).copied().unwrap_or(0),
            );
        }
        if d == 0 {
            m += 1;
            continue;
        }
        let coef = div(d, bb);
        let t = lam;
        for i in 0..24usize {
            if let (Some(bi), true) = (b.get(i).copied(), i + m < 24) {
                if let Some(x) = lam.get_mut(i + m) {
                    *x ^= mul(coef, bi);
                }
            }
        }
        if 2 * l <= n {
            l = n + 1 - l;
            b = t;
            bb = d;
            m = 1;
        } else {
            m += 1;
        }
    }
    if l > 11 {
        return None;
    }
    // Chien search over the 63 positions.
    let mut fixed = r;
    let mut found = 0usize;
    for k in 0..63usize {
        // error at x^k if Lambda(alpha^-k) == 0
        let mut v = 0u8;
        for (i, &c) in lam.iter().enumerate().take(l + 1) {
            if c != 0 {
                v ^= mul(c, exp((63 - k) * i % 63));
            }
        }
        if v == 0 {
            fixed ^= 1u64 << k;
            found += 1;
        }
    }
    if found != l {
        return None;
    }
    // Check: the corrected word must have zero syndromes.
    for j in 1..=22usize {
        let mut acc = 0u8;
        let mut bits = fixed;
        while bits != 0 {
            let k = bits.trailing_zeros() as usize;
            acc ^= exp(j * k);
            bits &= bits - 1;
        }
        if acc != 0 {
            return None;
        }
    }
    Some(((fixed >> 47) as u16, found as u32))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn generator_matches_the_published_octal() {
        assert_eq!(generator(), 0o6331141367235453);
    }

    fn encode(info: u16) -> u64 {
        let g = generator();
        let mut r = u64::from(info) << 47;
        for k in (47..63).rev() {
            if r & (1 << k) != 0 {
                r ^= g << (k - 47);
            }
        }
        (u64::from(info) << 47) | r
    }

    #[test]
    fn clean_word_and_eleven_errors() {
        let mut seed = 12345u64;
        let mut rnd = || {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            seed
        };
        for t in 0..400u32 {
            let info = (rnd() & 0xFFFF) as u16;
            let c = encode(info);
            assert_eq!(decode(c), Some((info, 0)));
            let ne = (t % 12) as usize;
            let mut e = 0u64;
            while (e.count_ones() as usize) < ne {
                e |= 1 << (rnd() % 63);
            }
            assert_eq!(decode(c ^ e), Some((info, ne as u32)), "t={t}");
        }
    }
}
