//! A PKCS #12 reader for what OpenSSL writes by default (PBES2 =
//! PBKDF2 + AES-256-CBC for the key bag and the certificate bag, HMAC
//! SHA-256 or SHA-1 MAC). The MAC is checked first; a wrong password and a
//! damaged file are both "wrong password or damaged file". A file whose MAC
//! matches an empty password is reported as "no password". The old Apple
//! Keychain form (3DES key bag, 40-bit RC2 certs) is recognised and
//! answered with its own code, not read. A non-ASCII password is refused.
//! See docs/LOGGING_DESIGN.md B4.3, B5.2, B5.5.
//!
//! The password given to PBES2/PBKDF2 is the raw ASCII bytes; the password
//! given to the PKCS #12 MAC derivation is the BMPString (UTF-16BE) with a
//! terminator, as RFC 7292 requires.

use crate::aes;
use crate::der::{self, Reader};
use crate::pbkdf2::{self, Hash};
use crate::rsa::RsaPrivate;
use crate::{always, sha1, sha256, Error, Go, Result};
use core::sync::atomic::{compiler_fence, Ordering};

// OIDs.
const OID_DATA: &str = "1.2.840.113549.1.7.1";
const OID_ENCRYPTED: &str = "1.2.840.113549.1.7.6";
const OID_CERT_BAG: &str = "1.2.840.113549.1.12.10.1.3";
const OID_SHROUDED_KEY_BAG: &str = "1.2.840.113549.1.12.10.1.2";
const OID_KEY_BAG: &str = "1.2.840.113549.1.12.10.1.1";
const OID_X509_CERT: &str = "1.2.840.113549.1.9.22.1";
const OID_PBES2: &str = "1.2.840.113549.1.5.13";
const OID_PBKDF2: &str = "1.2.840.113549.1.5.12";
const OID_AES256_CBC: &str = "2.16.840.1.101.3.4.1.42";
const OID_HMAC_SHA1: &str = "1.2.840.113549.2.7";
const OID_HMAC_SHA256: &str = "1.2.840.113549.2.9";
const OID_SHA1: &str = "1.3.14.3.2.26";
const OID_SHA256: &str = "2.16.840.1.101.3.4.2.1";

// Legacy PBE OID DER byte strings (for a quick scan).
const LEGACY_3DES: [u8; 10] = [0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x0c, 0x01, 0x03];
const LEGACY_RC2: [u8; 10] = [0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x0c, 0x01, 0x06];

/// Whether a file wants a password.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum PwState {
    /// The MAC matches an empty password.
    NoPassword,
    /// A password is needed.
    NeedPassword,
}

/// Caller-lent working memory for opening a `.p12`. About 25 kB.
pub struct Scratch {
    work: [u8; 8192],
    /// a decrypted SafeContents while its bags are read (one may be the
    /// key): here, not on the caller's stack, which is 32 kB on the radio
    bags: [u8; 8192],
    cert: [u8; 4096],
    cert_len: usize,
    key_der: [u8; 4096],
    key_der_len: usize,
}

impl Default for Scratch {
    fn default() -> Self {
        Self::new()
    }
}

impl Scratch {
    pub const fn new() -> Self {
        Scratch {
            work: [0u8; 8192],
            bags: [0u8; 8192],
            cert: [0u8; 4096],
            cert_len: 0,
            key_der: [0u8; 4096],
            key_der_len: 0,
        }
    }

    /// Zero every buffer, above all the plaintext private-key DER
    /// (`key_der`). Call once the opened material is no longer needed; a
    /// caller that sealed `Opened::key_der` wipes it here (B5.7).
    pub fn wipe(&mut self) {
        self.work.fill(0);
        self.bags.fill(0);
        self.cert.fill(0);
        self.cert_len = 0;
        self.key_der.fill(0);
        self.key_der_len = 0;
        // the zeros are not left out, though nothing reads them again
        core::hint::black_box(&mut *self);
        compiler_fence(Ordering::SeqCst);
    }
}

/// A scratch is never given up with the key in it: on the heap (the C
/// interface's, `sbx_tq8_p12_info`) the freed block would still hold it.
impl Drop for Scratch {
    fn drop(&mut self) {
        self.wipe();
    }
}

