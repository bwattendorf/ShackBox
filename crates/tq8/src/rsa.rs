//! RSA: the private operation with the CRT values a `.p12` holds, the
//! public operation (the self-check), and PKCS #1 v1.5 signature padding
//! for SHA-1 (RFC 8017). The ARRL logbook service's per-contact signature
//! is `RSA(SHA-1(signdata))` with the certificate's key, and TQSL makes
//! 1024-bit keys (docs/LOGGING_DESIGN.md B4.2).
//!
//! Every signature is verified with the public key before any byte is
//! returned: a failed check returns [`Error::SignCheckFailed`] and no
//! bytes, which also blocks the fault-attack where one bad CRT signature
//! leaks a prime.

use crate::bignum::{add, eq, ge, modexp, modreduce, mul, sub, Big};
use crate::{Error, Result};

/// The DER DigestInfo prefix for SHA-1 (algorithm id 1.3.14.3.2.26, NULL
/// parameters, then a 20-byte OCTET STRING), from RFC 8017 and FIPS 180.
const SHA1_DIGESTINFO_PREFIX: [u8; 15] = [
    0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14,
];

/// Largest modulus in bytes we accept (2048 bits).
pub const MAX_K: usize = 256;

/// An RSA private key with its CRT values (as a `.p12` stores them).
pub struct RsaPrivate {
    n: Big,
    e: Big,
    p: Big,
    q: Big,
    dp: Big,
    dq: Big,
    qinv: Big,
    k: usize,
}

/// An RSA public key, for the self-check and the host tool.
pub struct RsaPublic {
    n: Big,
    e: Big,
    k: usize,
}

impl RsaPrivate {
    /// Build from big-endian components (a leading zero byte is allowed).
    #[allow(clippy::too_many_arguments)]
    pub fn from_components(
        n: &[u8],
        e: &[u8],
        p: &[u8],
        q: &[u8],
        dp: &[u8],
        dq: &[u8],
        qinv: &[u8],
    ) -> Result<RsaPrivate> {
        let n = Big::from_be(n)?;
        let k = n.byte_len();
        if k == 0 || k > MAX_K {
            return Err(Error::BadInput);
        }
        Ok(RsaPrivate {
            n,
            e: Big::from_be(e)?,
            p: Big::from_be(p)?,
            q: Big::from_be(q)?,
            dp: Big::from_be(dp)?,
            dq: Big::from_be(dq)?,
            qinv: Big::from_be(qinv)?,
            k,
        })
    }

    pub fn modulus_bytes(&self) -> usize {
        self.k
    }

    /// Is `n` (big-endian, as a certificate has it) this key's modulus?
    pub fn has_modulus(&self, n: &[u8]) -> bool {
        Big::from_be(n).is_ok_and(|n| eq(&n, &self.n))
    }

    pub fn public(&self) -> RsaPublic {
        RsaPublic {
            n: self.n,
            e: self.e,
            k: self.k,
        }
    }

    /// The RSA private operation by CRT: `c^d mod n`.
    fn crt(&self, c: &Big) -> Result<Big> {
        let cp = modreduce(c, &self.p)?;
        let cq = modreduce(c, &self.q)?;
        let m1 = modexp(&cp, &self.dp, &self.p)?;
        let m2 = modexp(&cq, &self.dq, &self.q)?;
        // diff = (m1 - m2) mod p, kept non-negative.
        let diff = if ge(&m1, &m2) {
            sub(&m1, &m2).0
        } else {
            let (t, _) = add(&m1, &self.p);
            sub(&t, &m2).0
        };
        // h = qInv * diff mod p
        let h = modreduce(&mul(&self.qinv, &diff)?, &self.p)?;
        // s = m2 + h*q
        let (s, _) = add(&m2, &mul(&h, &self.q)?);
        Ok(s)
    }

    /// Sign `hash` (SHA-1, 20 bytes) with PKCS #1 v1.5, writing the
    /// signature (modulus-length bytes) into `out`; returns its length.
    /// The signature is checked against the public key first.
    pub fn sign_sha1(&self, hash: &[u8; 20], out: &mut [u8]) -> Result<usize> {
        let mut em = [0u8; MAX_K];
        build_em_sha1(hash, self.k, &mut em)?;
        let em_slice = em.get(..self.k).ok_or(Error::BadInput)?;
        let c = Big::from_be(em_slice)?;
        let s = self.crt(&c)?;
        // self-check: s^e mod n must equal the padded message
        let v = modexp(&s, &self.e, &self.n)?;
        if !eq(&v, &c) {
            return Err(Error::SignCheckFailed);
        }
        if out.len() < self.k {
            return Err(Error::OutputTooSmall);
        }
        let dst = out.get_mut(..self.k).ok_or(Error::OutputTooSmall)?;
        s.to_be(dst)?;
        Ok(self.k)
    }
}

