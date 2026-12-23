//! FX.25 transmit: an AX.25 frame into a correlation tag and a codeblock.
//!
//! The codeblock holds an ordinary HDLC frame (opening flag, the frame and
//! its FCS bit-stuffed, closing flag), packed LSB first, then pad, then
//! the Reed-Solomon check bytes. The pad is 0x7E: a partial last byte gets
//! the top bits of 0x7E (the specification's rule), the rest whole 0x7E.
//! Because the frame inside is a normal HDLC frame, a plain AX.25 receiver
//! still finds it; the tag and check bytes are noise to it.
//!
//! Send at least four 0x7E flags before (the preamble) and two after; the
//! output here is the tag and the codeblock only. Bytes go out LSB first,
//! through the same NRZI as AX.25. Nothing here keys a transmitter.

use crate::rs::Rs;
use crate::tag::{smallest, Code};
use aprs::crc::crc16_x25;

/// Bytes of the largest output: tag plus a 255-byte codeblock.
pub const OUT_MAX: usize = 8 + 255;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TxError {
    /// Check bytes must be 16, 32 or 64.
    BadCheck,
    /// The frame (stuffed, with flags and FCS) does not fit any code with
    /// that many check bytes.
    TooLong,
    /// Shorter than an address pair and control field (15 bytes).
    TooShort,
    /// `out` is smaller than the result.
    OutTooSmall,
}

/// What `encode` wrote.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Encoded {
    /// Bytes written: 8 (tag) plus the codeblock length.
    pub len: usize,
    pub code: Code,
    /// Bytes of the codeblock that hold the HDLC frame (before the pad).
    pub frame_bytes: usize,
}

/// LSB-first bit packer.
struct Bits<'a> {
    buf: &'a mut [u8],
    nbits: usize,
}

impl Bits<'_> {
    fn push(&mut self, bit: u8) -> bool {
        let i = self.nbits / 8;
        if i >= self.buf.len() {
            return false;
        }
        if bit & 1 != 0 {
            self.buf[i] |= 1 << (self.nbits % 8);
        }
        self.nbits += 1;
        true
    }

    fn flag(&mut self) -> bool {
        (0..8).all(|i| self.push((0x7E >> i) & 1))
    }
}

/// The HDLC bits of `frame` + FCS between two flags, packed LSB first
/// into `buf` (cleared first). Returns the number of bits, or None if
/// they do not fit.
fn hdlc_bits(frame: &[u8], buf: &mut [u8]) -> Option<usize> {
    buf.fill(0);
    let mut b = Bits { buf, nbits: 0 };
    if !b.flag() {
        return None;
    }
    let fcs = crc16_x25(frame).to_le_bytes();
    let mut ones = 0;
    for &byte in frame.iter().chain(fcs.iter()) {
        for i in 0..8 {
            let bit = (byte >> i) & 1;
            if !b.push(bit) {
                return None;
            }
            if bit == 1 {
                ones += 1;
                if ones == 5 {
                    if !b.push(0) {
                        return None;
                    }
                    ones = 0;
                }
            } else {
                ones = 0;
            }
        }
    }
    if !b.flag() {
        return None;
    }
    Some(b.nbits)
}

/// Encode `frame` (an AX.25 frame without FCS: addresses, control, PID,
/// info) with `check` (16, 32 or 64) check bytes, using the smallest code
/// that holds it. Writes the 8 tag bytes (in sending order) and the
/// codeblock into `out`.
pub fn encode(frame: &[u8], check: usize, out: &mut [u8]) -> Result<Encoded, TxError> {
    if !matches!(check, 16 | 32 | 64) {
        return Err(TxError::BadCheck);
    }
    if frame.len() < 15 {
        return Err(TxError::TooShort);
    }
    let mut data = [0u8; 255];
    let nbits = hdlc_bits(frame, &mut data[..255 - check]).ok_or(TxError::TooLong)?;
    let used = nbits.div_ceil(8);
    let code = *smallest(used, check).ok_or(TxError::TooLong)?;
    let (n, k) = (code.n as usize, code.k as usize);
    if out.len() < 8 + n {
        return Err(TxError::OutTooSmall);
    }
    // Pad: the top of 0x7E over the free bits of the last byte, then
    // whole flags.
    let m = nbits % 8;
    if m != 0 {
        data[used - 1] |= 0x7E & (0xFFu8 << m);
    }
    data[used..k].fill(0x7E);

    let rs = Rs::new(check, 1).map_err(|_| TxError::BadCheck)?;
    out[..8].copy_from_slice(&code.value.to_le_bytes());
    out[8..8 + k].copy_from_slice(&data[..k]);
    rs.encode(&data[..k], &mut out[8 + k..8 + n])
        .map_err(|_| TxError::TooLong)?;
    Ok(Encoded {
        len: 8 + n,
        code,
        frame_bytes: used,
    })
}

/// The longest frame (without FCS) that always fits with `check` check
/// bytes, whatever its bit stuffing: the worst case stuffs one bit in
/// every five.
pub fn max_frame(check: usize) -> usize {
    let k = crate::tag::CODES
        .iter()
        .filter(|c| c.check_bytes() == check)
        .map(|c| c.k as usize)
        .max()
        .unwrap_or(0);
    // 16 flag bits + (len + 2) * 8 * 6 / 5 <= k * 8
    let bits = (k * 8).saturating_sub(16);
    (bits * 5 / 48).saturating_sub(2)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn refuses_bad_input() {
        let mut out = [0u8; OUT_MAX];
        assert_eq!(encode(&[0; 20], 8, &mut out), Err(TxError::BadCheck));
        assert_eq!(encode(&[0; 10], 16, &mut out), Err(TxError::TooShort));
        assert_eq!(encode(&[0xFF; 239], 16, &mut out), Err(TxError::TooLong));
        assert_eq!(
            encode(&[0; 20], 16, &mut out[..40]),
            Err(TxError::OutTooSmall)
        );
    }

    #[test]
    fn max_frame_always_fits() {
        for check in [16, 32, 64] {
            let m = max_frame(check);
            assert!(m > 100);
            let mut out = [0u8; OUT_MAX];
            // All ones: the most stuffing possible.
            assert!(encode(&[0xFF; 255][..m], check, &mut out).is_ok());
        }
    }

    #[test]
    fn pad_follows_the_closing_flag() {
        let frame: [u8; 16] = core::array::from_fn(|i| (i as u8) * 2);
        let mut out = [0u8; OUT_MAX];
        let e = encode(&frame, 16, &mut out).unwrap();
        assert_eq!(e.code.tag, 4);
        assert_eq!(out[8], 0x7E, "codeblock starts with a flag");
        for &b in &out[8 + e.frame_bytes..8 + e.code.k as usize] {
            assert_eq!(b, 0x7E);
        }
    }
}
