//! Message <-> code symbols: the 77-bit payload plus a 12-bit CRC, packed
//! into the 15 message symbols of the [`crate::rs`] code.
//!
//! Q65 carries the same 77-bit payload as FT4/FT8/FST4 and appends a 12-bit
//! CRC so a wrong decode is caught. The payload layout is reused from
//! [`ft8::message`]; the CRC polynomial and the bit packing here are **our
//! own** (Q65's exact CRC placement is not published), used consistently by
//! the encoder and decoder.

use crate::rs;
use crate::MESSAGE_SYMBOLS;

/// Payload bits carried (shared 77-bit message).
pub const PAYLOAD_BITS: usize = 77;
/// CRC bits appended.
pub const CRC_BITS: usize = 12;
/// A standard CRC-12 polynomial, x^12 + x^11 + x^3 + x^2 + x + 1.
const CRC_POLY: u16 = 0x80F;

/// Bit `i` (MSB first) of a byte slice.
fn bit(bytes: &[u8], i: usize) -> u8 {
    (bytes[i / 8] >> (7 - (i % 8))) & 1
}

/// The 12-bit CRC over the first [`PAYLOAD_BITS`] bits of `payload`.
pub fn crc12(payload: &[u8; 10]) -> u16 {
    let mut rem: u16 = 0;
    for i in 0..PAYLOAD_BITS {
        let msb = (rem >> 11) & 1;
        rem = ((rem << 1) | bit(payload, i) as u16) & 0x0FFF;
        if msb != 0 {
            rem ^= CRC_POLY;
        }
    }
    // flush 12 zero bits
    for _ in 0..CRC_BITS {
        let msb = (rem >> 11) & 1;
        rem = (rem << 1) & 0x0FFF;
        if msb != 0 {
            rem ^= CRC_POLY;
        }
    }
    rem & 0x0FFF
}

/// The 15 six-bit message symbols for a payload: 77 payload bits, 12 CRC
/// bits, one zero pad bit, read most-significant bit first.
pub fn message_symbols(payload: &[u8; 10]) -> [u8; MESSAGE_SYMBOLS] {
    let crc = crc12(payload);
    let mut sym = [0u8; MESSAGE_SYMBOLS];
    for (s, sv) in sym.iter_mut().enumerate() {
        let mut v = 0u8;
        for b in 0..6 {
            let idx = s * 6 + b;
            let bitval = if idx < PAYLOAD_BITS {
                bit(payload, idx)
            } else if idx < PAYLOAD_BITS + CRC_BITS {
                ((crc >> (CRC_BITS - 1 - (idx - PAYLOAD_BITS))) & 1) as u8
            } else {
                0
            };
            v = (v << 1) | bitval;
        }
        *sv = v;
    }
    sym
}

/// The 63 data symbols for a payload (CRC, pack, Reed-Solomon encode).
pub fn encode_payload(payload: &[u8; 10]) -> [u8; crate::DATA_SYMBOLS] {
    rs::encode(&message_symbols(payload))
}

/// The payload carried by 15 message symbols, or `None` if the CRC fails.
pub fn payload_from_symbols(sym: &[u8; MESSAGE_SYMBOLS]) -> Option<[u8; 10]> {
    let total = PAYLOAD_BITS + CRC_BITS;
    let mut payload = [0u8; 10];
    let mut crc = 0u16;
    for (s, &sv) in sym.iter().enumerate() {
        for b in 0..6 {
            let idx = s * 6 + b;
            let bitval = (sv >> (5 - b)) & 1;
            if idx < PAYLOAD_BITS {
                payload[idx / 8] |= bitval << (7 - (idx % 8));
            } else if idx < total {
                crc = (crc << 1) | bitval as u16;
            }
            // idx >= total: the pad bit, ignored
        }
    }
    if crc12(&payload) == crc {
        Some(payload)
    } else {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Lcg(u64);
    impl Lcg {
        fn below(&mut self, n: u32) -> u32 {
            self.0 = self
                .0
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            ((self.0 >> 33) as u32) % n
        }
    }

    fn random_payload(g: &mut Lcg) -> [u8; 10] {
        let mut p = [0u8; 10];
        for v in p.iter_mut() {
            *v = g.below(256) as u8;
        }
        p[9] &= 0xF8; // only the top 5 bits of byte 9 are payload (77 bits)
        p
    }

    #[test]
    fn round_trips_through_symbols_and_rs() {
        let mut g = Lcg(7);
        for _ in 0..500 {
            let p = random_payload(&mut g);
            let data = encode_payload(&p);
            let m = rs::message_of(&data);
            assert_eq!(payload_from_symbols(&m), Some(p));
        }
    }

    #[test]
    fn a_flipped_bit_fails_the_crc() {
        let mut g = Lcg(9);
        let total = PAYLOAD_BITS + CRC_BITS;
        let mut caught = 0;
        for _ in 0..500 {
            let p = random_payload(&mut g);
            let mut m = message_symbols(&p);
            // flip one bit inside the payload+CRC region (not the pad bit)
            let idx = g.below(total as u32) as usize;
            m[idx / 6] ^= 1 << (5 - (idx % 6));
            if payload_from_symbols(&m).map(|q| q != p).unwrap_or(true) {
                caught += 1;
            }
        }
        // a 12-bit CRC misses about 1 in 4096; essentially all are caught
        assert!(caught >= 499, "caught {caught}/500");
    }

    #[test]
    fn crc_is_deterministic_and_12_bit() {
        let p = [
            0xAA,
            0x55,
            0x12,
            0x34,
            0x56,
            0x78,
            0x9A,
            0xBC,
            0xDE,
            0xF0 & 0xF8,
        ];
        let c = crc12(&p);
        assert_eq!(c, crc12(&p));
        assert!(c < 4096);
    }
}
