//! The little of X.509 the radio needs from the ham's certificate: the
//! subject call sign, the serial, the issuer name, the validity window,
//! the RSA public key, and the ARRL's own extension fields (the call sign,
//! the QSO date range and the DXCC entity). It reads, it does not verify a
//! chain: the certificate's authority is the ARRL, checked by the service,
//! not by the radio (docs/LOGGING_DESIGN.md B4.3, B5.4).
//!
//! The ARRL extension OIDs (under IANA enterprise 12348, the ARRL) are
//! named constants from the ARRL's public developer-PKI documentation,
//! NOT read from TQSL's source; a test reads them back from a made-up
//! certificate.

use crate::der::{self, Reader};
use crate::{Error, Result};

/// 1.3.6.1.4.1.12348.1.1 — the station call sign.
pub const OID_CALLSIGN: &str = "1.3.6.1.4.1.12348.1.1";
/// 1.3.6.1.4.1.12348.1.2 — the earliest QSO date the key may sign.
pub const OID_QSO_NOT_BEFORE: &str = "1.3.6.1.4.1.12348.1.2";
/// 1.3.6.1.4.1.12348.1.3 — the latest QSO date the key may sign.
pub const OID_QSO_NOT_AFTER: &str = "1.3.6.1.4.1.12348.1.3";
/// 1.3.6.1.4.1.12348.1.4 — the DXCC entity number.
pub const OID_DXCC: &str = "1.3.6.1.4.1.12348.1.4";

/// commonName, 2.5.4.3, and organizationName, 2.5.4.10.
const OID_CN: &str = "2.5.4.3";
const OID_O: &str = "2.5.4.10";

/// A date, compared as `yyyymmdd`.
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Debug)]
pub struct Date {
    pub y: u16,
    pub m: u8,
    pub d: u8,
}

impl Date {
    pub fn ord(&self) -> u32 {
        (self.y as u32) * 10000 + (self.m as u32) * 100 + self.d as u32
    }
}

/// The fields read from a certificate. Strings and the public-key integers
/// are borrowed from the input.
pub struct CertInfo<'a> {
    pub serial: &'a [u8],
    pub issuer_cn: &'a [u8],
    pub issuer_o: &'a [u8],
    pub subject_cn: &'a [u8],
    pub not_before: Date,
    pub not_after: Date,
    pub rsa_n: &'a [u8],
    pub rsa_e: &'a [u8],
    pub call: Option<&'a [u8]>,
    pub qso_not_before: Option<Date>,
    pub qso_not_after: Option<Date>,
    pub dxcc: Option<u32>,
}

impl<'a> CertInfo<'a> {
    /// May the certificate sign a QSO of `date`? The QSO range says so, and
    /// it begins years before the certificate was issued: a renewed one, or
    /// one of a former call, signs contacts older than itself. Only one
    /// without a range goes by its own first day; none signs a contact past
    /// its own end. (That today is not past the end is the caller's to see.)
    /// Returns the specific refusal.
    pub fn valid_on(&self, date: Date) -> Result<()> {
        let d = date.ord();
        if d > self.not_after.ord() {
            return Err(Error::CertNotValidNow);
        }
        match self.qso_not_before {
            Some(nb) if d < nb.ord() => return Err(Error::DateOutOfRange),
            None if d < self.not_before.ord() => return Err(Error::CertNotValidNow),
            _ => {}
        }
        if let Some(na) = self.qso_not_after {
            if d > na.ord() {
                return Err(Error::DateOutOfRange);
            }
        }
        Ok(())
    }
}

/// Parse a DER X.509 certificate.
pub fn parse(der_bytes: &[u8]) -> Result<CertInfo<'_>> {
    let mut top = Reader::new(der_bytes);
    let mut cert = top.seq()?; // Certificate
    let mut tbs = cert.seq()?; // TBSCertificate

    // [0] version (optional).
    if tbs.peek_tag() == Some(der::TAG_CTX0) {
        let _ = tbs.expect(der::TAG_CTX0)?;
    }
    let serial = tbs.int()?;
    let _sigalg = tbs.seq()?; // signature AlgorithmIdentifier
    let issuer = tbs.seq()?; // issuer Name
    let issuer_cn = name_part(issuer, OID_CN).unwrap_or(&[]);
    let issuer_o = name_part(issuer, OID_O).unwrap_or(&[]);

    let mut validity = tbs.seq()?;
    let not_before = read_time(&mut validity)?;
    let not_after = read_time(&mut validity)?;

    let subject = tbs.seq()?;
    let subject_cn = name_part(subject, OID_CN).unwrap_or(&[]);

    let (rsa_n, rsa_e) = read_spki(&mut tbs)?;

    // Skip optional issuerUniqueID [1], subjectUniqueID [2].
    while matches!(tbs.peek_tag(), Some(der::TAG_CTX1) | Some(0xa2)) {
        let _ = tbs.tlv()?;
    }

    let mut call = None;
    let mut qso_not_before = None;
    let mut qso_not_after = None;
    let mut dxcc = None;

    // [3] EXPLICIT extensions.
    if tbs.peek_tag() == Some(0xa3) {
        let mut exp = tbs.explicit(0xa3)?;
        let mut exts = exp.seq()?; // SEQUENCE OF Extension
        while !exts.is_empty() {
            let mut ext = exts.seq()?;
            let oid = ext.oid()?;
            // optional critical BOOLEAN
            if ext.peek_tag() == Some(der::TAG_BOOL) {
                let _ = ext.expect(der::TAG_BOOL)?;
            }
            let val = ext.octet()?; // extnValue wraps DER
            if der::oid_is(oid, OID_CALLSIGN) {
                call = Some(ext_string(val)?);
            } else if der::oid_is(oid, OID_QSO_NOT_BEFORE) {
                qso_not_before = parse_iso_date(ext_string(val)?);
            } else if der::oid_is(oid, OID_QSO_NOT_AFTER) {
                qso_not_after = parse_iso_date(ext_string(val)?);
            } else if der::oid_is(oid, OID_DXCC) {
                dxcc = Some(ext_u32(val)?);
            }
        }
    }

    Ok(CertInfo {
        serial,
        issuer_cn,
        issuer_o,
        subject_cn,
        not_before,
        not_after,
        rsa_n,
        rsa_e,
        call,
        qso_not_before,
        qso_not_after,
        dxcc,
    })
}