impl RsaPublic {
    pub fn from_components(n: &[u8], e: &[u8]) -> Result<RsaPublic> {
        let n = Big::from_be(n)?;
        let k = n.byte_len();
        if k == 0 || k > MAX_K {
            return Err(Error::BadInput);
        }
        Ok(RsaPublic {
            n,
            e: Big::from_be(e)?,
            k,
        })
    }

    pub fn modulus_bytes(&self) -> usize {
        self.k
    }

    /// Check a PKCS #1 v1.5 SHA-1 signature over `hash`. True if it is good.
    pub fn verify_sha1(&self, hash: &[u8; 20], sig: &[u8]) -> bool {
        if sig.len() != self.k {
            return false;
        }
        let s = match Big::from_be(sig) {
            Ok(s) => s,
            Err(_) => return false,
        };
        // s must be < n
        if ge(&s, &self.n) {
            return false;
        }
        let v = match modexp(&s, &self.e, &self.n) {
            Ok(v) => v,
            Err(_) => return false,
        };
        let mut want = [0u8; MAX_K];
        if build_em_sha1(hash, self.k, &mut want).is_err() {
            return false;
        }
        let want_c = match Big::from_be(want.get(..self.k).unwrap_or(&[])) {
            Ok(c) => c,
            Err(_) => return false,
        };
        eq(&v, &want_c)
    }
}

