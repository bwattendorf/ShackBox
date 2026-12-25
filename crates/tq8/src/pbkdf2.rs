//! PBKDF2 (RFC 8018 section 5.2) with HMAC-SHA-1 and HMAC-SHA-256, and the
//! PKCS #12 key derivation (RFC 7292 appendix B.2) with SHA-1 and SHA-256.
//!
//! PBKDF2 is the PBES2 key stretch OpenSSL writes in a `.p12` (the PRF is
//! named in the parameters; absent, it is HMAC-SHA-1) and the stretch the
//! radio's own sealed store uses (HMAC-SHA-256). The PKCS #12 derivation
//! is only for the file's MAC key (and the old-form PBE the reader
//! refuses). All of it writes into a caller's buffer; no allocation.

use crate::{sha1, sha256, Error, Result};

/// Which hash a derivation uses.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Hash {
    Sha1,
    Sha256,
}

impl Hash {
    /// Digest length in bytes.
    pub const fn digest_len(self) -> usize {
        match self {
            Hash::Sha1 => 20,
            Hash::Sha256 => 32,
        }
    }

    /// Hash `data` into the first `self.len()` bytes of `out`.
    fn digest(self, data: &[u8], out: &mut [u8]) {
        match self {
            Hash::Sha1 => {
                let d = sha1::sha1(data);
                if let Some(o) = out.get_mut(..20) {
                    o.copy_from_slice(&d);
                }
            }
            Hash::Sha256 => {
                let d = sha256::sha256(data);
                if let Some(o) = out.get_mut(..32) {
                    o.copy_from_slice(&d);
                }
            }
        }
    }

}

/// HMAC-SHA-256 of the concatenation of `parts`, written as one call.
fn hmac_sha256_cat(key: &[u8], parts: &[&[u8]], out: &mut [u8; 32]) {
    // webptt::hmac already takes a list of parts and concatenates them.
    *out = sha256::hmac_sha256(key, parts);
}

/// PBKDF2 with HMAC-SHA-1, writing `out.len()` bytes.
pub fn pbkdf2_hmac_sha1(password: &[u8], salt: &[u8], rounds: u32, out: &mut [u8]) -> Result<()> {
    pbkdf2_sha1(password, salt, rounds, out)
}

/// PBKDF2 with HMAC-SHA-256, writing `out.len()` bytes.
pub fn pbkdf2_hmac_sha256(password: &[u8], salt: &[u8], rounds: u32, out: &mut [u8]) -> Result<()> {
    pbkdf2_sha256(password, salt, rounds, out)
}

fn pbkdf2_sha1(password: &[u8], salt: &[u8], rounds: u32, out: &mut [u8]) -> Result<()> {
    if rounds == 0 {
        return Err(Error::BadInput);
    }
    let mut i: u32 = 1;
    let mut off = 0usize;
    while off < out.len() {
        let mut u = sha1::hmac(password, &[salt, &i.to_be_bytes()]);
        let mut t = u;
        for _ in 1..rounds {
            u = sha1::hmac(password, &[&u]);
            for (tb, ub) in t.iter_mut().zip(u.iter()) {
                *tb ^= *ub;
            }
        }
        let n = (out.len() - off).min(20);
        if let (Some(dst), Some(src)) = (out.get_mut(off..off + n), t.get(..n)) {
            dst.copy_from_slice(src);
        }
        off += n;
        i = i.checked_add(1).ok_or(Error::BadInput)?;
    }
    Ok(())
}

fn pbkdf2_sha256(password: &[u8], salt: &[u8], rounds: u32, out: &mut [u8]) -> Result<()> {
    if rounds == 0 {
        return Err(Error::BadInput);
    }
    let mut i: u32 = 1;
    let mut off = 0usize;
    while off < out.len() {
        let mut u = [0u8; 32];
        hmac_sha256_cat(password, &[salt, &i.to_be_bytes()], &mut u);
        let mut t = u;
        for _ in 1..rounds {
            let mut nu = [0u8; 32];
            hmac_sha256_cat(password, &[&u], &mut nu);
            u = nu;
            for (tb, ub) in t.iter_mut().zip(u.iter()) {
                *tb ^= *ub;
            }
        }
        let n = (out.len() - off).min(32);
        if let (Some(dst), Some(src)) = (out.get_mut(off..off + n), t.get(..n)) {
            dst.copy_from_slice(src);
        }
        off += n;
        i = i.checked_add(1).ok_or(Error::BadInput)?;
    }
    Ok(())
}

