//! The radio's own sealed store for a private key on the SD card
//! (docs/LOGGING_DESIGN.md B5.3, B4.4). The `.p12` the ham loads is opened
//! once with its TQSL password; the private key is then re-sealed under a
//! passphrase typed on the radio and only that sealed file is kept on the
//! card. The passphrase is never written.
//!
//! Layout (all integers big-endian):
//! ```text
//!   0  magic "SBXK"              4
//!   4  version = 1              1
//!   5  reserved = 0             1
//!   6  rounds (PBKDF2)          4
//!  10  salt                    16
//!  26  iv                      16
//!  42  ciphertext length       4
//!  46  ciphertext (AES-256-CBC, PKCS#7)   ctlen
//!  ..  HMAC-SHA-256 over every byte before it   32
//! ```
//! Two keys come from the passphrase by PBKDF2-HMAC-SHA-256 over the salt
//! with `rounds` rounds (64 bytes: the first 32 encrypt, the next 32 MAC).
//! `rounds` has a floor of 50,000; the caller supplies the random salt and
//! IV (from the Wi-Fi module's generator on the radio). Opening checks the
//! HMAC before it decrypts, so a damaged or wrong-passphrase file is one
//! message and the plaintext is never touched.

use crate::aes;
use crate::pbkdf2;
use crate::secret::Secret;
use crate::sha256;
use crate::{Error, Result};

const MAGIC: [u8; 4] = *b"SBXK";
const VERSION: u8 = 1;
const HDR: usize = 46; // bytes before the ciphertext
const MAC_LEN: usize = 32;

/// The least rounds a sealed file may use (B5.3: about one second on the
/// radio; the caller may choose more).
pub const MIN_ROUNDS: u32 = 50_000;

/// The most rounds a sealed file may claim, so a damaged or hostile file
/// cannot make the radio spin forever deriving before the HMAC check (a
/// legitimate seal uses tens of thousands; at ~1 s per 50,000 on the
/// radio, this cap is a few minutes, well past any real choice).
pub const MAX_ROUNDS: u32 = 4_000_000;

/// Largest plaintext key this seals (a PKCS#8 RSA key is well under this).
pub const MAX_PLAIN: usize = 4096;

/// The size of the sealed file for a `plain_len`-byte key.
pub const fn sealed_len(plain_len: usize) -> usize {
    let padded = plain_len + (16 - plain_len % 16);
    HDR + padded + MAC_LEN
}

fn derive<const N: usize>(
    pass: &Secret<N>,
    salt: &[u8; 16],
    rounds: u32,
) -> Result<([u8; 32], [u8; 32])> {
    let mut dk = [0u8; 64];
    pbkdf2::pbkdf2_hmac_sha256(pass.bytes(), salt, rounds, &mut dk)?;
    let mut enc = [0u8; 32];
    let mut mac = [0u8; 32];
    enc.copy_from_slice(dk.get(..32).ok_or(Error::BadInput)?);
    mac.copy_from_slice(dk.get(32..).ok_or(Error::BadInput)?);
    for b in dk.iter_mut() {
        *b = 0;
    }
    Ok((enc, mac))
}

