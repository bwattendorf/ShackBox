//! A strict DER reader, enough for PKCS #12, PKCS #8, X.509 and the small
//! algorithm-identifier structures OpenSSL writes in a `.p12`. It reads
//! definite-length TLVs only (DER, not BER), rejects indefinite lengths
//! and non-minimal long-form lengths, and never allocates or panics: a
//! value is a borrowed slice of the input.

use crate::{Error, Result};

// DER tags used here.
pub const TAG_BOOL: u8 = 0x01;
pub const TAG_INT: u8 = 0x02;
pub const TAG_BIT_STRING: u8 = 0x03;
pub const TAG_OCTET_STRING: u8 = 0x04;
pub const TAG_NULL: u8 = 0x05;
pub const TAG_OID: u8 = 0x06;
pub const TAG_UTF8: u8 = 0x0c;
pub const TAG_PRINTABLE: u8 = 0x13;
pub const TAG_IA5: u8 = 0x16;
pub const TAG_UTCTIME: u8 = 0x17;
pub const TAG_GENTIME: u8 = 0x18;
pub const TAG_SEQUENCE: u8 = 0x30;
pub const TAG_SET: u8 = 0x31;
pub const TAG_CTX0: u8 = 0xa0; // [0] constructed (EXPLICIT)
pub const TAG_CTX1: u8 = 0xa1;

/// A cursor over a DER byte string.
#[derive(Clone, Copy)]
pub struct Reader<'a> {
    buf: &'a [u8],
}

/// One TLV: its tag and its content (value) bytes.
pub struct Tlv<'a> {
    pub tag: u8,
    pub content: &'a [u8],
}

impl<'a> Reader<'a> {
    pub fn new(buf: &'a [u8]) -> Self {
        Reader { buf }
    }

    pub fn is_empty(&self) -> bool {
        self.buf.is_empty()
    }

