//! Reed-Solomon over GF(256), systematic, shortened: `rs_len` parity bytes
//! after up to `255 - rs_len` data bytes, correcting up to `rs_len / 2`
//! wrong bytes.
//!
//! Written here from the textbook algorithm (generator polynomial division
//! to encode; syndromes, Berlekamp-Massey, Chien search and Forney to
//! decode). ARDOP's spec says only "RS FEC"; ardopcf takes its Reed-Solomon
//! code from a library in its `lib/` directory, which is under other
//! licences and was deliberately NOT read. The conventions were instead
//! measured by running ardopcf 1.0.4.1.3's encoder as a black box (known
//! data in, parity compared; 320 random blocks of every ARDOP parity length
//! agree): field polynomial 0x11D with alpha = x, the first data byte the
//! highest power, parity appended highest power first, and for `n` parity
//! bytes the generator's roots alpha^(255-n) .. alpha^254, that is
//! alpha^-n .. alpha^-1 (see [`fcr`]).

/// Field polynomial x^8 + x^4 + x^3 + x^2 + 1.
const POLY: u16 = 0x11D;

/// Exponent of the generator's first root for `n` parity bytes: ardopcf's
/// codes have roots alpha^(255-n) .. alpha^254.
fn fcr(n: usize) -> usize {
    255 - n
}
/// Most parity bytes handled (16QAM frames use 64).
pub const MAX_PARITY: usize = 64;

struct Tables {
    exp: [u8; 512],
    log: [u8; 256],
}

const fn build() -> Tables {
    let mut exp = [0u8; 512];
    let mut log = [0u8; 256];
    let mut x: u16 = 1;
    let mut i = 0;
    while i < 255 {
        exp[i] = x as u8;
        log[x as usize] = i as u8;
        x <<= 1;
        if x & 0x100 != 0 {
            x ^= POLY;
        }
        i += 1;
    }
    while i < 512 {
        exp[i] = exp[i - 255];
        i += 1;
    }
    Tables { exp, log }
}

static T: Tables = build();

fn mul(a: u8, b: u8) -> u8 {
    if a == 0 || b == 0 {
        0
    } else {
        T.exp[T.log[a as usize] as usize + T.log[b as usize] as usize]
    }
}

fn div(a: u8, b: u8) -> u8 {
    // b is never 0 where this is called (checked by callers).
    if a == 0 || b == 0 {
        0
    } else {
        T.exp[T.log[a as usize] as usize + 255 - T.log[b as usize] as usize]
    }
}

/// alpha^e for any e >= 0.
fn alpha(e: usize) -> u8 {
    T.exp[e % 255]
}

/// Why a block could not be encoded or corrected.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum RsError {
    /// Lengths out of range (parity 2..=64 and even, block at most 255).
    Length,
    /// More errors than the code can correct (detected).
    Uncorrectable,
}

/// Generator polynomial g(x) = (x - a^f)(x - a^(f+1))...(x - a^(f+n-1)),
/// f = [`fcr`]`(n)`, highest power first, `n + 1` coefficients in `g[..=n]`.
fn generator(n: usize, g: &mut [u8; MAX_PARITY + 1]) {
    g.fill(0);
    g[0] = 1;
    for i in 0..n {
        let root = alpha(i + fcr(n));
        // multiply by (x + root): new[j] = g[j] + root * g[j-1], highest first
        let mut j = i + 1;
        while j > 0 {
            g[j] ^= mul(g[j - 1], root);
            j -= 1;
        }
    }
}

/// Compute the `parity.len()` RS bytes of `data`.
pub fn encode(data: &[u8], parity: &mut [u8]) -> Result<(), RsError> {
    let n = parity.len();
    if !(2..=MAX_PARITY).contains(&n) || !n.is_multiple_of(2) || data.len() + n > 255 {
        return Err(RsError::Length);
    }
    let mut g = [0u8; MAX_PARITY + 1];
    generator(n, &mut g);
    parity.fill(0);
    for &d in data {
        let fb = d ^ parity[0];
        parity.copy_within(1.., 0);
        parity[n - 1] = 0;
        if fb != 0 {
            for j in 0..n {
                parity[j] ^= mul(fb, g[j + 1]);
            }
        }
    }
    Ok(())
}

