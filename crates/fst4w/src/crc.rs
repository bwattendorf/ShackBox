//! The 24-bit CRC FST4W appends to its 50 payload bits.
//!
//! The polynomial is the one the published FST4W description names,
//! `0x100065b` (degree 24: x^24 + x^10 + x^9 + x^6 + x^4 + x^3 + x + 1), with
//! an initial value of zero (see `docs/cloud/fst4w.md` for the source). A
//! polynomial and an initial value are a rule, not a table copied from any
//! code; this computes the CRC bit by bit, most significant first, over the
//! bits handed in.
//!
//! The bit order over which the CRC is taken (the 50 payload bits, most
//! significant first) is ShackBox's own convention, documented here, because
//! the whole frame is not bit-compatible with WSJT-X FST4W anyway (see
//! `crate::ldpc`).

/// CRC width.
pub const BITS: usize = 24;
/// The degree-24 polynomial's low 24 coefficients (the implicit x^24 is not
/// stored): from `0x100065b`.
const POLY: u32 = 0x00_065b;
const MASK: u32 = (1 << BITS) - 1;

/// The 24-bit CRC of `bits` (each 0 or 1), most significant bit first,
/// initial value zero. The result's bit 23 is the first CRC bit.
pub fn crc24(bits: &[u8]) -> u32 {
    let mut reg: u32 = 0;
    for &b in bits {
        let top = (reg >> (BITS - 1)) & 1;
        reg = ((reg << 1) & MASK) | (b as u32 & 1);
        if top == 1 {
            reg ^= POLY;
        }
    }
    reg & MASK
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn empty_is_zero() {
        assert_eq!(crc24(&[]), 0);
    }

    #[test]
    fn one_bit_shifts_in_without_xor() {
        // A single 1 bit: register holds 1, nothing shifted out of the top.
        assert_eq!(crc24(&[1]), 1);
        assert_eq!(crc24(&[0]), 0);
    }

    #[test]
    fn changing_any_bit_changes_the_crc() {
        let base: std::vec::Vec<u8> = (0..50).map(|i| ((i * 37 + 1) & 1) as u8).collect();
        let c0 = crc24(&base);
        for i in 0..50 {
            let mut b = base.clone();
            b[i] ^= 1;
            assert_ne!(crc24(&b), c0, "bit {i}");
        }
    }

    #[test]
    fn a_short_burst_is_caught() {
        // A CRC-24 catches every error burst of 24 or fewer bits.
        let base = std::vec![0u8; 50];
        let c0 = crc24(&base);
        for start in 0..27 {
            for len in 1..=24 {
                if start + len > 50 {
                    continue;
                }
                let mut b = base.clone();
                for j in 0..len {
                    b[start + j] ^= 1;
                }
                assert_ne!(crc24(&b), c0, "burst at {start} len {len}");
            }
        }
    }

    #[test]
    fn matches_a_reference_implementation() {
        fn reference(bits: &[u8]) -> u32 {
            let mut r = 0u32;
            for &bit in bits {
                let msb = (r >> 23) & 1;
                r = ((r << 1) & MASK) | (bit as u32 & 1);
                if msb == 1 {
                    r ^= POLY;
                }
            }
            r & MASK
        }
        let data: std::vec::Vec<u8> = (0..50).map(|i| ((i * i + 3 * i) % 2) as u8).collect();
        assert_eq!(crc24(&data), reference(&data));
    }
}
