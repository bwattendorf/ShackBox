//! The 16-bit CRC B2F puts in front of each compressed message: CRC-CCITT,
//! polynomial 0x1021, register starting at zero, no reflection and no final
//! XOR (the "XMODEM" variant), over the 4-byte length and the LZHUF data.
//! Computed bit by bit here; check value 0x31C3 for "123456789".

/// Running CRC.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Crc16(pub u16);

impl Crc16 {
    pub const fn new() -> Crc16 {
        Crc16(0)
    }

    pub fn update(&mut self, data: &[u8]) {
        let mut c = self.0;
        for &b in data {
            c ^= (b as u16) << 8;
            for _ in 0..8 {
                c = if c & 0x8000 != 0 {
                    (c << 1) ^ 0x1021
                } else {
                    c << 1
                };
            }
        }
        self.0 = c;
    }

    pub fn value(&self) -> u16 {
        self.0
    }
}

/// CRC of a whole buffer.
pub fn crc16(data: &[u8]) -> u16 {
    let mut c = Crc16::new();
    c.update(data);
    c.value()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn check_value() {
        assert_eq!(crc16(b"123456789"), 0x31C3);
        assert_eq!(crc16(b""), 0);
    }

    #[test]
    fn split_updates_match_one_update() {
        let data: Vec<u8> = (0..300u32).map(|i| (i * 37 + 11) as u8).collect();
        for cut in [0, 1, 7, 150, 299, 300] {
            let mut c = Crc16::new();
            c.update(&data[..cut]);
            c.update(&data[cut..]);
            assert_eq!(c.value(), crc16(&data));
        }
    }
}

/// CRC-32 (IEEE 802.3: reflected polynomial 0xEDB88320, start and final
/// XOR 0xFFFFFFFF; check value 0xCBF43926 for "123456789"), used by the
/// card mailbox's index file. Bit by bit, no table.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Crc32(u32);

impl Default for Crc32 {
    fn default() -> Self {
        Crc32::new()
    }
}

impl Crc32 {
    pub const fn new() -> Crc32 {
        Crc32(0xFFFF_FFFF)
    }

    pub fn update(&mut self, data: &[u8]) {
        let mut c = self.0;
        for &b in data {
            c ^= b as u32;
            for _ in 0..8 {
                c = if c & 1 != 0 {
                    (c >> 1) ^ 0xEDB8_8320
                } else {
                    c >> 1
                };
            }
        }
        self.0 = c;
    }

    pub fn value(&self) -> u32 {
        !self.0
    }
}

#[cfg(test)]
mod crc32_tests {
    use super::Crc32;

    #[test]
    fn check_value() {
        let mut c = Crc32::new();
        c.update(b"1234");
        c.update(b"56789");
        assert_eq!(c.value(), 0xCBF4_3926);
        assert_eq!(Crc32::new().value(), 0);
    }
}
