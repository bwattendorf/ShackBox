//! CRC-8 over the 72-bit message, giving the 80 information bits.
//!
//! The MSK144 paper says an 8-bit CRC is computed from the message but does
//! not give the polynomial (it is in WSJT-X, which was not read). So the
//! polynomial here is OUR OWN choice: CRC-8/SMBUS (polynomial 0x07,
//! initial value 0x00, no reflection, no final XOR), a common 8-bit CRC.
//! The crate's own encoder and decoder use it consistently; it is not
//! claimed to match WSJT-X (see `docs/PROVENANCE.md`).

use crate::{CRC_BITS, INFO_BITS, MSG_BITS};

/// Polynomial x^8 + x^2 + x + 1 (CRC-8/SMBUS).
const POLY: u8 = 0x07;

/// CRC-8 of the 72 message bits (bits are 0/1, most significant first).
pub fn crc8(msg: &[u8; MSG_BITS]) -> u8 {
    let mut rem: u8 = 0;
    for &bit in msg.iter() {
        let top = (rem >> 7) & 1;
        rem <<= 1;
        if (top ^ (bit & 1)) != 0 {
            rem ^= POLY;
        }
    }
    rem
}

/// Append the CRC to the message, giving the 80 information bits
/// (message bits 0..72, then the CRC byte most significant bit first).
pub fn append(msg: &[u8; MSG_BITS]) -> [u8; INFO_BITS] {
    let c = crc8(msg);
    let mut info = [0u8; INFO_BITS];
    for (o, &b) in info.iter_mut().zip(msg.iter()) {
        *o = b & 1;
    }
    for (i, slot) in info.iter_mut().skip(MSG_BITS).enumerate() {
        *slot = (c >> (CRC_BITS - 1 - i)) & 1;
    }
    info
}

/// Check the CRC carried in the 80 information bits. Returns the 72 message
/// bits when the CRC matches, else `None`.
pub fn check(info: &[u8; INFO_BITS]) -> Option<[u8; MSG_BITS]> {
    let mut msg = [0u8; MSG_BITS];
    for (o, &b) in msg.iter_mut().zip(info.iter()) {
        *o = b & 1;
    }
    let want = crc8(&msg);
    let mut got: u8 = 0;
    for (i, &b) in info.iter().skip(MSG_BITS).enumerate() {
        got |= (b & 1) << (CRC_BITS - 1 - i);
    }
    if got == want {
        Some(msg)
    } else {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn append_then_check_round_trips() {
        let mut msg = [0u8; MSG_BITS];
        for (i, b) in msg.iter_mut().enumerate() {
            *b = ((i * 5 + 1) % 2) as u8;
        }
        let info = append(&msg);
        assert_eq!(check(&info), Some(msg));
    }

    #[test]
    fn a_flipped_bit_fails_the_crc() {
        let mut msg = [0u8; MSG_BITS];
        for (i, b) in msg.iter_mut().enumerate() {
            *b = ((i * 3) % 2) as u8;
        }
        let mut info = append(&msg);
        info[10] ^= 1;
        assert_eq!(check(&info), None);
    }

    #[test]
    fn crc_is_eight_bits() {
        let msg = [1u8; MSG_BITS];
        let _ = crc8(&msg); // u8 by construction
    }
}
