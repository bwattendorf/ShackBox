//! SHA-1 (FIPS 180-4 / RFC 3174) and HMAC-SHA-1 (RFC 2104), written from
//! the standards. SHA-1 is needed only because the ARRL logbook service's
//! signatures are RSA over SHA-1 and because OpenSSL's default `.p12` MAC
//! and PBKDF2 PRF can be HMAC-SHA-1; it is not used for anything new.
//!
//! No allocation and no panics: indexing is through `get`/`get_mut` and
//! fixed arrays, as the rest of the crate.

const H0: [u32; 5] = [
    0x6745_2301,
    0xefcd_ab89,
    0x98ba_dcfe,
    0x1032_5476,
    0xc3d2_e1f0,
];

/// A running SHA-1.
#[derive(Clone)]
pub struct Sha1 {
    h: [u32; 5],
    block: [u8; 64],
    fill: usize,
    total: u64,
}

impl Default for Sha1 {
    fn default() -> Self {
        Self::new()
    }
}

impl Sha1 {
    pub const fn new() -> Self {
        Sha1 {
            h: H0,
            block: [0; 64],
            fill: 0,
            total: 0,
        }
    }

    fn compress(h: &mut [u32; 5], block: &[u8; 64]) {
        let mut w = [0u32; 80];
        for (i, c) in block.chunks_exact(4).enumerate() {
            if let (Some(wi), [a, b, cc, d]) = (w.get_mut(i), c) {
                *wi = u32::from_be_bytes([*a, *b, *cc, *d]);
            }
        }
        for i in 16..80 {
            // w[i] = rotl1(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16])
            let x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
            w[i] = x.rotate_left(1);
        }
        let [mut a, mut b, mut c, mut d, mut e] = *h;
        for (i, wi) in w.iter().enumerate() {
            let (f, k) = match i {
                0..=19 => ((b & c) | ((!b) & d), 0x5a82_7999u32),
                20..=39 => (b ^ c ^ d, 0x6ed9_eba1),
                40..=59 => ((b & c) | (b & d) | (c & d), 0x8f1b_bcdc),
                _ => (b ^ c ^ d, 0xca62_c1d6),
            };
            let t = a
                .rotate_left(5)
                .wrapping_add(f)
                .wrapping_add(e)
                .wrapping_add(k)
                .wrapping_add(*wi);
            e = d;
            d = c;
            c = b.rotate_left(30);
            b = a;
            a = t;
        }
        for (x, y) in h.iter_mut().zip([a, b, c, d, e]) {
            *x = x.wrapping_add(y);
        }
    }

    pub fn update(&mut self, data: &[u8]) {
        self.total = self.total.wrapping_add(data.len() as u64);
        for &b in data {
            if let Some(s) = self.block.get_mut(self.fill) {
                *s = b;
            }
            self.fill += 1;
            if self.fill == 64 {
                let blk = self.block;
                Self::compress(&mut self.h, &blk);
                self.fill = 0;
            }
        }
    }

    pub fn finish(mut self) -> [u8; 20] {
        let bits = self.total.wrapping_mul(8);
        self.update_pad(0x80);
        while self.fill != 56 {
            self.update_pad(0);
        }
        for b in bits.to_be_bytes() {
            self.update_pad(b);
        }
        let mut out = [0u8; 20];
        for (o, h) in out.chunks_exact_mut(4).zip(self.h) {
            o.copy_from_slice(&h.to_be_bytes());
        }
        out
    }

    /// Padding bytes do not count toward the length.
    fn update_pad(&mut self, b: u8) {
        let t = self.total;
        self.update(&[b]);
        self.total = t;
    }
}

/// SHA-1 of `data`.
pub fn sha1(data: &[u8]) -> [u8; 20] {
    let mut s = Sha1::new();
    s.update(data);
    s.finish()
}

/// HMAC-SHA-1 of the concatenation of `parts` under `key` (RFC 2104).
pub fn hmac(key: &[u8], parts: &[&[u8]]) -> [u8; 20] {
    let mut k = [0u8; 64];
    if key.len() > 64 {
        if let Some(d) = k.get_mut(..20) {
            d.copy_from_slice(&sha1(key));
        }
    } else if let Some(d) = k.get_mut(..key.len()) {
        d.copy_from_slice(key);
    }
    let mut ipad = [0x36u8; 64];
    let mut opad = [0x5cu8; 64];
    for ((i, o), kk) in ipad.iter_mut().zip(opad.iter_mut()).zip(k) {
        *i ^= kk;
        *o ^= kk;
    }
    let mut inner = Sha1::new();
    inner.update(&ipad);
    for p in parts {
        inner.update(p);
    }
    let ih = inner.finish();
    let mut outer = Sha1::new();
    outer.update(&opad);
    outer.update(&ih);
    outer.finish()
}

/// Compare two byte strings without stopping at the first difference.
pub fn same(a: &[u8], b: &[u8]) -> bool {
    a.len() == b.len() && a.iter().zip(b).fold(0u8, |acc, (x, y)| acc | (x ^ y)) == 0
}

#[cfg(test)]
mod tests {
    use super::*;

    fn hx(h: &[u8]) -> [u8; 64] {
        let mut out = [0u8; 64];
        let digs = b"0123456789abcdef";
        for (i, &b) in h.iter().enumerate() {
            if let (Some(hi), Some(lo)) = (out.get_mut(i * 2), digs.get((b >> 4) as usize)) {
                *hi = *lo;
            }
            if let (Some(lo), Some(c)) = (out.get_mut(i * 2 + 1), digs.get((b & 0xf) as usize)) {
                *lo = *c;
            }
        }
        out
    }

    fn hexeq(got: &[u8], want: &str) {
        let h = hx(got);
        assert_eq!(&h[..got.len() * 2], want.as_bytes(), "hex mismatch");
    }

    // FIPS 180-4 / RFC 3174 known answers.
    #[test]
    fn empty() {
        hexeq(&sha1(b""), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    }

    #[test]
    fn abc() {
        hexeq(&sha1(b"abc"), "a9993e364706816aba3e25717850c26c9cd0d89d");
    }

    #[test]
    fn two_blocks() {
        hexeq(
            &sha1(b"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
            "84983e441c3bd26ebaae4aa1f95129e5e54670f1",
        );
    }

    #[test]
    fn million_a() {
        let mut s = Sha1::new();
        for _ in 0..1000 {
            s.update(&[b'a'; 1000]);
        }
        hexeq(&s.finish(), "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
    }

    // RFC 2202 HMAC-SHA-1 test vectors.
    #[test]
    fn hmac_rfc2202_1() {
        let key = [0x0b; 20];
        hexeq(
            &hmac(&key, &[b"Hi There"]),
            "b617318655057264e28bc0b6fb378c8ef146be00",
        );
    }

    #[test]
    fn hmac_rfc2202_2() {
        hexeq(
            &hmac(b"Jefe", &[b"what do ya want for nothing?"]),
            "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79",
        );
    }

    #[test]
    fn hmac_long_key() {
        let key = [0xaa; 80];
        hexeq(
            &hmac(
                &key,
                &[b"Test Using Larger Than Block-Size Key - Hash Key First"],
            ),
            "aa4ae5e15272d00e95705637ce8a3b55ed402112",
        );
    }

    #[test]
    fn same_is_constant_timeish() {
        assert!(same(b"abc", b"abc"));
        assert!(!same(b"abc", b"abd"));
        assert!(!same(b"abc", b"ab"));
    }
}