/// An opened `.p12`: the private key (copied, self-contained), the
/// certificate DER and the private-key PKCS#8 DER, both borrowed from the
/// scratch buffer. `key_der` is the plaintext key as the `.p12` key bag
/// held it; sealing it (and opening the seal, then `parse_pkcs8_rsa`) is
/// how the radio keeps a key (B5.3). It is secret: wipe the scratch
/// (`Scratch::wipe`) once done.
pub struct Opened<'a> {
    pub key: RsaPrivate,
    pub cert_der: &'a [u8],
    pub key_der: &'a [u8],
}

/// The most rounds a file may ask for: OpenSSL (so TQSL) writes 2,048. A
/// damaged count must not keep the radio at its sums for hours; this many
/// is about a minute there.
const MAX_ROUNDS: u32 = 1_000_000;

/// The longest password a `.p12` is opened with, characters.
pub const MAX_PASSWORD: usize = 128;

fn rounds(r: &mut Reader) -> Result<u32> {
    let n = r.u32()?;
    if n > MAX_ROUNDS {
        return Err(Error::BadDer);
    }
    Ok(n)
}

struct Pfx<'a> {
    authsafe: &'a [u8],
    mac_hash: Hash,
    mac_salt: &'a [u8],
    mac_iter: u32,
    mac_digest: &'a [u8],
}

fn parse_pfx(p12: &[u8]) -> Result<Pfx<'_>> {
    let mut top = Reader::new(p12);
    let mut pfx = top.seq().map_err(|_| Error::NotP12)?;
    let ver = pfx.u32().map_err(|_| Error::NotP12)?;
    if ver != 3 {
        return Err(Error::NotP12);
    }
    // authSafe ContentInfo { pkcs7-data, [0] OCTET STRING }
    let mut ci = pfx.seq().map_err(|_| Error::NotP12)?;
    let oid = ci.oid().map_err(|_| Error::NotP12)?;
    if !der::oid_is(oid, OID_DATA) {
        return Err(Error::NotP12);
    }
    let mut c0 = ci.explicit(der::TAG_CTX0).map_err(|_| Error::NotP12)?;
    let authsafe = c0.octet().map_err(|_| Error::NotP12)?;

    // macData SEQUENCE { digestInfo, macSalt, iterations DEFAULT 1 }
    let mut mac = pfx.seq().map_err(|_| Error::NotP12)?;
    let mut di = mac.seq()?;
    let mut alg = di.seq()?;
    let hoid = alg.oid()?;
    let mac_hash = if der::oid_is(hoid, OID_SHA256) {
        Hash::Sha256
    } else if der::oid_is(hoid, OID_SHA1) {
        Hash::Sha1
    } else {
        return Err(Error::BadDer);
    };
    // Optional NULL params.
    if alg.peek_tag() == Some(der::TAG_NULL) {
        alg.null()?;
    }
    let mac_digest = di.octet()?;
    let mac_salt = mac.octet()?;
    let mac_iter = if mac.is_empty() { 1 } else { rounds(&mut mac)? };

    Ok(Pfx {
        authsafe,
        mac_hash,
        mac_salt,
        mac_iter,
        mac_digest,
    })
}

/// BMPString (UTF-16BE) of an ASCII password with the two-byte terminator,
/// into `out`; returns its length.
fn bmp(ascii: &[u8], out: &mut [u8]) -> Result<usize> {
    let need = ascii.len() * 2 + 2;
    if need > out.len() {
        return Err(Error::BadInput);
    }
    let mut n = 0;
    for &c in ascii {
        out[n] = 0;
        out[n + 1] = c;
        n += 2;
    }
    out[n] = 0;
    out[n + 1] = 0;
    Ok(n + 2)
}

fn hmac_hash(h: Hash, key: &[u8], data: &[u8]) -> ([u8; 32], usize) {
    match h {
        Hash::Sha1 => {
            let d = sha1::hmac(key, &[data]);
            let mut out = [0u8; 32];
            out[..20].copy_from_slice(&d);
            (out, 20)
        }
        Hash::Sha256 => (sha256::hmac_sha256(key, &[data]), 32),
    }
}

