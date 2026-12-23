//! IL2P transmit: an AX.25 frame into sync word, header, payload blocks
//! and (optionally) the trailing CRC.
//!
//! The header's 13 bytes are scrambled and get 2 Reed-Solomon parity
//! bytes; the payload is cut into nearly equal blocks of at most 239
//! bytes (larger blocks first), each scrambled and given 16 parity bytes.
//! The codes are over GF(256) with x^8+x^4+x^3+x^2+1 and first root 0
//! (specification). Bytes go out MSB first with no bit stuffing; the
//! preamble (alternating bits, e.g. 0x55 bytes) is the caller's. Nothing
//! here keys a transmitter.

use crate::hamming::encode_crc;
use crate::header::{build, HeaderError, HEADER_LEN, PAYLOAD_MAX};
use crate::scramble::scramble;
use aprs::crc::crc16_x25;
use fx25::rs::Rs;

/// The sync word, sent MSB first.
pub const SYNC: u32 = 0xF1_5E48;
/// Header parity bytes.
pub const HEADER_PARITY: usize = 2;
/// Parity bytes per payload block.
pub const BLOCK_PARITY: usize = 16;
/// Most data bytes in one payload block.
pub const BLOCK_MAX: usize = 239;
/// Largest output: sync, header, a full payload in 5 blocks, CRC.
pub const OUT_MAX: usize = 3 + HEADER_LEN + HEADER_PARITY + PAYLOAD_MAX + 5 * BLOCK_PARITY + 4;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TxError {
    /// Over 1023 payload bytes.
    TooLong,
    /// Shorter than two addresses and a control field (15 bytes).
    TooShort,
    /// `out` is smaller than the packet.
    OutTooSmall,
}

/// What `encode` wrote.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Encoded {
    pub len: usize,
    /// The header was type 1 (translated); else type 0 (whole frame).
    pub type1: bool,
    pub payload: usize,
    pub blocks: usize,
}

/// The payload's block sizes (specification): `count` blocks, the first
/// `large` of them one byte longer than `small`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Blocks {
    pub count: usize,
    pub small: usize,
    pub large: usize,
}

impl Blocks {
    pub fn for_payload(bytes: usize) -> Blocks {
        if bytes == 0 {
            return Blocks {
                count: 0,
                small: 0,
                large: 0,
            };
        }
        let count = bytes.div_ceil(BLOCK_MAX);
        let small = bytes / count;
        Blocks {
            count,
            small,
            large: bytes - count * small,
        }
    }

    /// Data bytes in block `i`.
    pub fn size(&self, i: usize) -> usize {
        if i < self.large {
            self.small + 1
        } else {
            self.small
        }
    }

    /// Bytes on air for the payload, parity included.
    pub fn air_bytes(&self) -> usize {
        let mut n = 0;
        for i in 0..self.count {
            n += self.size(i) + BLOCK_PARITY;
        }
        n
    }
}

/// Bytes `encode` would write for a payload of `payload` bytes.
pub fn packet_len(payload: usize, crc: bool) -> usize {
    3 + HEADER_LEN
        + HEADER_PARITY
        + Blocks::for_payload(payload).air_bytes()
        + if crc { 4 } else { 0 }
}

/// Encode `frame` (an AX.25 frame without FCS) into `out`: sync word,
/// header, payload blocks, and the Hamming-coded CRC when `crc` is set.
pub fn encode(frame: &[u8], crc: bool, out: &mut [u8]) -> Result<Encoded, TxError> {
    if frame.len() < 15 {
        return Err(TxError::TooShort);
    }
    let b = build(frame).map_err(|e| match e {
        HeaderError::TooLong | HeaderError::Invalid => TxError::TooLong,
    })?;
    let payload = &frame[b.payload_at..];
    if payload.len() > PAYLOAD_MAX {
        return Err(TxError::TooLong);
    }
    let blocks = Blocks::for_payload(payload.len());
    let len = packet_len(payload.len(), crc);
    if out.len() < len {
        return Err(TxError::OutTooSmall);
    }
    let hrs = Rs::new(HEADER_PARITY, 0).map_err(|_| TxError::TooLong)?;
    let prs = Rs::new(BLOCK_PARITY, 0).map_err(|_| TxError::TooLong)?;

    out[..3].copy_from_slice(&SYNC.to_be_bytes()[1..]);
    let mut at = 3;
    scramble(&b.header, &mut out[at..at + HEADER_LEN]);
    let (data, rest) = out[at..].split_at_mut(HEADER_LEN);
    hrs.encode(data, &mut rest[..HEADER_PARITY])
        .map_err(|_| TxError::TooLong)?;
    at += HEADER_LEN + HEADER_PARITY;

    let mut from = 0;
    for i in 0..blocks.count {
        let n = blocks.size(i);
        scramble(&payload[from..from + n], &mut out[at..at + n]);
        let (data, rest) = out[at..].split_at_mut(n);
        prs.encode(data, &mut rest[..BLOCK_PARITY])
            .map_err(|_| TxError::TooLong)?;
        at += n + BLOCK_PARITY;
        from += n;
    }
    if crc {
        out[at..at + 4].copy_from_slice(&encode_crc(crc16_x25(frame)));
        at += 4;
    }
    Ok(Encoded {
        len: at,
        type1: b.type1,
        payload: payload.len(),
        blocks: blocks.count,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn block_sizes_follow_the_rule() {
        for bytes in 0..=PAYLOAD_MAX {
            let b = Blocks::for_payload(bytes);
            let sizes: usize = (0..b.count).map(|i| b.size(i)).sum();
            assert_eq!(sizes, bytes);
            for i in 0..b.count {
                assert!(b.size(i) <= BLOCK_MAX && b.size(i) >= 1);
                // Nearly equal, larger first.
                assert!(b.size(0) - b.size(i) <= 1);
                if i > 0 {
                    assert!(b.size(i) <= b.size(i - 1));
                }
            }
            if bytes > 0 {
                assert_eq!(b.count, bytes.div_ceil(BLOCK_MAX));
            }
        }
        assert_eq!(packet_len(PAYLOAD_MAX, true), OUT_MAX);
    }
}