// --- PKCS #12 key derivation (RFC 7292 appendix B.2) ------------------------

/// The diversifier byte: 1 = encryption key, 2 = IV, 3 = MAC key.
pub const ID_KEY: u8 = 1;
pub const ID_IV: u8 = 2;
pub const ID_MAC: u8 = 3;

const V: usize = 64; // hash block size, bytes (SHA-1 and SHA-256)

// Caller-lent-free fixed bounds. The MAC password is the file's password as
// a BMPString with a terminator: ASCII up to 64 characters is 130 bytes,
// rounded up to a multiple of V is 192. The salt is macSalt, 8 bytes
// usually; allow up to 64.
const MAX_P: usize = 320; // multiple of V, room for a long password
const MAX_S: usize = 128;
const MAX_I: usize = MAX_P + MAX_S;
const MAX_OUT: usize = 64;

/// PKCS #12 derivation: `password` must already be the BMPString with its
/// terminator (or empty for an empty password). Writes `out.len()` bytes.
pub fn p12_kdf(
    hash: Hash,
    id: u8,
    password: &[u8],
    salt: &[u8],
    rounds: u32,
    out: &mut [u8],
) -> Result<()> {
    if rounds == 0 || out.len() > MAX_OUT {
        return Err(Error::BadInput);
    }
    let u = hash.digest_len();

    // D: V bytes all equal to id.
    let mut d = [0u8; V];
    for b in d.iter_mut() {
        *b = id;
    }

    // S and P expanded to a multiple of V (empty if the input is empty).
    let s_len = rounded(salt.len())?;
    let p_len = rounded(password.len())?;
    if s_len > MAX_S || p_len > MAX_P {
        return Err(Error::BadInput);
    }
    let mut i_buf = [0u8; MAX_I];
    let i_len = s_len + p_len;
    fill_repeat(salt, i_buf.get_mut(..s_len).ok_or(Error::BadInput)?);
    fill_repeat(
        password,
        i_buf.get_mut(s_len..i_len).ok_or(Error::BadInput)?,
    );
    let i_slice = i_buf.get_mut(..i_len).ok_or(Error::BadInput)?;

    let mut done = 0usize;
    // Hash input buffer: D || I.
    let mut hin = [0u8; V + MAX_I];
    while done < out.len() {
        // A = Hash^rounds(D || I)
        if let Some(dst) = hin.get_mut(..V) {
            dst.copy_from_slice(&d);
        }
        if let (Some(dst), Some(src)) = (hin.get_mut(V..V + i_len), i_slice.get(..i_len)) {
            dst.copy_from_slice(src);
        }
        let mut a = [0u8; 32];
        hash.digest(hin.get(..V + i_len).ok_or(Error::BadInput)?, &mut a);
        for _ in 1..rounds {
            let mut na = [0u8; 32];
            hash.digest(a.get(..u).ok_or(Error::BadInput)?, &mut na);
            a = na;
        }

        let n = (out.len() - done).min(u);
        if let (Some(dst), Some(src)) = (out.get_mut(done..done + n), a.get(..n)) {
            dst.copy_from_slice(src);
        }
        done += n;
        if done >= out.len() {
            break;
        }

        // B = first V bytes of A repeated.
        let mut b = [0u8; V];
        fill_repeat(a.get(..u).ok_or(Error::BadInput)?, &mut b);

        // For each V-byte block of I: Ij = (Ij + B + 1) mod 2^(V*8).
        let blocks = i_len / V;
        for blk in 0..blocks {
            let start = blk * V;
            if let Some(chunk) = i_slice.get_mut(start..start + V) {
                add_v(chunk, &b);
            }
        }
    }
    Ok(())
}

/// Length rounded up to a multiple of V (0 stays 0).
fn rounded(len: usize) -> Result<usize> {
    if len == 0 {
        return Ok(0);
    }
    let blocks = len.div_ceil(V);
    blocks.checked_mul(V).ok_or(Error::BadInput)
}

/// Fill `out` by repeating `src` (RFC 7292's expansion). If `src` is empty
/// `out` is expected to be empty too.
fn fill_repeat(src: &[u8], out: &mut [u8]) {
    if src.is_empty() {
        return;
    }
    for (i, o) in out.iter_mut().enumerate() {
        if let Some(s) = src.get(i % src.len()) {
            *o = *s;
        }
    }
}