/// Does the MAC match this BMP password?
fn mac_matches(pfx: &Pfx, bmp_pw: &[u8], go: Go) -> Result<bool> {
    let dlen = pfx.mac_hash.digest_len();
    let mut key = [0u8; 32];
    match pbkdf2::p12_kdf(
        pfx.mac_hash,
        pbkdf2::ID_MAC,
        bmp_pw,
        pfx.mac_salt,
        pfx.mac_iter,
        &mut key[..dlen],
        go,
    ) {
        Ok(()) => {}
        Err(Error::Stopped) => return Err(Error::Stopped),
        Err(_) => return Ok(false),
    }
    let (got, n) = hmac_hash(pfx.mac_hash, &key[..dlen], pfx.authsafe);
    Ok(n == pfx.mac_digest.len() && ct_eq(&got[..n], pfx.mac_digest))
}

fn ct_eq(a: &[u8], b: &[u8]) -> bool {
    a.len() == b.len() && a.iter().zip(b).fold(0u8, |x, (p, q)| x | (p ^ q)) == 0
}

/// Classify a file: does it need a password, is it the old form, or not a
/// `.p12` at all? Checks the MAC against an empty password (both ways).
pub fn classify(p12: &[u8]) -> Result<PwState> {
    classify_while(p12, &always)
}

/// [`classify`], ended by `go`.
pub fn classify_while(p12: &[u8], go: Go) -> Result<PwState> {
    if find_sub(p12, &LEGACY_3DES) || find_sub(p12, &LEGACY_RC2) {
        return Err(Error::OldFormatP12);
    }
    let pfx = parse_pfx(p12)?;
    // Empty password, both ways OpenSSL writes one: truly empty, and the
    // bare two-byte terminator.
    if mac_matches(&pfx, &[], go)? || mac_matches(&pfx, &[0, 0], go)? {
        return Ok(PwState::NoPassword);
    }
    Ok(PwState::NeedPassword)
}

/// Open a `.p12` with `password` (raw ASCII; empty for a no-password file).
/// Its certificate is the one of the private key, wherever it stands among
/// others; with none of that key it is [`Error::NotTheKeysCert`].
pub fn open<'a>(p12: &[u8], password: &[u8], scratch: &'a mut Scratch) -> Result<Opened<'a>> {
    open_while(p12, password, scratch, &always)
}

/// [`open`], ended by `go`.
pub fn open_while<'a>(
    p12: &[u8],
    password: &[u8],
    scratch: &'a mut Scratch,
    go: Go,
) -> Result<Opened<'a>> {
    if password.iter().any(|&b| b > 0x7f) {
        return Err(Error::NonAsciiPassword);
    }
    if find_sub(p12, &LEGACY_3DES) || find_sub(p12, &LEGACY_RC2) {
        return Err(Error::OldFormatP12);
    }
    let pfx = parse_pfx(p12)?;

    // MAC first.
    let mut bmpbuf = [0u8; 2 * MAX_PASSWORD + 2];
    let ok = if password.is_empty() {
        mac_matches(&pfx, &[], go)? || mac_matches(&pfx, &[0, 0], go)?
    } else {
        let n = bmp(password, &mut bmpbuf)?;
        mac_matches(&pfx, &bmpbuf[..n], go)?
    };
    if !ok {
        return Err(Error::WrongPassword);
    }

    // Walk the AuthenticatedSafe, decrypting each bag.
    let mut key: Option<RsaPrivate> = None;
    let mut safe = Reader::new(pfx.authsafe).seq()?; // SEQUENCE OF ContentInfo
                                                     // First pass: find and decrypt the private key (needs `work`).
    collect_key(&mut safe, password, scratch, &mut key, go)?;
    let key = key.ok_or(Error::BadInput)?;
    // Second pass for that key's certificate (reuse `work`).
    let mut safe2 = Reader::new(pfx.authsafe).seq()?;
    collect_cert(&mut safe2, password, scratch, &key, go)?;

    let cert_der = scratch
        .cert
        .get(..scratch.cert_len)
        .ok_or(Error::BadInput)?;
    let key_der = scratch
        .key_der
        .get(..scratch.key_der_len)
        .ok_or(Error::BadInput)?;
    Ok(Opened {
        key,
        cert_der,
        key_der,
    })
}