/// Seal `plain` (the private key) under `pass` into `out`; returns the
/// sealed length. `salt` and `iv` must be fresh random bytes.
pub fn seal<const N: usize>(
    plain: &[u8],
    pass: &Secret<N>,
    rounds: u32,
    salt: &[u8; 16],
    iv: &[u8; 16],
    out: &mut [u8],
) -> Result<usize> {
    if !(MIN_ROUNDS..=MAX_ROUNDS).contains(&rounds) {
        return Err(Error::RoundsTooLow);
    }
    if plain.is_empty() || plain.len() > MAX_PLAIN {
        return Err(Error::BadInput);
    }
    let total = sealed_len(plain.len());
    if out.len() < total {
        return Err(Error::OutputTooSmall);
    }
    let (mut enc, mut mac) = derive(pass, salt, rounds)?;

    // header
    out.get_mut(0..4)
        .ok_or(Error::BadInput)?
        .copy_from_slice(&MAGIC);
    out[4] = VERSION;
    out[5] = 0;
    out.get_mut(6..10)
        .ok_or(Error::BadInput)?
        .copy_from_slice(&rounds.to_be_bytes());
    out.get_mut(10..26)
        .ok_or(Error::BadInput)?
        .copy_from_slice(salt);
    out.get_mut(26..42)
        .ok_or(Error::BadInput)?
        .copy_from_slice(iv);

    // ciphertext: pad then encrypt in place in `out`
    let ct_region = out.get_mut(HDR..).ok_or(Error::BadInput)?;
    ct_region
        .get_mut(..plain.len())
        .ok_or(Error::OutputTooSmall)?
        .copy_from_slice(plain);
    let ctlen = aes::pkcs7_pad(ct_region, plain.len())?;
    let ctbuf = out.get_mut(HDR..HDR + ctlen).ok_or(Error::BadInput)?;
    aes::cbc_encrypt(&enc, iv, ctbuf)?;
    out.get_mut(42..46)
        .ok_or(Error::BadInput)?
        .copy_from_slice(&(ctlen as u32).to_be_bytes());

    // MAC over everything before it
    let mac_off = HDR + ctlen;
    let tag = sha256::hmac_sha256(&mac, &[out.get(..mac_off).ok_or(Error::BadInput)?]);
    out.get_mut(mac_off..mac_off + MAC_LEN)
        .ok_or(Error::OutputTooSmall)?
        .copy_from_slice(&tag);

    for b in enc.iter_mut() {
        *b = 0;
    }
    for b in mac.iter_mut() {
        *b = 0;
    }
    Ok(mac_off + MAC_LEN)
}

/// Open a sealed file with `pass`, writing the key into `out`; returns its
/// length. The HMAC is checked before any decryption.
pub fn open<const N: usize>(sealed: &[u8], pass: &Secret<N>, out: &mut [u8]) -> Result<usize> {
    if sealed.len() < HDR + 16 + MAC_LEN {
        return Err(Error::BadInput);
    }
    if sealed.get(0..4) != Some(&MAGIC[..]) {
        return Err(Error::BadInput);
    }
    if *sealed.get(4).ok_or(Error::BadInput)? != VERSION {
        return Err(Error::BadInput);
    }
    let rounds = u32::from_be_bytes([sealed[6], sealed[7], sealed[8], sealed[9]]);
    if !(MIN_ROUNDS..=MAX_ROUNDS).contains(&rounds) {
        return Err(Error::RoundsTooLow);
    }
    let mut salt = [0u8; 16];
    salt.copy_from_slice(sealed.get(10..26).ok_or(Error::BadInput)?);
    let mut iv = [0u8; 16];
    iv.copy_from_slice(sealed.get(26..42).ok_or(Error::BadInput)?);
    let ctlen = u32::from_be_bytes([sealed[42], sealed[43], sealed[44], sealed[45]]) as usize;
    let mac_off = HDR.checked_add(ctlen).ok_or(Error::BadInput)?;
    if mac_off + MAC_LEN != sealed.len() || ctlen == 0 || !ctlen.is_multiple_of(16) {
        return Err(Error::BadInput);
    }

    let (mut enc, mut mac) = derive(pass, &salt, rounds)?;

    // HMAC first.
    let want = sealed
        .get(mac_off..mac_off + MAC_LEN)
        .ok_or(Error::BadInput)?;
    let got = sha256::hmac_sha256(&mac, &[sealed.get(..mac_off).ok_or(Error::BadInput)?]);
    let ok = sha256_same(&got, want);
    if !ok {
        for b in enc.iter_mut() {
            *b = 0;
        }
        for b in mac.iter_mut() {
            *b = 0;
        }
        return Err(Error::WrongPassword);
    }

    // Decrypt into `out`.
    if out.len() < ctlen {
        for b in enc.iter_mut() {
            *b = 0;
        }
        return Err(Error::OutputTooSmall);
    }
    let region = out.get_mut(..ctlen).ok_or(Error::OutputTooSmall)?;
    region.copy_from_slice(sealed.get(HDR..mac_off).ok_or(Error::BadInput)?);
    aes::cbc_decrypt(&enc, &iv, region)?;
    let plen = aes::pkcs7_unpad(region)?;
    for b in enc.iter_mut() {
        *b = 0;
    }
    for b in mac.iter_mut() {
        *b = 0;
    }
    Ok(plen)
}

