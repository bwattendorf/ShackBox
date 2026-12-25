//! AES-256 (FIPS 197) and CBC both ways (NIST SP 800-38A). AES-256-CBC is
//! how OpenSSL seals the key and certificate bags of a default `.p12`
//! (reading), and how the radio's own sealed store protects the private
//! key (reading and writing); see docs/LOGGING_DESIGN.md B4.3, B5.3.
//!
//! The S-box and its inverse are built in `const fn` from the GF(2^8)
//! definition (multiplicative inverse mod 0x11B, then the affine
//! transform), not copied from a table, as the SHA constants are computed
//! in this repo. No allocation, no panics.

use crate::{Error, Result};

const BLOCK: usize = 16;
const NR: usize = 14; // AES-256 rounds
const NK: usize = 8; // key words
const NW: usize = 4 * (NR + 1); // 60 round-key words

// --- GF(2^8) and the S-box, computed ---------------------------------------

const fn xtime(a: u8) -> u8 {
    let h = a >> 7;
    let s = a << 1;
    s ^ (h.wrapping_mul(0x1b))
}

const fn gf_mul(mut a: u8, mut b: u8) -> u8 {
    let mut p: u8 = 0;
    let mut i = 0;
    while i < 8 {
        if b & 1 != 0 {
            p ^= a;
        }
        a = xtime(a);
        b >>= 1;
        i += 1;
    }
    p
}

/// Multiplicative inverse in GF(2^8) (0 maps to 0), by search.
const fn gf_inv(a: u8) -> u8 {
    if a == 0 {
        return 0;
    }
    let mut x: u16 = 1;
    while x < 256 {
        if gf_mul(a, x as u8) == 1 {
            return x as u8;
        }
        x += 1;
    }
    0
}

const fn build_sbox() -> [u8; 256] {
    let mut s = [0u8; 256];
    let mut i = 0usize;
    while i < 256 {
        let inv = gf_inv(i as u8);
        // Affine: b ^ rotl1 ^ rotl2 ^ rotl3 ^ rotl4 ^ 0x63
        let v = inv
            ^ inv.rotate_left(1)
            ^ inv.rotate_left(2)
            ^ inv.rotate_left(3)
            ^ inv.rotate_left(4)
            ^ 0x63;
        s[i] = v;
        i += 1;
    }
    s
}

const fn build_inv_sbox(s: &[u8; 256]) -> [u8; 256] {
    let mut inv = [0u8; 256];
    let mut i = 0usize;
    while i < 256 {
        inv[s[i] as usize] = i as u8;
        i += 1;
    }
    inv
}

const SBOX: [u8; 256] = build_sbox();
const INV_SBOX: [u8; 256] = build_inv_sbox(&SBOX);
const RCON: [u8; 11] = [0, 1, 2, 4, 8, 16, 32, 64, 128, 27, 54];

// --- Key schedule and block ops --------------------------------------------

/// An AES-256 round-key schedule.
pub struct Aes256 {
    rk: [[u8; 4]; NW],
}

impl Aes256 {
    pub fn new(key: &[u8; 32]) -> Self {
        let mut rk = [[0u8; 4]; NW];
        for i in 0..NK {
            if let (Some(w), Some(k)) = (rk.get_mut(i), key.get(i * 4..i * 4 + 4)) {
                w.copy_from_slice(k);
            }
        }
        for i in NK..NW {
            let mut t = rk[i - 1];
            if i % NK == 0 {
                // RotWord, SubWord, Rcon.
                t = [
                    SBOX[t[1] as usize] ^ RCON[i / NK],
                    SBOX[t[2] as usize],
                    SBOX[t[3] as usize],
                    SBOX[t[0] as usize],
                ];
            } else if i % NK == 4 {
                // SubWord only (AES-256).
                t = [
                    SBOX[t[0] as usize],
                    SBOX[t[1] as usize],
                    SBOX[t[2] as usize],
                    SBOX[t[3] as usize],
                ];
            }
            let prev = rk[i - NK];
            rk[i] = [
                t[0] ^ prev[0],
                t[1] ^ prev[1],
                t[2] ^ prev[2],
                t[3] ^ prev[3],
            ];
        }
        Aes256 { rk }
    }