/// `from` at the start of `to`; an error if there is none, or no room.
fn keep(to: &mut [u8], from: Option<&[u8]>) -> Result<()> {
    let from = from.ok_or(Error::BadInput)?;
    to.get_mut(..from.len())
        .ok_or(Error::BadInput)?
        .copy_from_slice(from);
    Ok(())
}

fn collect_key(
    safe: &mut Reader,
    password: &[u8],
    scratch: &mut Scratch,
    out: &mut Option<RsaPrivate>,
    go: Go,
) -> Result<()> {
    while !safe.is_empty() {
        let mut ci = safe.seq()?;
        let oid = ci.oid()?;
        if der::oid_is(oid, OID_DATA) {
            let mut c0 = ci.explicit(der::TAG_CTX0)?;
            let contents = c0.octet()?;
            find_key_in_safecontents(
                contents,
                password,
                &mut scratch.work,
                &mut scratch.key_der,
                &mut scratch.key_der_len,
                out,
                go,
            )?;
        } else if der::oid_is(oid, OID_ENCRYPTED) {
            // EncryptedData holding SafeContents; decrypt then scan. Parse
            // from a copy so `scratch` is free for the inner decryption.
            let mut c0 = ci.explicit(der::TAG_CTX0)?;
            let n = decrypt_encrypted_data(&mut c0, password, &mut scratch.work, go)?;
            keep(&mut scratch.bags, scratch.work.get(..n))?;
            find_key_in_safecontents(
                scratch.bags.get(..n).ok_or(Error::BadInput)?,
                password,
                &mut scratch.work,
                &mut scratch.key_der,
                &mut scratch.key_der_len,
                out,
                go,
            )?;
        }
        if out.is_some() {
            break;
        }
    }
    Ok(())
}

fn find_key_in_safecontents(
    contents: &[u8],
    password: &[u8],
    work: &mut [u8],
    key_der: &mut [u8],
    key_der_len: &mut usize,
    out: &mut Option<RsaPrivate>,
    go: Go,
) -> Result<()> {
    let mut bags = Reader::new(contents).seq()?; // SEQUENCE OF SafeBag
    while !bags.is_empty() {
        let mut bag = bags.seq()?;
        let bid = bag.oid()?;
        let mut val = bag.explicit(der::TAG_CTX0)?;
        if der::oid_is(bid, OID_SHROUDED_KEY_BAG) {
            // EncryptedPrivateKeyInfo { AlgId, OCTET STRING }
            let mut epki = val.seq()?;
            let algid = epki.expect(der::TAG_SEQUENCE)?;
            let ct = epki.octet()?;
            let plen = pbes2_decrypt(algid, password, ct, work, go)?;
            let plain = work.get(..plen).ok_or(Error::BadInput)?;
            *out = Some(parse_pkcs8_rsa(plain)?);
            // keep the plaintext PKCS#8 DER for sealing (Opened::key_der),
            // then wipe the work buffer
            keep(key_der, Some(plain))?;
            *key_der_len = plen;
            work.fill(0);
            return Ok(());
        } else if der::oid_is(bid, OID_KEY_BAG) {
            // Unencrypted PKCS#8.
            let pk = val.rest();
            *out = Some(parse_pkcs8_rsa(pk)?);
            keep(key_der, Some(pk))?;
            *key_der_len = pk.len();
            return Ok(());
        }
        // skip bagAttributes (SET) if present
        while bag.peek_tag() == Some(der::TAG_SET) {
            let _ = bag.tlv();
        }
    }
    Ok(())
}