/// Build the PKCS #1 v1.5 encoded message EM for a SHA-1 digest into the
/// first `k` bytes of `out`: `00 01 FF..FF 00 T`, T = DigestInfo || hash.
fn build_em_sha1(hash: &[u8; 20], k: usize, out: &mut [u8]) -> Result<()> {
    let tlen = SHA1_DIGESTINFO_PREFIX.len() + 20; // 35
    if k < tlen + 11 || k > out.len() {
        return Err(Error::BadInput);
    }
    for b in out.iter_mut().take(k) {
        *b = 0;
    }
    if let Some(c) = out.get_mut(1) {
        *c = 0x01;
    }
    let pslen = k - 3 - tlen;
    for i in 2..2 + pslen {
        if let Some(c) = out.get_mut(i) {
            *c = 0xff;
        }
    }
    // out[2+pslen] is the 0x00 separator (already zero).
    let tstart = 3 + pslen;
    if let Some(d) = out.get_mut(tstart..tstart + SHA1_DIGESTINFO_PREFIX.len()) {
        d.copy_from_slice(&SHA1_DIGESTINFO_PREFIX);
    }
    let hstart = tstart + SHA1_DIGESTINFO_PREFIX.len();
    if let Some(d) = out.get_mut(hstart..hstart + 20) {
        d.copy_from_slice(hash);
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::sha1;

    fn unhex(s: &str) -> std::vec::Vec<u8> {
        let b = s.as_bytes();
        let mut out = std::vec::Vec::with_capacity(b.len() / 2);
        let mut i = 0;
        while i + 1 < b.len() {
            let hi = hv(b[i]);
            let lo = hv(b[i + 1]);
            out.push((hi << 4) | lo);
            i += 2;
        }
        out
    }
    fn hv(c: u8) -> u8 {
        match c {
            b'0'..=b'9' => c - b'0',
            b'a'..=b'f' => c - b'a' + 10,
            _ => 0,
        }
    }

    // A made-up 1024-bit key from OpenSSL (never a real certificate key).
    const N: &str = "00d7df181eb03ea122d18e8a220563c5f5ecd72cba27e022b250d6d96ea0fbd401846e2861b402c74d2b4c3951b8b91c9d19bd58da060765ece401ec03aa317304035eb9754622586e3ec660d0ccf277a4a41b91e8cfafba760ce56b0d6e103ca60ee853e2d6fd99a612ce557ef0b45de4f0a2c4a86db307d84463cb1b263449a5";
    const E: &str = "010001";
    const P: &str = "00ff89db01af87ea0a82e01d542a5994f96f3b9ba9b908f4fae178c95f3ff2c7c35f532ff7e56da30cd4e48666eab463889732336f307f1cb3390205d71b70ca9b";
    const Q: &str = "00d842e6350b6c1d0e1a74f4351b6218a6a1549f75116203db23ed7ed0001d75dc0585b5e80d1957c26dceb1dec518a492c6c01afe71558739daab2deb8ee960bf";
    const DP: &str = "79a7477c25f4ae9712775f7f122a53a1ec329488d86e4b32a4e4bbf97c983841eabfcfb654a33d5c7e7dccfe71fe2ee478168e26011082b9500a867d41b310c1";
    const DQ: &str = "00a5eea6cdfa86a8c082824c4257516c52a624d4f8b12ec080ab4f75e6c8bfd207d0e0e8533581c57974618ccebdf20b8c671d4d58ffc2bd3021dd082dde88a8e7";
    const QINV: &str = "5daf34cb16aee9ec987ba72b1c2e6b9c599bee55805e6816872cd9b34c16be5df6a7b986bd8cd57daa2d3214121d92c72893b64ad571223cb6cb4e759326ed04";

    // openssl dgst -sha1 -sign of "ShackBox tq8 test\n".
    const SIG: &str = "75fbdec97e507c029eef6354d3654169f1a5f05eef7b3d064613db257b12b76e4bfe1efa100901791c3b214a94acda3a1ca727b18118375962b009e89f0cc9a7ffabf2d488c4a73682c81e259af44f9206884e808e24d19634cad0903df62716401b5709075091d829e200dd133bcbb2c938ed610b20235ca5fdec10b20b20d5";

    fn key() -> RsaPrivate {
        RsaPrivate::from_components(
            &unhex(N),
            &unhex(E),
            &unhex(P),
            &unhex(Q),
            &unhex(DP),
            &unhex(DQ),
            &unhex(QINV),
        )
        .unwrap()
    }

    #[test]
    fn sign_equals_openssl() {
        let k = key();
        let hash = sha1::sha1(b"ShackBox tq8 test\n");
        let mut sig = [0u8; 256];
        let n = k.sign_sha1(&hash, &mut sig).unwrap();
        assert_eq!(n, 128);
        assert_eq!(&sig[..n], unhex(SIG).as_slice());
    }

    #[test]
    fn self_check_and_verify() {
        let k = key();
        let pubk = k.public();
        let hash = sha1::sha1(b"ShackBox tq8 test\n");
        let mut sig = [0u8; 256];
        let n = k.sign_sha1(&hash, &mut sig).unwrap();
        assert!(pubk.verify_sha1(&hash, &sig[..n]));
        // A different message does not verify.
        let other = sha1::sha1(b"not the message");
        assert!(!pubk.verify_sha1(&other, &sig[..n]));
        // A flipped bit does not verify.
        let mut bad = sig;
        bad[64] ^= 1;
        assert!(!pubk.verify_sha1(&hash, &bad[..n]));
    }

    /// A wrong step of the CRT gives a signature that lets anyone work out
    /// the key's primes (Boneh, DeMillo and Lipton, 1997): whatever part of
    /// the key was damaged, no byte of it comes out.
    #[test]
    fn a_wrong_signature_never_leaves() {
        let good = [N, E, P, Q, DP, DQ, QINV].map(unhex);
        let hash = sha1::sha1(b"ShackBox tq8 test\n");
        for part in 1..good.len() {
            let mut c = good.clone();
            let last = c[part].len() - 1;
            c[part][last] ^= 2; // (2: the primes stay odd)
            let k = RsaPrivate::from_components(&c[0], &c[1], &c[2], &c[3], &c[4], &c[5], &c[6])
                .unwrap();
            let mut sig = [0u8; 256];
            assert!(
                matches!(k.sign_sha1(&hash, &mut sig), Err(Error::SignCheckFailed)),
                "part {part}"
            );
            assert_eq!(sig, [0u8; 256], "part {part}");
        }
    }

    #[test]
    fn public_from_components_verifies() {
        let pubk = RsaPublic::from_components(&unhex(N), &unhex(E)).unwrap();
        let hash = sha1::sha1(b"ShackBox tq8 test\n");
        assert!(pubk.verify_sha1(&hash, &unhex(SIG)));
    }

    #[test]
    fn short_modulus_refused() {
        // k too small for the SHA-1 DigestInfo + padding.
        let n = [0x03u8; 40]; // 40 bytes < 35 + 11
        let r = RsaPrivate::from_components(&n, &unhex(E), &[1], &[1], &[1], &[1], &[1]);
        let k = r.unwrap();
        let hash = [0u8; 20];
        let mut sig = [0u8; 256];
        assert!(matches!(k.sign_sha1(&hash, &mut sig), Err(Error::BadInput)));
    }
}