    fn add_round_key(&self, s: &mut [u8; 16], round: usize) {
        for c in 0..4 {
            let w = self.rk[round * 4 + c];
            for r in 0..4 {
                s[c * 4 + r] ^= w[r];
            }
        }
    }

    pub fn encrypt_block(&self, blk: &mut [u8; 16]) {
        self.add_round_key(blk, 0);
        for round in 1..NR {
            sub_bytes(blk);
            shift_rows(blk);
            mix_columns(blk);
            self.add_round_key(blk, round);
        }
        sub_bytes(blk);
        shift_rows(blk);
        self.add_round_key(blk, NR);
    }

    pub fn decrypt_block(&self, blk: &mut [u8; 16]) {
        self.add_round_key(blk, NR);
        for round in (1..NR).rev() {
            inv_shift_rows(blk);
            inv_sub_bytes(blk);
            self.add_round_key(blk, round);
            inv_mix_columns(blk);
        }
        inv_shift_rows(blk);
        inv_sub_bytes(blk);
        self.add_round_key(blk, 0);
    }
}

// State is column-major: s[c*4 + r].
fn sub_bytes(s: &mut [u8; 16]) {
    for b in s.iter_mut() {
        *b = SBOX[*b as usize];
    }
}
fn inv_sub_bytes(s: &mut [u8; 16]) {
    for b in s.iter_mut() {
        *b = INV_SBOX[*b as usize];
    }
}

fn shift_rows(s: &mut [u8; 16]) {
    let t = *s;
    for r in 0..4 {
        for c in 0..4 {
            s[c * 4 + r] = t[((c + r) % 4) * 4 + r];
        }
    }
}
fn inv_shift_rows(s: &mut [u8; 16]) {
    let t = *s;
    for r in 0..4 {
        for c in 0..4 {
            s[c * 4 + r] = t[((c + 4 - r) % 4) * 4 + r];
        }
    }
}

fn mix_columns(s: &mut [u8; 16]) {
    for c in 0..4 {
        let a0 = s[c * 4];
        let a1 = s[c * 4 + 1];
        let a2 = s[c * 4 + 2];
        let a3 = s[c * 4 + 3];
        s[c * 4] = xtime(a0) ^ (xtime(a1) ^ a1) ^ a2 ^ a3;
        s[c * 4 + 1] = a0 ^ xtime(a1) ^ (xtime(a2) ^ a2) ^ a3;
        s[c * 4 + 2] = a0 ^ a1 ^ xtime(a2) ^ (xtime(a3) ^ a3);
        s[c * 4 + 3] = (xtime(a0) ^ a0) ^ a1 ^ a2 ^ xtime(a3);
    }
}

fn inv_mix_columns(s: &mut [u8; 16]) {
    for c in 0..4 {
        let a0 = s[c * 4];
        let a1 = s[c * 4 + 1];
        let a2 = s[c * 4 + 2];
        let a3 = s[c * 4 + 3];
        s[c * 4] = gf_mul(a0, 14) ^ gf_mul(a1, 11) ^ gf_mul(a2, 13) ^ gf_mul(a3, 9);
        s[c * 4 + 1] = gf_mul(a0, 9) ^ gf_mul(a1, 14) ^ gf_mul(a2, 11) ^ gf_mul(a3, 13);
        s[c * 4 + 2] = gf_mul(a0, 13) ^ gf_mul(a1, 9) ^ gf_mul(a2, 14) ^ gf_mul(a3, 11);
        s[c * 4 + 3] = gf_mul(a0, 11) ^ gf_mul(a1, 13) ^ gf_mul(a2, 9) ^ gf_mul(a3, 14);
    }
}

// --- CBC --------------------------------------------------------------------