/// The certificate of `key` into `scratch.cert`.
fn collect_cert(
    safe: &mut Reader,
    password: &[u8],
    scratch: &mut Scratch,
    key: &RsaPrivate,
    go: Go,
) -> Result<()> {
    while !safe.is_empty() {
        let mut ci = safe.seq()?;
        let oid = ci.oid()?;
        if der::oid_is(oid, OID_DATA) {
            let mut c0 = ci.explicit(der::TAG_CTX0)?;
            let contents = c0.octet()?;
            if find_cert_in_safecontents(
                contents,
                &mut scratch.cert,
                &mut scratch.cert_len,
                key,
            )? {
                return Ok(());
            }
        } else if der::oid_is(oid, OID_ENCRYPTED) {
            let mut c0 = ci.explicit(der::TAG_CTX0)?;
            let n = decrypt_encrypted_data(&mut c0, password, &mut scratch.work, go)?;
            let bags = scratch.work.get(..n).ok_or(Error::BadInput)?;
            if find_cert_in_safecontents(
                bags,
                &mut scratch.cert,
                &mut scratch.cert_len,
                key,
            )? {
                return Ok(());
            }
        }
    }
    Err(Error::NotTheKeysCert)
}

/// Returns true and fills `cert_out` if the certificate of `key` is there.
/// A file may have its authority's too, in any order; one that can not be
/// read (another kind of key) is not it.
fn find_cert_in_safecontents(
    contents: &[u8],
    cert_out: &mut [u8],
    cert_len: &mut usize,
    key: &RsaPrivate,
) -> Result<bool> {
    let mut bags = Reader::new(contents).seq()?;
    while !bags.is_empty() {
        let mut bag = bags.seq()?;
        let bid = bag.oid()?;
        let mut val = bag.explicit(der::TAG_CTX0)?;
        if der::oid_is(bid, OID_CERT_BAG) {
            // CertBag { certId OID, [0] OCTET STRING }
            let mut cb = val.seq()?;
            let cid = cb.oid()?;
            if !der::oid_is(cid, OID_X509_CERT) {
                continue;
            }
            let mut c0 = cb.explicit(der::TAG_CTX0)?;
            let cert = c0.octet()?;
            if !crate::cert::parse(cert).is_ok_and(|c| key.has_modulus(c.rsa_n)) {
                continue;
            }
            keep(cert_out, Some(cert))?;
            *cert_len = cert.len();
            return Ok(true);
        }
    }
    Ok(false)
}

/// Decrypt an EncryptedData `[0]`-wrapped content into `work`;
/// returns the plaintext length.
fn decrypt_encrypted_data(
    c0: &mut Reader,
    password: &[u8],
    work: &mut [u8],
    go: Go,
) -> Result<usize> {
    // content is an OCTET STRING wrapping the EncryptedData DER, OR the
    // EncryptedData SEQUENCE directly. OpenSSL wraps it in an OCTET STRING
    // only for the outer authSafe; here the [0] holds the EncryptedData
    // SEQUENCE directly.
    let mut ed = c0.seq()?; // EncryptedData
    let _ver = ed.u32()?;
    let mut eci = ed.seq()?; // EncryptedContentInfo
    let ctype = eci.oid()?;
    if !der::oid_is(ctype, OID_DATA) {
        return Err(Error::BadDer);
    }
    let algid = eci.expect(der::TAG_SEQUENCE)?;
    // [0] IMPLICIT encryptedContent (primitive context tag 0x80).
    let ct = eci.expect(0x80)?;
    pbes2_decrypt(algid, password, ct, work, go)
}