/// The string content of the attribute `which` from a Name (RDNSequence).
fn name_part<'a>(name: Reader<'a>, which: &str) -> Option<&'a [u8]> {
    let mut rdns = name;
    let mut found: Option<&[u8]> = None;
    while !rdns.is_empty() {
        let mut set = rdns.set().ok()?;
        while !set.is_empty() {
            let mut atv = set.seq().ok()?;
            let oid = atv.oid().ok()?;
            let v = atv.tlv().ok()?;
            if der::oid_is(oid, which) {
                found = Some(v.content);
            }
        }
    }
    found
}

/// Read the validity Time (UTCTime or GeneralizedTime).
fn read_time(r: &mut Reader<'_>) -> Result<Date> {
    let t = r.tlv()?;
    match t.tag {
        der::TAG_UTCTIME => parse_utc(t.content),
        der::TAG_GENTIME => parse_gen(t.content),
        _ => Err(Error::BadDer),
    }
}

fn two(b: &[u8], i: usize) -> Result<u16> {
    let hi = *b.get(i).ok_or(Error::BadDer)?;
    let lo = *b.get(i + 1).ok_or(Error::BadDer)?;
    if !hi.is_ascii_digit() || !lo.is_ascii_digit() {
        return Err(Error::BadDer);
    }
    Ok(((hi - b'0') as u16) * 10 + (lo - b'0') as u16)
}

fn parse_utc(b: &[u8]) -> Result<Date> {
    // YYMMDDHHMMSSZ
    if b.len() < 12 {
        return Err(Error::BadDer);
    }
    let yy = two(b, 0)?;
    let y = if yy >= 50 { 1900 + yy } else { 2000 + yy };
    Ok(Date {
        y,
        m: two(b, 2)? as u8,
        d: two(b, 4)? as u8,
    })
}

fn parse_gen(b: &[u8]) -> Result<Date> {
    // YYYYMMDDHHMMSSZ
    if b.len() < 14 {
        return Err(Error::BadDer);
    }
    let y = two(b, 0)? * 100 + two(b, 2)?;
    Ok(Date {
        y,
        m: two(b, 4)? as u8,
        d: two(b, 6)? as u8,
    })
}

/// A "YYYY-MM-DD" ASCII date (the ARRL QSO-date extensions). None if empty
/// or malformed.
fn parse_iso_date(s: &[u8]) -> Option<Date> {
    if s.is_empty() {
        return None;
    }
    // Accept YYYY-MM-DD or YYYYMMDD.
    let digits: [Option<u8>; 8] = extract8(s)?;
    let d = |i: usize| digits[i].map(|x| x as u16);
    let y = d(0)? * 1000 + d(1)? * 100 + d(2)? * 10 + d(3)?;
    let m = (d(4)? * 10 + d(5)?) as u8;
    let dd = (d(6)? * 10 + d(7)?) as u8;
    if m == 0 || m > 12 || dd == 0 || dd > 31 {
        return None;
    }
    Some(Date { y, m, d: dd })
}

fn extract8(s: &[u8]) -> Option<[Option<u8>; 8]> {
    let mut out = [None; 8];
    let mut n = 0;
    for &c in s {
        if c.is_ascii_digit() {
            if n >= 8 {
                return None;
            }
            out[n] = Some(c - b'0');
            n += 1;
        } else if c != b'-' {
            return None;
        }
    }
    if n == 8 {
        Some(out)
    } else {
        None
    }
}

/// The inner string of an extension value (UTF8/Printable/IA5).
fn ext_string(val: &[u8]) -> Result<&[u8]> {
    let mut r = Reader::new(val);
    let t = r.tlv()?;
    match t.tag {
        der::TAG_UTF8 | der::TAG_PRINTABLE | der::TAG_IA5 => Ok(t.content),
        _ => Err(Error::BadDer),
    }
}

/// The inner integer of an extension value (the DXCC entity).
fn ext_u32(val: &[u8]) -> Result<u32> {
    let mut r = Reader::new(val);
    r.u32()
}

/// Read subjectPublicKeyInfo: `(n, e)` of the RSA public key.
fn read_spki<'a>(tbs: &mut Reader<'a>) -> Result<(&'a [u8], &'a [u8])> {
    let mut spki = tbs.seq()?;
    let _alg = spki.seq()?; // AlgorithmIdentifier { rsaEncryption, NULL }
    let bitstr = spki.expect(der::TAG_BIT_STRING)?;
    // First byte is the count of unused bits (0 for a byte-aligned key).
    let first = *bitstr.first().ok_or(Error::BadDer)?;
    if first != 0 {
        return Err(Error::BadDer);
    }
    let key_der = bitstr.get(1..).ok_or(Error::BadDer)?;
    let mut rk = Reader::new(key_der);
    let mut rsa = rk.seq()?; // RSAPublicKey { modulus, publicExponent }
    let n = rsa.int()?;
    let e = rsa.int()?;
    Ok((n, e))
}