fn sha256_same(a: &[u8; 32], b: &[u8]) -> bool {
    b.len() == 32 && a.iter().zip(b).fold(0u8, |x, (p, q)| x | (p ^ q)) == 0
}

#[cfg(test)]
mod tests {
    use super::*;

    fn pass() -> Secret<64> {
        Secret::from_bytes(b"four random words battery staple 73").0
    }

    #[test]
    fn round_trip() {
        let plain = b"this stands in for a PKCS#8 private key - secret bytes";
        let salt = [7u8; 16];
        let iv = [9u8; 16];
        let mut sealed = [0u8; 256];
        let n = seal(plain, &pass(), MIN_ROUNDS, &salt, &iv, &mut sealed).unwrap();
        assert_eq!(n, sealed_len(plain.len()));
        let mut out = [0u8; 256];
        let m = open(&sealed[..n], &pass(), &mut out).unwrap();
        assert_eq!(&out[..m], plain);
    }

    #[test]
    fn wrong_passphrase_refused() {
        let plain = b"secret key material";
        let mut sealed = [0u8; 256];
        let n = seal(
            plain,
            &pass(),
            MIN_ROUNDS,
            &[1u8; 16],
            &[2u8; 16],
            &mut sealed,
        )
        .unwrap();
        let other = Secret::<64>::from_bytes(b"a different passphrase entirely").0;
        let mut out = [0u8; 256];
        assert!(matches!(
            open(&sealed[..n], &other, &mut out),
            Err(Error::WrongPassword)
        ));
    }

    #[test]
    fn one_changed_byte_refused() {
        let plain = b"secret key material to protect";
        let mut sealed = [0u8; 256];
        let n = seal(
            plain,
            &pass(),
            MIN_ROUNDS,
            &[3u8; 16],
            &[4u8; 16],
            &mut sealed,
        )
        .unwrap();
        for i in 0..n {
            let mut bad = sealed;
            bad[i] ^= 1;
            let mut out = [0u8; 256];
            let r = open(&bad[..n], &pass(), &mut out);
            assert!(r.is_err(), "byte {i} flip should be refused");
        }
    }

    #[test]
    fn rounds_floor_enforced() {
        let mut sealed = [0u8; 256];
        assert!(matches!(
            seal(
                b"k",
                &pass(),
                MIN_ROUNDS - 1,
                &[0u8; 16],
                &[0u8; 16],
                &mut sealed
            ),
            Err(Error::RoundsTooLow)
        ));
        // A header claiming too few rounds is refused on open.
        let n = seal(
            b"keymaterialx",
            &pass(),
            MIN_ROUNDS,
            &[0u8; 16],
            &[0u8; 16],
            &mut sealed,
        )
        .unwrap();
        let mut bad = sealed;
        bad[6..10].copy_from_slice(&(MIN_ROUNDS - 1).to_be_bytes());
        let mut out = [0u8; 256];
        assert!(matches!(
            open(&bad[..n], &pass(), &mut out),
            Err(Error::RoundsTooLow)
        ));
    }

    #[test]
    fn plaintext_not_in_sealed() {
        let plain = b"UNIQUEKEYMARKER-0123456789abcdef";
        let mut sealed = [0u8; 256];
        let n = seal(
            plain,
            &pass(),
            MIN_ROUNDS,
            &[5u8; 16],
            &[6u8; 16],
            &mut sealed,
        )
        .unwrap();
        assert!(
            !sealed[..n].windows(plain.len()).any(|w| w == plain),
            "the key must not appear in the sealed bytes"
        );
    }
}