/// CBC-encrypt `buf` in place (multiple of 16 bytes), chaining from `iv`.
pub fn cbc_encrypt(key: &[u8; 32], iv: &[u8; 16], buf: &mut [u8]) -> Result<()> {
    if !buf.len().is_multiple_of(BLOCK) {
        return Err(Error::BadInput);
    }
    let aes = Aes256::new(key);
    let mut prev = *iv;
    let mut off = 0;
    while off < buf.len() {
        let mut blk = [0u8; 16];
        if let Some(src) = buf.get(off..off + BLOCK) {
            blk.copy_from_slice(src);
        }
        for (b, p) in blk.iter_mut().zip(prev.iter()) {
            *b ^= *p;
        }
        aes.encrypt_block(&mut blk);
        if let Some(dst) = buf.get_mut(off..off + BLOCK) {
            dst.copy_from_slice(&blk);
        }
        prev = blk;
        off += BLOCK;
    }
    Ok(())
}

/// CBC-decrypt `buf` in place (multiple of 16 bytes), chaining from `iv`.
pub fn cbc_decrypt(key: &[u8; 32], iv: &[u8; 16], buf: &mut [u8]) -> Result<()> {
    if !buf.len().is_multiple_of(BLOCK) {
        return Err(Error::BadInput);
    }
    let aes = Aes256::new(key);
    let mut prev = *iv;
    let mut off = 0;
    while off < buf.len() {
        let mut ct = [0u8; 16];
        if let Some(src) = buf.get(off..off + BLOCK) {
            ct.copy_from_slice(src);
        }
        let mut blk = ct;
        aes.decrypt_block(&mut blk);
        for (b, p) in blk.iter_mut().zip(prev.iter()) {
            *b ^= *p;
        }
        if let Some(dst) = buf.get_mut(off..off + BLOCK) {
            dst.copy_from_slice(&blk);
        }
        prev = ct;
        off += BLOCK;
    }
    Ok(())
}

/// Strip PKCS #7 padding from a just-decrypted buffer; returns the plain
/// length. A bad pad is reported as a wrong password, which is what a
/// damaged or wrong-key `.p12` or seal looks like here.
pub fn pkcs7_unpad(buf: &[u8]) -> Result<usize> {
    let n = buf.len();
    if n == 0 || !n.is_multiple_of(BLOCK) {
        return Err(Error::WrongPassword);
    }
    let pad = *buf.get(n - 1).unwrap_or(&0) as usize;
    if pad == 0 || pad > BLOCK || pad > n {
        return Err(Error::WrongPassword);
    }
    // Every padding byte must equal `pad`; check all of them (no early out).
    let mut bad = 0u8;
    for i in (n - pad)..n {
        bad |= buf.get(i).copied().unwrap_or(0) ^ pad as u8;
    }
    if bad != 0 {
        return Err(Error::WrongPassword);
    }
    Ok(n - pad)
}

