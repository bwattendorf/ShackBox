//! The block check sequence: CRC-16 with the reflected CCITT polynomial
//! 0x8408 (x^16 + x^12 + x^5 + 1), start 0, no final XOR (the parameters
//! known as CRC-16/KERMIT), over the characters as sent, parity bits
//! included, from Mode to the ETX/ETB suffix. Sent low byte first.
//!
//! Confirmed on the Wikimedia Commons recording (see the crate docs and
//! `tests/real_audio.rs`): the received BCS bytes `F8 5B` equal this CRC
//! (0x5BF8) of its 46 characters.

/// CRC-16/KERMIT of `data`, continuing from `crc` (start with 0).
pub fn update(mut crc: u16, data: &[u8]) -> u16 {
    for &b in data {
        crc ^= b as u16;
        for _ in 0..8 {
            crc = if crc & 1 != 0 {
                (crc >> 1) ^ 0x8408
            } else {
                crc >> 1
            };
        }
    }
    crc
}

/// The BCS of a block's characters (Mode .. ETX/ETB, parity included).
pub fn bcs(data: &[u8]) -> u16 {
    update(0, data)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn check_value() {
        // The catalogue check value of CRC-16/KERMIT for "123456789".
        assert_eq!(bcs(b"123456789"), 0x2189);
    }

    #[test]
    fn appending_the_bcs_low_byte_first_leaves_zero() {
        let d = b"2.N123AB0H11\x02TEXT\x83";
        let c = bcs(d);
        assert_eq!(update(c, &c.to_le_bytes()), 0);
        assert_ne!(update(c, &c.to_be_bytes()), 0);
    }
}