/// Correct `block` (data followed by `rs_len` parity bytes) in place.
/// Returns how many bytes were changed.
pub fn decode(block: &mut [u8], rs_len: usize) -> Result<usize, RsError> {
    let len = block.len();
    if !(2..=MAX_PARITY).contains(&rs_len)
        || !rs_len.is_multiple_of(2)
        || len > 255
        || len <= rs_len
    {
        return Err(RsError::Length);
    }
    // Syndromes S_j = c(a^(j+f)), j = 0..rs_len, f = fcr(rs_len).
    let f = fcr(rs_len);
    let mut s = [0u8; MAX_PARITY];
    let mut any = false;
    for (j, sj) in s.iter_mut().enumerate().take(rs_len) {
        let x = alpha(j + f);
        let mut acc = 0u8;
        for &b in block.iter() {
            acc = mul(acc, x) ^ b;
        }
        *sj = acc;
        any |= acc != 0;
    }
    if !any {
        return Ok(0);
    }
    // Berlekamp-Massey: error locator lambda(x), lowest power first.
    let mut lambda = [0u8; MAX_PARITY + 1];
    let mut prev = [0u8; MAX_PARITY + 1];
    lambda[0] = 1;
    prev[0] = 1;
    let mut l = 0usize;
    let mut m = 1usize;
    let mut b = 1u8;
    for r in 0..rs_len {
        let mut d = s[r];
        for i in 1..=l {
            d ^= mul(lambda[i], s[r - i]);
        }
        if d == 0 {
            m += 1;
            continue;
        }
        let coef = div(d, b);
        let t = lambda;
        for i in m..=MAX_PARITY {
            lambda[i] ^= mul(coef, prev[i - m]);
        }
        if 2 * l <= r {
            l = r + 1 - l;
            prev = t;
            b = d;
            m = 1;
        } else {
            m += 1;
        }
    }
    if l == 0 || 2 * l > rs_len {
        return Err(RsError::Uncorrectable);
    }
    // Omega(x) = S(x) lambda(x) mod x^rs_len, lowest power first.
    let mut omega = [0u8; MAX_PARITY];
    for i in 0..rs_len {
        let mut acc = 0u8;
        for j in 0..=i.min(l) {
            acc ^= mul(lambda[j], s[i - j]);
        }
        omega[i] = acc;
    }
    // Chien search over the positions present in the (shortened) block.
    // Position p (power of x) is byte len-1-p; its locator is a^p.
    let mut found = 0usize;
    let mut fixes = [(0usize, 0u8); MAX_PARITY / 2];
    for p in 0..len {
        let xinv = alpha(255 - p % 255); // a^-p
        let mut v = 0u8;
        let mut xi = 1u8;
        for &c in lambda.iter().take(l + 1) {
            v ^= mul(c, xi);
            xi = mul(xi, xinv);
        }
        if v != 0 {
            continue;
        }
        // Forney: e = X^(1-f) * omega(X^-1) / lambda'(X^-1).
        let mut num = 0u8;
        let mut xi = 1u8;
        for &c in omega.iter().take(rs_len) {
            num ^= mul(c, xi);
            xi = mul(xi, xinv);
        }
        let mut den = 0u8;
        let mut xi = 1u8; // X^-(i-1) for odd i
        let xinv2 = mul(xinv, xinv);
        let mut i = 1;
        while i <= l {
            den ^= mul(lambda[i], xi);
            xi = mul(xi, xinv2);
            i += 2;
        }
        if den == 0 || found >= l {
            return Err(RsError::Uncorrectable);
        }
        // e = X^(1 - f) * num / den; X = a^p, and 1 - f = 256 - f mod 255.
        let e = mul(alpha(p * ((256 - f) % 255)), div(num, den));
        fixes[found] = (len - 1 - p, e);
        found += 1;
    }
    if found != l {
        return Err(RsError::Uncorrectable);
    }
    for &(pos, e) in fixes.iter().take(found) {
        block[pos] ^= e;
    }
    Ok(found)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Parity computed by ardopcf 1.0.4.1.3's own Reed-Solomon encoder
    /// (`rs_append()` in its `lib/`, linked into a probe program and run;
    /// its source was not read) for the block sizes ARDOP uses, data byte
    /// i = (37 i + 5) mod 256. See docs/PROVENANCE.md.
    const ARDOPCF_PARITY: [(usize, &str); 8] = [
        (12, "5547aea3"),
        (19, "3f1d79c1"),
        (19, "fc1a4d15e1ceb41e"),
        (35, "e158873e55345c55"),
        (67, "a7f3c773a82b39c2d1b1014f597cf261"),
        (
            67,
            "684d5e5f48317418c5c8411b8c111427d063f8132d0020ca1099e697cc1e14c5",
        ),
        (
            111,
            "233653c0b89e2d9d185bbf6eed50337b1d23a326fb35b51fe08c971f4869042354717b6f",
        ),
        (
            131,
            "ddc1b40ae463b64c47b1dc85824d283a020e19ba0d1c732f40f9dca599e2b427\
             79581450652bc22764776ea4eca0e7c6eaccd4c8fc97135d33cf35dec3ae27fb",
        ),
    ];

    fn unhex(s: &str) -> Vec<u8> {
        let b = s.as_bytes();
        (0..b.len() / 2)
            .map(|i| {
                u8::from_str_radix(core::str::from_utf8(&b[2 * i..2 * i + 2]).unwrap(), 16).unwrap()
            })
            .collect()
    }

    #[test]
    fn parity_matches_ardopcf() {
        for &(k, hex) in &ARDOPCF_PARITY {
            let want = unhex(hex);
            let n = want.len();
            let data: Vec<u8> = (0..k).map(|i| (i * 37 + 5) as u8).collect();
            let mut par = vec![0u8; n];
            encode(&data, &mut par).unwrap();
            assert_eq!(par, want, "k={k} n={n}");
            // ardopcf's codeword reads as error free, and is corrected with
            // errors put in it.
            let mut block = data.clone();
            block.extend_from_slice(&want);
            assert_eq!(decode(&mut block, n), Ok(0), "k={k} n={n}");
            let good = block.clone();
            block[0] ^= 0x5A;
            block[k] ^= 0x01;
            assert_eq!(decode(&mut block, n), Ok(2), "k={k} n={n}");
            assert_eq!(block, good);
        }
    }

    struct Rng(u64);
    impl Rng {
        fn next(&mut self) -> u32 {
            self.0 = self
                .0
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            (self.0 >> 33) as u32
        }
    }

    #[test]
    fn field_tables_are_a_permutation() {
        let mut seen = [false; 256];
        for i in 0..255 {
            let v = T.exp[i] as usize;
            assert!(!seen[v] && v != 0);
            seen[v] = true;
            assert_eq!(T.log[v] as usize, i);
        }
        for a in 1..=255u16 {
            for b in [1u8, 2, 3, 0x53, 0xCA, 0xFF] {
                assert_eq!(div(mul(a as u8, b), b), a as u8);
            }
        }
    }

    #[test]
    fn codeword_has_zero_syndromes_and_roots() {
        let data: Vec<u8> = (0..30).map(|i| (i * 37 + 5) as u8).collect();
        let mut par = [0u8; 8];
        encode(&data, &mut par).unwrap();
        let mut block = data.clone();
        block.extend_from_slice(&par);
        for j in 0..8 {
            let x = alpha(j + fcr(8));
            let v = block.iter().fold(0u8, |acc, &b| mul(acc, x) ^ b);
            assert_eq!(v, 0, "root a^{}", j + fcr(8));
        }
        assert_eq!(decode(&mut block, 8), Ok(0));
    }

    #[test]
    fn corrects_up_to_half_the_parity_at_every_ardop_size() {
        let mut rng = Rng(7);
        // (data incl. count and CRC, parity) of the ARDOP blocks
        for &(k, n) in &[
            (12usize, 4usize),
            (19, 4),
            (19, 8),
            (35, 8),
            (67, 16),
            (67, 32),
            (111, 36),
            (131, 64),
        ] {
            for trial in 0..40 {
                let data: Vec<u8> = (0..k).map(|_| rng.next() as u8).collect();
                let mut par = vec![0u8; n];
                encode(&data, &mut par).unwrap();
                let mut block = data.clone();
                block.extend_from_slice(&par);
                let good = block.clone();
                let nerr = trial % (n / 2 + 1);
                let mut used = vec![false; block.len()];
                for _ in 0..nerr {
                    let mut p = rng.next() as usize % block.len();
                    while used[p] {
                        p = (p + 1) % block.len();
                    }
                    used[p] = true;
                    block[p] ^= 1 + (rng.next() % 255) as u8;
                }
                assert_eq!(decode(&mut block, n), Ok(nerr), "k={k} n={n} errors={nerr}");
                assert_eq!(block, good);
            }
        }
    }

    #[test]
    fn too_many_errors_are_almost_always_detected() {
        let mut rng = Rng(11);
        let (k, n) = (67usize, 32usize);
        let mut wrong = 0;
        for _ in 0..300 {
            let data: Vec<u8> = (0..k).map(|_| rng.next() as u8).collect();
            let mut par = vec![0u8; n];
            encode(&data, &mut par).unwrap();
            let mut block = data.clone();
            block.extend_from_slice(&par);
            let good = block.clone();
            for _ in 0..(n / 2 + 4) {
                let p = rng.next() as usize % block.len();
                block[p] ^= 1 + (rng.next() % 255) as u8;
            }
            if decode(&mut block, n).is_ok() && block != good {
                wrong += 1;
            }
        }
        // A miscorrection into another codeword is possible but rare.
        assert!(wrong <= 3, "{wrong} miscorrections");
    }

    #[test]
    fn bad_lengths_are_refused() {
        let mut p = [0u8; 3];
        assert_eq!(encode(&[1, 2], &mut p), Err(RsError::Length));
        let mut p = [0u8; 66];
        assert_eq!(encode(&[1, 2], &mut p), Err(RsError::Length));
        let mut p = [0u8; 4];
        assert_eq!(encode(&[0u8; 252], &mut p), Err(RsError::Length));
        let mut b = [0u8; 4];
        assert_eq!(decode(&mut b, 4), Err(RsError::Length));
    }
}
