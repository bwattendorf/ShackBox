//! Base64 both ways (RFC 4648, standard alphabet). Encoding can wrap at a
//! column for the PEM-style certificate field the `.tq8` writer needs.
//! Decoding ignores line breaks and spaces. Into caller buffers, no heap.

use crate::{Error, Result};

const ENC: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/// Base64-encode `input` into `out`; returns the length written. No line
/// breaks.
pub fn encode(input: &[u8], out: &mut [u8]) -> Result<usize> {
    encode_wrapped(input, out, 0)
}

/// Base64-encode `input` into `out`, inserting a `\n` after every `width`
/// output characters (0 means no wrapping). Returns the length written.
pub fn encode_wrapped(input: &[u8], out: &mut [u8], width: usize) -> Result<usize> {
    let mut o = 0usize;
    let mut col = 0usize;
    for chunk in input.chunks(3) {
        let b0 = *chunk.first().unwrap_or(&0) as u32;
        let b1 = *chunk.get(1).unwrap_or(&0) as u32;
        let b2 = *chunk.get(2).unwrap_or(&0) as u32;
        let n = (b0 << 16) | (b1 << 8) | b2;
        let four = [
            ENC[(n >> 18) as usize & 63],
            ENC[(n >> 12) as usize & 63],
            if chunk.len() > 1 {
                ENC[(n >> 6) as usize & 63]
            } else {
                b'='
            },
            if chunk.len() > 2 {
                ENC[n as usize & 63]
            } else {
                b'='
            },
        ];
        for &c in &four {
            if width != 0 && col == width {
                *out.get_mut(o).ok_or(Error::OutputTooSmall)? = b'\n';
                o += 1;
                col = 0;
            }
            *out.get_mut(o).ok_or(Error::OutputTooSmall)? = c;
            o += 1;
            col += 1;
        }
    }
    Ok(o)
}

fn dval(c: u8) -> Option<u8> {
    match c {
        b'A'..=b'Z' => Some(c - b'A'),
        b'a'..=b'z' => Some(c - b'a' + 26),
        b'0'..=b'9' => Some(c - b'0' + 52),
        b'+' => Some(62),
        b'/' => Some(63),
        _ => None,
    }
}

/// Base64-decode `input` into `out`, ignoring `\n`, `\r` and spaces.
/// Returns the length written.
pub fn decode(input: &[u8], out: &mut [u8]) -> Result<usize> {
    let mut acc = 0u32;
    let mut bits = 0u32;
    let mut o = 0usize;
    let mut pad = 0usize;
    for &c in input {
        match c {
            b'\n' | b'\r' | b' ' | b'\t' => continue,
            b'=' => {
                pad += 1;
                continue;
            }
            _ => {}
        }
        if pad != 0 {
            return Err(Error::BadInput); // data after padding
        }
        let v = dval(c).ok_or(Error::BadInput)?;
        acc = (acc << 6) | v as u32;
        bits += 6;
        if bits >= 8 {
            bits -= 8;
            let byte = (acc >> bits) as u8;
            *out.get_mut(o).ok_or(Error::OutputTooSmall)? = byte;
            o += 1;
        }
    }
    if pad > 2 {
        return Err(Error::BadInput);
    }
    Ok(o)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn enc_str(input: &[u8]) -> std::string::String {
        let mut out = [0u8; 256];
        let n = encode(input, &mut out).unwrap();
        std::string::String::from_utf8(out[..n].to_vec()).unwrap()
    }

    // RFC 4648 section 10 test vectors.
    #[test]
    fn rfc4648() {
        assert_eq!(enc_str(b""), "");
        assert_eq!(enc_str(b"f"), "Zg==");
        assert_eq!(enc_str(b"fo"), "Zm8=");
        assert_eq!(enc_str(b"foo"), "Zm9v");
        assert_eq!(enc_str(b"foob"), "Zm9vYg==");
        assert_eq!(enc_str(b"fooba"), "Zm9vYmE=");
        assert_eq!(enc_str(b"foobar"), "Zm9vYmFy");
    }

    #[test]
    fn round_trip() {
        let data: std::vec::Vec<u8> = (0u8..=255).collect();
        let mut enc = [0u8; 512];
        let n = encode(&data, &mut enc).unwrap();
        let mut dec = [0u8; 256];
        let m = decode(&enc[..n], &mut dec).unwrap();
        assert_eq!(&dec[..m], data.as_slice());
    }

    #[test]
    fn wrap_64() {
        let data = [0xffu8; 60]; // 80 base64 chars
        let mut out = [0u8; 128];
        let n = encode_wrapped(&data, &mut out, 64).unwrap();
        // One newline inserted after column 64.
        assert_eq!(out[..n].iter().filter(|&&c| c == b'\n').count(), 1);
        assert_eq!(out[64], b'\n');
        // Decode ignores the newline.
        let mut dec = [0u8; 64];
        let m = decode(&out[..n], &mut dec).unwrap();
        assert_eq!(&dec[..m], &data[..]);
    }

    #[test]
    fn decode_rejects_bad() {
        let mut out = [0u8; 16];
        assert!(matches!(decode(b"Zg=*", &mut out), Err(Error::BadInput)));
    }
}