    pub fn rest(&self) -> &'a [u8] {
        self.buf
    }

    /// The next tag without consuming, if any.
    pub fn peek_tag(&self) -> Option<u8> {
        self.buf.first().copied()
    }

    /// Read the next TLV, advancing past it.
    pub fn tlv(&mut self) -> Result<Tlv<'a>> {
        let b = self.buf;
        let tag = *b.first().ok_or(Error::BadDer)?;
        // High tag numbers (multi-byte tags) are not used here.
        if tag & 0x1f == 0x1f {
            return Err(Error::BadDer);
        }
        let len_byte = *b.get(1).ok_or(Error::BadDer)?;
        let (len, hdr) = if len_byte < 0x80 {
            (len_byte as usize, 2usize)
        } else {
            let n = (len_byte & 0x7f) as usize;
            if n == 0 || n > 4 {
                // 0 is indefinite length (not DER); > 4 is unreasonably long.
                return Err(Error::BadDer);
            }
            let mut len = 0usize;
            for i in 0..n {
                let lb = *b.get(2 + i).ok_or(Error::BadDer)? as usize;
                len = (len << 8) | lb;
            }
            // Minimal encoding: the value must not fit in the short form,
            // and the first length byte must be non-zero.
            if len < 0x80 || *b.get(2).ok_or(Error::BadDer)? == 0 {
                return Err(Error::BadDer);
            }
            (len, 2 + n)
        };
        let end = hdr.checked_add(len).ok_or(Error::BadDer)?;
        let content = b.get(hdr..end).ok_or(Error::BadDer)?;
        self.buf = b.get(end..).ok_or(Error::BadDer)?;
        Ok(Tlv { tag, content })
    }

    /// Read a TLV and check its tag.
    pub fn expect(&mut self, tag: u8) -> Result<&'a [u8]> {
        let t = self.tlv()?;
        if t.tag != tag {
            return Err(Error::BadDer);
        }
        Ok(t.content)
    }

    /// Read a SEQUENCE and return a reader over its contents.
    pub fn seq(&mut self) -> Result<Reader<'a>> {
        Ok(Reader::new(self.expect(TAG_SEQUENCE)?))
    }

    /// Read a SET and return a reader over its contents.
    pub fn set(&mut self) -> Result<Reader<'a>> {
        Ok(Reader::new(self.expect(TAG_SET)?))
    }

    /// Read an OBJECT IDENTIFIER's raw content bytes.
    pub fn oid(&mut self) -> Result<&'a [u8]> {
        self.expect(TAG_OID)
    }

    /// Read an INTEGER's content bytes (big-endian, as encoded; a positive
    /// integer may carry a leading 0x00). Rejects a negative integer.
    pub fn int(&mut self) -> Result<&'a [u8]> {
        let v = self.expect(TAG_INT)?;
        if v.is_empty() {
            return Err(Error::BadDer);
        }
        // DER integers are minimal; a leading 0x00 is only allowed to keep
        // the value positive, and 0x00 0x00 or 0xff-prefixing is wrong.
        if v.len() >= 2 {
            let b0 = *v.first().unwrap_or(&0);
            let b1 = *v.get(1).unwrap_or(&0);
            if (b0 == 0x00 && b1 & 0x80 == 0) || (b0 == 0xff) {
                return Err(Error::BadDer);
            }
        }
        if *v.first().unwrap_or(&0) & 0x80 != 0 {
            // Negative integer: not expected anywhere here.
            return Err(Error::BadDer);
        }
        Ok(v)
    }

    /// Read an INTEGER as a u32 (rejecting anything larger).
    pub fn u32(&mut self) -> Result<u32> {
        let v = self.int()?;
        // Skip a single leading zero.
        let s = if v.len() > 1 && *v.first().unwrap_or(&0) == 0 {
            v.get(1..).unwrap_or(&[])
        } else {
            v
        };
        if s.len() > 4 {
            return Err(Error::BadInput);
        }
        let mut n = 0u32;
        for &b in s {
            n = (n << 8) | b as u32;
        }
        Ok(n)
    }

    /// Read an OCTET STRING's content.
    pub fn octet(&mut self) -> Result<&'a [u8]> {
        self.expect(TAG_OCTET_STRING)
    }

    /// Read a NULL (content must be empty).
    pub fn null(&mut self) -> Result<()> {
        let c = self.expect(TAG_NULL)?;
        if c.is_empty() {
            Ok(())
        } else {
            Err(Error::BadDer)
        }
    }

    /// Read an EXPLICIT [n] context tag and return a reader over its one
    /// inner TLV's bytes (the whole content, which the caller then parses).
    pub fn explicit(&mut self, tag: u8) -> Result<Reader<'a>> {
        Ok(Reader::new(self.expect(tag)?))
    }
}

/// Compare an OID's content bytes to a dotted string's DER encoding without
/// allocating: encode `want` on the fly and compare. `want` is a short
/// ASCII OID like "1.2.840.113549.1.5.13".
pub fn oid_is(content: &[u8], want: &str) -> bool {
    let mut enc = [0u8; 32];
    match encode_oid(want, &mut enc) {
        Ok(n) => enc.get(..n) == Some(content),
        Err(_) => false,
    }
}

/// Encode a dotted OID into `out`, returning its length. Supports the arcs
/// this crate names (all fit in 32 bytes).
pub fn encode_oid(dotted: &str, out: &mut [u8]) -> Result<usize> {
    let mut parts = dotted.split('.');
    let a: u32 = parts.next().and_then(parse_u32).ok_or(Error::BadInput)?;
    let b: u32 = parts.next().and_then(parse_u32).ok_or(Error::BadInput)?;
    if a > 2 || (a < 2 && b >= 40) {
        return Err(Error::BadInput);
    }
    let mut pos = 0usize;
    put_base128(a * 40 + b, out, &mut pos)?;
    for p in parts {
        let v = parse_u32(p).ok_or(Error::BadInput)?;
        put_base128(v, out, &mut pos)?;
    }
    Ok(pos)
}

