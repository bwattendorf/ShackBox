//! The DSC 10-unit character (ITU-R M.493-8 Annex 1 § 1.3, Table 1).
//!
//! Each character is 10 bits: 7 information bits (I-bits) then 3 check bits
//! (C-bits). The information bits carry a number 0..=127 and are sent lower
//! order bit first. The check bits are the count of "B" elements (B = 0) in
//! the 7 information bits, as a 3-bit binary number sent most significant
//! bit first. A reception where the check count does not match the
//! information bits is a mutilated character.
//!
//! Elements: B is the higher of the two FSK tones and stands for binary 0;
//! Y is the lower tone and stands for binary 1 (§ 1.4). This module works
//! in binary logic (0/1); the demodulator maps tones to 0/1.

/// Information bits in a character.
pub const INFO_BITS: usize = 7;
/// Check bits in a character.
pub const CHECK_BITS: usize = 3;
/// Bits in a character.
pub const SYMBOL_BITS: usize = INFO_BITS + CHECK_BITS;

/// The number of B (binary-0) elements among the 7 information bits of
/// `value` (0..=127): the value the 3 check bits carry.
pub fn check_count(value: u8) -> u8 {
    INFO_BITS as u8 - (value & 0x7F).count_ones() as u8
}

/// The 10 binary elements of `value`, first sent first: the 7 information
/// bits lowest first, then the 3 check bits highest first (0 = B, 1 = Y).
pub fn encode(value: u8) -> [u8; SYMBOL_BITS] {
    let v = value & 0x7F;
    let c = check_count(value);
    let mut out = [0u8; SYMBOL_BITS];
    for (i, b) in out.iter_mut().take(INFO_BITS).enumerate() {
        *b = (v >> i) & 1;
    }
    for (i, b) in out.iter_mut().skip(INFO_BITS).enumerate() {
        // c0 is MSB first: bit 2, then 1, then 0.
        *b = (c >> (CHECK_BITS - 1 - i)) & 1;
    }
    out
}

/// Read a character from its 10 binary elements (0/1, first first). `Some`
/// with the 0..=127 value if the check bits match, `None` if mutilated.
pub fn decode(bits: &[u8; SYMBOL_BITS]) -> Option<u8> {
    let mut value = 0u8;
    for (i, &b) in bits.iter().take(INFO_BITS).enumerate() {
        value |= (b & 1) << i;
    }
    let mut got = 0u8;
    for (i, &b) in bits.iter().skip(INFO_BITS).enumerate() {
        got |= (b & 1) << (CHECK_BITS - 1 - i);
    }
    if got == check_count(value) {
        Some(value)
    } else {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn check_count_is_the_number_of_zero_bits() {
        assert_eq!(check_count(0b000_0000), 7); // all B
        assert_eq!(check_count(0b111_1111), 0); // all Y
        assert_eq!(check_count(0b000_0001), 6);
        assert_eq!(check_count(125), 7 - (125u8.count_ones() as u8));
    }

    #[test]
    fn encode_order_is_info_lsb_then_check_msb() {
        // value 1 = 0b0000001: info LSB-first 1,0,0,0,0,0,0; six B so
        // check = 6 = 0b110, MSB first 1,1,0.
        assert_eq!(encode(1), [1, 0, 0, 0, 0, 0, 0, 1, 1, 0]);
        // value 0: info all 0, seven B, check 7 = 0b111.
        assert_eq!(encode(0), [0, 0, 0, 0, 0, 0, 0, 1, 1, 1]);
        // value 127: info all 1, zero B, check 0.
        assert_eq!(encode(127), [1, 1, 1, 1, 1, 1, 1, 0, 0, 0]);
    }

    #[test]
    fn every_value_round_trips() {
        for v in 0u8..=127 {
            assert_eq!(decode(&encode(v)), Some(v), "{v}");
        }
    }

    #[test]
    fn a_flipped_information_bit_is_caught() {
        // Flipping one information bit changes the zero-count by one, so
        // the stored check no longer matches: every single-bit error in
        // the information field is detected.
        for v in 0u8..=127 {
            let good = encode(v);
            for i in 0..INFO_BITS {
                let mut b = good;
                b[i] ^= 1;
                assert_eq!(decode(&b), None, "value {v} bit {i}");
            }
        }
    }

    #[test]
    fn a_flipped_check_bit_is_caught() {
        for v in 0u8..=127 {
            let good = encode(v);
            for i in INFO_BITS..SYMBOL_BITS {
                let mut b = good;
                b[i] ^= 1;
                assert_eq!(decode(&b), None, "value {v} check {i}");
            }
        }
    }
}