/// `block = (block + b + 1) mod 2^(V*8)`, big-endian, with carry.
fn add_v(block: &mut [u8], b: &[u8; V]) {
    let mut carry: u16 = 1;
    let n = block.len();
    for idx in (0..n).rev() {
        let bb = *b.get(idx).unwrap_or(&0) as u16;
        let cur = *block.get(idx).unwrap_or(&0) as u16;
        let sum = cur + bb + carry;
        if let Some(cell) = block.get_mut(idx) {
            *cell = (sum & 0xff) as u8;
        }
        carry = sum >> 8;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn h2(b: &[u8]) -> [u8; 128] {
        let mut out = [0u8; 128];
        let d = b"0123456789abcdef";
        for (i, &x) in b.iter().enumerate() {
            if let Some(c) = out.get_mut(i * 2) {
                *c = d[(x >> 4) as usize];
            }
            if let Some(c) = out.get_mut(i * 2 + 1) {
                *c = d[(x & 0xf) as usize];
            }
        }
        out
    }
    fn eq(got: &[u8], want: &str) {
        let h = h2(got);
        assert_eq!(&h[..got.len() * 2], want.as_bytes());
    }

    // RFC 6070 PBKDF2-HMAC-SHA-1 test vectors.
    #[test]
    fn rfc6070_1() {
        let mut out = [0u8; 20];
        pbkdf2_hmac_sha1(b"password", b"salt", 1, &mut out).unwrap();
        eq(&out, "0c60c80f961f0e71f3a9b524af6012062fe037a6");
    }
    #[test]
    fn rfc6070_2() {
        let mut out = [0u8; 20];
        pbkdf2_hmac_sha1(b"password", b"salt", 2, &mut out).unwrap();
        eq(&out, "ea6c014dc72d6f8ccd1ed92ace1d41f0d8de8957");
    }
    #[test]
    fn rfc6070_4096() {
        let mut out = [0u8; 20];
        pbkdf2_hmac_sha1(b"password", b"salt", 4096, &mut out).unwrap();
        eq(&out, "4b007901b765489abead49d926f721d065a429c1");
    }
    #[test]
    fn rfc6070_long() {
        let mut out = [0u8; 25];
        pbkdf2_hmac_sha1(
            b"passwordPASSWORDpassword",
            b"saltSALTsaltSALTsaltSALTsaltSALTsalt",
            4096,
            &mut out,
        )
        .unwrap();
        eq(&out, "3d2eec4fe41c849b80c8d83662c0e44a8b291a964cf2f07038");
    }

    // RFC 7914 (section 11) PBKDF2-HMAC-SHA-256 test vectors.
    #[test]
    fn sha256_vec1() {
        let mut out = [0u8; 64];
        pbkdf2_hmac_sha256(b"passwd", b"salt", 1, &mut out).unwrap();
        eq(
            &out[..16],
            "55ac046e56e3089fec1691c22544b605",
        );
    }
    #[test]
    fn sha256_vec2() {
        let mut out = [0u8; 64];
        pbkdf2_hmac_sha256(b"Password", b"NaCl", 80000, &mut out).unwrap();
        eq(
            &out[..16],
            "4ddcd8f60b98be21830cee5ef22701f9",
        );
    }

    #[test]
    fn rounds_zero_refused() {
        let mut out = [0u8; 20];
        assert_eq!(
            pbkdf2_hmac_sha1(b"p", b"s", 0, &mut out),
            Err(Error::BadInput)
        );
    }

    // PKCS #12 KDF self-consistency: the known-answer check is in
    // tests/kdf_vectors.rs against OpenSSL-made data. Here only that it
    // runs and is deterministic.
    #[test]
    fn p12_kdf_runs() {
        let mut a = [0u8; 32];
        let mut b = [0u8; 32];
        let pw = b"\x00a\x00b\x00c\x00\x00"; // "abc" as BMPString
        p12_kdf(Hash::Sha256, ID_MAC, pw, b"\x01\x02\x03\x04", 2048, &mut a).unwrap();
        p12_kdf(Hash::Sha256, ID_MAC, pw, b"\x01\x02\x03\x04", 2048, &mut b).unwrap();
        assert_eq!(a, b);
        // A different diversifier gives different bytes.
        let mut c = [0u8; 32];
        p12_kdf(Hash::Sha256, ID_KEY, pw, b"\x01\x02\x03\x04", 2048, &mut c).unwrap();
        assert_ne!(a, c);
    }
}