fn parse_u32(s: &str) -> Option<u32> {
    if s.is_empty() {
        return None;
    }
    let mut n: u32 = 0;
    for c in s.bytes() {
        if !c.is_ascii_digit() {
            return None;
        }
        n = n.checked_mul(10)?.checked_add((c - b'0') as u32)?;
    }
    Some(n)
}

fn put_base128(mut v: u32, out: &mut [u8], pos: &mut usize) -> Result<()> {
    let mut tmp = [0u8; 5];
    let mut i = 0;
    tmp[i] = (v & 0x7f) as u8;
    i += 1;
    v >>= 7;
    while v != 0 {
        tmp[i] = ((v & 0x7f) as u8) | 0x80;
        i += 1;
        v >>= 7;
    }
    // tmp holds little-endian base-128 groups; emit most-significant first.
    for j in (0..i).rev() {
        *out.get_mut(*pos).ok_or(Error::OutputTooSmall)? = tmp[j];
        *pos += 1;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_sequence_of_integers() {
        // SEQUENCE { INTEGER 1, INTEGER 256 }
        let der = [0x30, 0x07, 0x02, 0x01, 0x01, 0x02, 0x02, 0x01, 0x00];
        let mut r = Reader::new(&der);
        let mut seq = r.seq().unwrap();
        assert_eq!(seq.u32().unwrap(), 1);
        assert_eq!(seq.u32().unwrap(), 256);
        assert!(seq.is_empty());
    }

    #[test]
    fn long_form_length() {
        // OCTET STRING of 130 bytes: tag 04, len 0x81 0x82.
        let mut der = std::vec::Vec::new();
        der.push(0x04);
        der.push(0x81);
        der.push(130);
        der.extend(core::iter::repeat_n(0xaa, 130));
        let mut r = Reader::new(&der);
        let c = r.octet().unwrap();
        assert_eq!(c.len(), 130);
    }

    #[test]
    fn rejects_indefinite_length() {
        let der = [0x30, 0x80, 0x00, 0x00];
        let mut r = Reader::new(&der);
        assert!(matches!(r.tlv(), Err(Error::BadDer)));
    }

    #[test]
    fn rejects_non_minimal_length() {
        // length 1 encoded in long form (0x81 0x01) is not minimal.
        let der = [0x04, 0x81, 0x01, 0xaa];
        let mut r = Reader::new(&der);
        assert!(matches!(r.tlv(), Err(Error::BadDer)));
    }

    #[test]
    fn rejects_truncated() {
        let der = [0x04, 0x05, 0x01, 0x02];
        let mut r = Reader::new(&der);
        assert!(matches!(r.tlv(), Err(Error::BadDer)));
    }

    #[test]
    fn oid_encode_and_match() {
        // rsaEncryption 1.2.840.113549.1.1.1
        let mut out = [0u8; 32];
        let n = encode_oid("1.2.840.113549.1.1.1", &mut out).unwrap();
        assert_eq!(
            &out[..n],
            &[0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01]
        );
        assert!(oid_is(&out[..n], "1.2.840.113549.1.1.1"));
        assert!(!oid_is(&out[..n], "1.2.840.113549.1.1.5"));
    }

    #[test]
    fn integer_leading_zero_for_sign() {
        // INTEGER 0x80 is encoded 02 02 00 80 (positive).
        let der = [0x02, 0x02, 0x00, 0x80];
        let mut r = Reader::new(&der);
        assert_eq!(r.u32().unwrap(), 0x80);
    }

    #[test]
    fn integer_rejects_non_minimal() {
        // 02 02 00 00 is not minimal.
        let der = [0x02, 0x02, 0x00, 0x00];
        let mut r = Reader::new(&der);
        assert!(matches!(r.int(), Err(Error::BadDer)));
    }
}
