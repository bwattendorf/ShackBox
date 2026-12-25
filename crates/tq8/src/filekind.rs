//! Tell what kind of file the ham chose, so the radio or the host tool can
//! give a plain message instead of a cryptic error (docs/LOGGING_DESIGN.md
//! B5.5). It looks at the content, not the name.

use crate::der::{self, Reader};

/// What a chosen file is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum FileKind {
    /// A PKCS #12 `.p12`: the file the radio wants.
    Pkcs12,
    /// A TQSL certificate reply (`.tq6`): the certificate, no private key.
    TqslCertReply,
    /// A TQSL certificate request (`.tq5`).
    TqslRequest,
    /// A gzip file: a signed log (`.tq8`) or a TQSL backup.
    Gzip,
    /// A PEM file (`-----BEGIN ...`).
    Pem,
    /// Something else.
    Unknown,
}

/// Classify `bytes` by content.
pub fn detect(bytes: &[u8]) -> FileKind {
    if bytes.len() >= 2 && bytes.first() == Some(&0x1f) && bytes.get(1) == Some(&0x8b) {
        return FileKind::Gzip;
    }
    if is_pkcs12(bytes) {
        return FileKind::Pkcs12;
    }
    // Text tags (TQSL request is more specific than the reply).
    if contains(bytes, b"TQSL_CRQ") {
        return FileKind::TqslRequest;
    }
    if contains(bytes, b"TQSL_CERT") {
        return FileKind::TqslCertReply;
    }
    if starts_pem(bytes) {
        return FileKind::Pem;
    }
    FileKind::Unknown
}

/// A plain message for the operator (B5.5). The `.p12` kind has none here:
/// it is the wanted file and goes on to be read.
pub fn message(kind: FileKind) -> &'static str {
    match kind {
        FileKind::Pkcs12 => "",
        FileKind::TqslCertReply => {
            "This is the certificate the ARRL sent you; it has no private key. \
             Load it into TQSL on the computer that made the request, then save a .p12 there."
        }
        FileKind::TqslRequest => "This is a request to the ARRL, not a certificate.",
        FileKind::Gzip => {
            "This is a signed log or a TQSL backup, not a certificate. \
             In TQSL use Save Callsign Certificate to File."
        }
        FileKind::Pem => "The radio needs the .p12 file that TQSL saves.",
        FileKind::Unknown => "Not a certificate file.",
    }
}

/// A cheap structural check for a PKCS #12 PFX (no MAC, no decryption).
fn is_pkcs12(bytes: &[u8]) -> bool {
    let mut top = Reader::new(bytes);
    let mut pfx = match top.seq() {
        Ok(p) => p,
        Err(_) => return false,
    };
    if pfx.u32() != Ok(3) {
        return false;
    }
    let mut ci = match pfx.seq() {
        Ok(c) => c,
        Err(_) => return false,
    };
    match ci.oid() {
        Ok(oid) => der::oid_is(oid, "1.2.840.113549.1.7.1"),
        Err(_) => false,
    }
}

fn contains(hay: &[u8], needle: &[u8]) -> bool {
    !needle.is_empty()
        && hay.len() >= needle.len()
        && hay.windows(needle.len()).any(|w| w == needle)
}

fn starts_pem(bytes: &[u8]) -> bool {
    let s = skip_ws(bytes);
    s.len() >= 10 && s.get(..10) == Some(b"-----BEGIN")
}

fn skip_ws(bytes: &[u8]) -> &[u8] {
    let mut i = 0;
    while i < bytes.len() && matches!(bytes.get(i), Some(b' ' | b'\t' | b'\r' | b'\n')) {
        i += 1;
    }
    bytes.get(i..).unwrap_or(&[])
}

#[cfg(test)]
mod tests {
    use super::*;

    const P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/k1abc_sha256.p12");
    const GZIP: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/a_gzip.bin");
    const PEM: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/a_pem.pem");
    const TQ6: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/a_tq6.tq6");
    const TQ5: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/a_tq5.tq5");

    #[test]
    fn detects_each_kind() {
        assert_eq!(detect(P12), FileKind::Pkcs12);
        assert_eq!(detect(GZIP), FileKind::Gzip);
        assert_eq!(detect(PEM), FileKind::Pem);
        assert_eq!(detect(TQ6), FileKind::TqslCertReply);
        assert_eq!(detect(TQ5), FileKind::TqslRequest);
        assert_eq!(detect(b""), FileKind::Unknown);
        assert_eq!(detect(b"random bytes"), FileKind::Unknown);
    }

    #[test]
    fn every_kind_has_a_message() {
        for k in [
            FileKind::TqslCertReply,
            FileKind::TqslRequest,
            FileKind::Gzip,
            FileKind::Pem,
            FileKind::Unknown,
        ] {
            assert!(!message(k).is_empty());
        }
    }
}
