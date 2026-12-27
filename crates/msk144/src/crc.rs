//! CRC-13 over the 77-bit message, giving the 90 information bits.
//!
//! Polynomial 0x15D7, initial value 0, the message followed by six zero
//! bits (83 bits in all), sent most significant bit first. The fact comes
//! from JJ1BBY's published MSK144 receiver (MIT), which reports it as worked
//! out from received signals; see `docs/PROVENANCE.md`. The code is ours.

use crate::{CRC_BITS, INFO_BITS, MSG_BITS};

const POLY: u16 = 0x15D7;
/// Zero bits that follow the message in the CRC.
const PAD: usize = 6;
const MASK: u16 = (1 << CRC_BITS) - 1;

/// CRC-13 of the 77 message bits (bits are 0/1, most significant first).
pub fn crc13(msg: &[u8; MSG_BITS]) -> u16 {
    let mut rem = 0u16;
    for bit in msg.iter().copied().chain(core::iter::repeat_n(0, PAD)) {
        let top = (rem >> (CRC_BITS - 1)) as u8 & 1;
        rem = (rem << 1) & MASK;
        if top ^ (bit & 1) != 0 {
            rem ^= POLY;
        }
    }
    rem
}

/// The message bits followed by their CRC.
pub fn append(msg: &[u8; MSG_BITS]) -> [u8; INFO_BITS] {
    let c = crc13(msg);
    let mut info = [0u8; INFO_BITS];
    for (o, &b) in info.iter_mut().zip(msg.iter()) {
        *o = b & 1;
    }
    for (i, o) in info.iter_mut().skip(MSG_BITS).enumerate() {
        *o = (c >> (CRC_BITS - 1 - i)) as u8 & 1;
    }
    info
}

/// The 77 message bits when the CRC in the 90 information bits is right.
/// All zeros is refused: its CRC is zero too, so it says nothing.
pub fn check(info: &[u8; INFO_BITS]) -> Option<[u8; MSG_BITS]> {
    let mut msg = [0u8; MSG_BITS];
    for (o, &b) in msg.iter_mut().zip(info.iter()) {
        *o = b & 1;
    }
    let got = info
        .iter()
        .skip(MSG_BITS)
        .fold(0u16, |a, &b| (a << 1) | (b & 1) as u16);
    (got == crc13(&msg) && msg.iter().any(|&b| b != 0)).then_some(msg)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample() -> [u8; MSG_BITS] {
        core::array::from_fn(|i| ((i * i / 3 + i) % 2) as u8)
    }

    #[test]
    fn append_then_check_round_trips() {
        assert_eq!(check(&append(&sample())), Some(sample()));
    }

    #[test]
    fn every_single_and_double_bit_error_is_caught() {
        let good = append(&sample());
        for a in 0..INFO_BITS {
            for b in a..INFO_BITS {
                let mut bad = good;
                bad[a] ^= 1;
                if b != a {
                    bad[b] ^= 1;
                }
                assert_eq!(check(&bad), None, "bits {a}, {b}");
            }
        }
    }

    #[test]
    fn all_zeros_is_not_a_message() {
        assert_eq!(check(&[0; INFO_BITS]), None);
    }
}
