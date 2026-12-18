//! The TSBK's CRC-16: generator x^16 + x^12 + x^5 + 1 over the first 80
//! bits, remainder complemented (start 0, final XOR 0xFFFF, bits MSB
//! first), sent in the last two bytes, high byte first.

/// CRC over `data`.
pub fn crc16(data: &[u8]) -> u16 {
    let mut crc: u16 = 0;
    for &b in data {
        crc ^= u16::from(b) << 8;
        for _ in 0..8 {
            crc = if crc & 0x8000 != 0 {
                (crc << 1) ^ 0x1021
            } else {
                crc << 1
            };
        }
    }
    crc ^ 0xFFFF
}

/// True when the 12-byte block's CRC is right.
pub fn tsbk_ok(b: &[u8; 12]) -> bool {
    let want = u16::from(b[10]) << 8 | u16::from(b[11]);
    crc16(&b[..10]) == want
}

#[cfg(test)]
mod tests {
    #[test]
    fn check_value() {
        // CRC-16 with this generator, start 0 and output complemented has
        // the catalogue check value 0xCE3C for "123456789".
        assert_eq!(super::crc16(b"123456789"), 0xCE3C);
    }
}