/// PBES2 decrypt `ct` with `password` (raw) into `work`; the
/// algorithm identifier is the DER content of the AlgId SEQUENCE.
fn pbes2_decrypt(
    algid: &[u8],
    password: &[u8],
    ct: &[u8],
    work: &mut [u8],
    go: Go,
) -> Result<usize> {
    let mut a = Reader::new(algid);
    let oid = a.oid()?;
    if !der::oid_is(oid, OID_PBES2) {
        return Err(Error::BadDer);
    }
    let mut params = a.seq()?; // { kdf, enc }
                               // keyDerivationFunc
    let mut kdf = params.seq()?;
    let koid = kdf.oid()?;
    if !der::oid_is(koid, OID_PBKDF2) {
        return Err(Error::BadDer);
    }
    let mut kp = kdf.seq()?; // PBKDF2-params
    let salt = kp.octet()?;
    let iter = rounds(&mut kp)?;
    // optional keyLength INTEGER, optional prf AlgId.
    let mut prf = Hash::Sha1; // default for PBKDF2
    while !kp.is_empty() {
        match kp.peek_tag() {
            Some(der::TAG_INT) => {
                let _ = kp.int()?; // keyLength, ignored (AES-256 => 32)
            }
            Some(der::TAG_SEQUENCE) => {
                let mut pa = kp.seq()?;
                let poid = pa.oid()?;
                prf = if der::oid_is(poid, OID_HMAC_SHA256) {
                    Hash::Sha256
                } else if der::oid_is(poid, OID_HMAC_SHA1) {
                    Hash::Sha1
                } else {
                    return Err(Error::BadDer);
                };
                if pa.peek_tag() == Some(der::TAG_NULL) {
                    pa.null()?;
                }
            }
            _ => {
                let _ = kp.tlv()?;
            }
        }
    }
    // encryptionScheme
    let mut enc = params.seq()?;
    let eoid = enc.oid()?;
    if !der::oid_is(eoid, OID_AES256_CBC) {
        return Err(Error::BadDer);
    }
    let iv = enc.octet()?;
    if iv.len() != 16 {
        return Err(Error::BadDer);
    }

    // Derive the AES-256 key.
    let mut aeskey = Zeroed([0u8; 32]);
    match prf {
        Hash::Sha1 => pbkdf2::pbkdf2_hmac_sha1(password, salt, iter, &mut aeskey.0, go)?,
        Hash::Sha256 => pbkdf2::pbkdf2_hmac_sha256(password, salt, iter, &mut aeskey.0, go)?,
    }
    let mut ivb = [0u8; 16];
    ivb.copy_from_slice(iv);

    if ct.is_empty() || ct.len() > work.len() || !ct.len().is_multiple_of(16) {
        return Err(Error::WrongPassword);
    }
    let buf = work.get_mut(..ct.len()).ok_or(Error::BadInput)?;
    buf.copy_from_slice(ct);
    aes::cbc_decrypt(&aeskey.0, &ivb, buf)?;
    aes::pkcs7_unpad(buf)
}

/// A key worked out here: zeros on every way out.
struct Zeroed([u8; 32]);

impl Drop for Zeroed {
    fn drop(&mut self) {
        self.0.fill(0);
        core::hint::black_box(&mut *self);
        compiler_fence(Ordering::SeqCst);
    }
}

/// Parse a PKCS#8 PrivateKeyInfo wrapping an RSAPrivateKey into an
/// [`RsaPrivate`], the signer's key reader.
///
/// This is the public accessor the sender ([`crate::writer::build_lotw`])
/// needs: [`seal::open`](crate::seal::open) returns exactly the PKCS#8 DER
/// that [`Opened::key_der`] held, and this turns it back into the key that
/// signs. It is the same parse `p12::open` does for the `.p12` key bag, so
/// a key opened either way signs identically.
pub fn rsa_from_pkcs8(pkcs8: &[u8]) -> Result<RsaPrivate> {
    parse_pkcs8_rsa(pkcs8)
}

/// Parse a PKCS#8 PrivateKeyInfo wrapping an RSAPrivateKey into an
/// [`RsaPrivate`].
fn parse_pkcs8_rsa(pkcs8: &[u8]) -> Result<RsaPrivate> {
    let mut r = Reader::new(pkcs8);
    let mut pki = r.seq()?;
    let _ver = pki.u32()?;
    let _alg = pki.seq()?; // { rsaEncryption, NULL }
    let rsa_der = pki.octet()?;
    let mut rk = Reader::new(rsa_der);
    let mut k = rk.seq()?; // RSAPrivateKey
    let _kver = k.u32()?;
    let n = k.int()?;
    let e = k.int()?;
    let _d = k.int()?;
    let p = k.int()?;
    let q = k.int()?;
    let dp = k.int()?;
    let dq = k.int()?;
    let qinv = k.int()?;
    RsaPrivate::from_components(n, e, p, q, dp, dq, qinv)
}

/// A naive byte-substring search (for the legacy-OID scan).
fn find_sub(hay: &[u8], needle: &[u8]) -> bool {
    if needle.is_empty() || hay.len() < needle.len() {
        return false;
    }
    hay.windows(needle.len()).any(|w| w == needle)
}