/// Add PKCS #7 padding to `len` bytes already at the front of `buf`,
/// returning the padded length. `buf` must have room for up to one more
/// block. Used by the sealed store.
pub fn pkcs7_pad(buf: &mut [u8], len: usize) -> Result<usize> {
    let pad = BLOCK - (len % BLOCK);
    let out = len + pad;
    if out > buf.len() {
        return Err(Error::OutputTooSmall);
    }
    for i in len..out {
        if let Some(b) = buf.get_mut(i) {
            *b = pad as u8;
        }
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn unhex(s: &str) -> [u8; 64] {
        let mut out = [0u8; 64];
        let b = s.as_bytes();
        let mut i = 0;
        while i * 2 + 1 < b.len() {
            let hi = hexval(b[i * 2]);
            let lo = hexval(b[i * 2 + 1]);
            out[i] = (hi << 4) | lo;
            i += 1;
        }
        out
    }
    fn hexval(c: u8) -> u8 {
        match c {
            b'0'..=b'9' => c - b'0',
            b'a'..=b'f' => c - b'a' + 10,
            b'A'..=b'F' => c - b'A' + 10,
            _ => 0,
        }
    }

    #[test]
    fn sbox_spot_checks() {
        // FIPS 197 S-box values.
        assert_eq!(SBOX[0x00], 0x63);
        assert_eq!(SBOX[0x53], 0xed);
        assert_eq!(SBOX[0xff], 0x16);
        // Round-trip.
        for i in 0..256usize {
            assert_eq!(INV_SBOX[SBOX[i] as usize], i as u8);
        }
    }

    // FIPS 197 appendix C.3, AES-256 single block.
    #[test]
    fn fips197_block() {
        let key = unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
        let mut k = [0u8; 32];
        k.copy_from_slice(&key[..32]);
        let aes = Aes256::new(&k);
        let pt = unhex("00112233445566778899aabbccddeeff");
        let mut blk = [0u8; 16];
        blk.copy_from_slice(&pt[..16]);
        aes.encrypt_block(&mut blk);
        let ct = unhex("8ea2b7ca516745bfeafc49904b496089");
        assert_eq!(&blk, &ct[..16]);
        aes.decrypt_block(&mut blk);
        assert_eq!(&blk, &pt[..16]);
    }

    // NIST SP 800-38A F.2.5 / F.2.6, CBC-AES256.
    #[test]
    fn sp800_38a_cbc256() {
        let key = unhex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4");
        let mut k = [0u8; 32];
        k.copy_from_slice(&key[..32]);
        let ivh = unhex("000102030405060708090a0b0c0d0e0f");
        let mut iv = [0u8; 16];
        iv.copy_from_slice(&ivh[..16]);
        let pt = concat_blocks(&[
            "6bc1bee22e409f96e93d7e117393172a",
            "ae2d8a571e03ac9c9eb76fac45af8e51",
            "30c81c46a35ce411e5fbc1191a0a52ef",
            "f69f2445df4f9b17ad2b417be66c3710",
        ]);
        let ct = concat_blocks(&[
            "f58c4c04d6e5f1ba779eabfb5f7bfbd6",
            "9cfc4e967edb808d679f777bc6702c7d",
            "39f23369a9d9bacfa530e26304231461",
            "b2eb05e2c39be9fcda6c19078c6a9d1b",
        ]);
        let mut buf = pt;
        cbc_encrypt(&k, &iv, &mut buf).unwrap();
        assert_eq!(buf, ct);
        cbc_decrypt(&k, &iv, &mut buf).unwrap();
        assert_eq!(buf, pt);
    }

    fn concat_blocks(blocks: &[&str]) -> [u8; 64] {
        let mut out = [0u8; 64];
        for (i, b) in blocks.iter().enumerate() {
            let h = unhex(b);
            out[i * 16..i * 16 + 16].copy_from_slice(&h[..16]);
        }
        out
    }

    #[test]
    fn pkcs7_round_trip() {
        let mut buf = [0u8; 32];
        buf[..5].copy_from_slice(b"hello");
        let n = pkcs7_pad(&mut buf, 5).unwrap();
        assert_eq!(n, 16);
        assert_eq!(&buf[5..16], &[11u8; 11]);
        assert_eq!(pkcs7_unpad(&buf[..16]).unwrap(), 5);
    }

    #[test]
    fn pkcs7_full_block_pad() {
        let mut buf = [0u8; 48];
        for (i, b) in buf.iter_mut().take(16).enumerate() {
            *b = i as u8;
        }
        let n = pkcs7_pad(&mut buf, 16).unwrap();
        assert_eq!(n, 32);
        assert_eq!(pkcs7_unpad(&buf[..32]).unwrap(), 16);
    }

    #[test]
    fn pkcs7_bad_refused() {
        let mut buf = [0u8; 16];
        buf[15] = 0; // pad 0 is invalid
        assert_eq!(pkcs7_unpad(&buf), Err(Error::WrongPassword));
        buf[15] = 17; // pad > block
        assert_eq!(pkcs7_unpad(&buf), Err(Error::WrongPassword));
        buf[15] = 4;
        buf[14] = 3; // inconsistent
        assert_eq!(pkcs7_unpad(&buf), Err(Error::WrongPassword));
    }

    #[test]
    fn cbc_wrong_length() {
        let k = [0u8; 32];
        let iv = [0u8; 16];
        let mut buf = [0u8; 15];
        assert_eq!(cbc_encrypt(&k, &iv, &mut buf), Err(Error::BadInput));
        assert_eq!(cbc_decrypt(&k, &iv, &mut buf), Err(Error::BadInput));
    }
}
