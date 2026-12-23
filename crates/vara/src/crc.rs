//! The frame checksum, CRC-16/GENIBUS (see [`crate::format`]).

use crate::format::{CRC_INIT, CRC_POLY, CRC_XOROUT};

const fn table() -> [u16; 256] {
    let mut t = [0u16; 256];
    let mut i = 0;
    while i < 256 {
        let mut c = (i as u16) << 8;
        let mut b = 0;
        while b < 8 {
            c = if c & 0x8000 != 0 {
                (c << 1) ^ CRC_POLY
            } else {
                c << 1
            };
            b += 1;
        }
        t[i] = c;
        i += 1;
    }
    t
}

static TABLE: [u16; 256] = table();

/// The register after `data`, from `start`, before the final XOR.
#[inline]
pub fn update(start: u16, data: &[u8]) -> u16 {
    data.iter().fold(start, |c, &b| {
        (c << 8) ^ TABLE[((c >> 8) as u8 ^ b) as usize]
    })
}

/// CRC-16/GENIBUS of `data`.
pub fn crc16(data: &[u8]) -> u16 {
    update(CRC_INIT, data) ^ CRC_XOROUT
}

/// True if the last two bytes of `frame` are the checksum of the rest.
pub fn frame_ok(frame: &[u8]) -> bool {
    match frame.len().checked_sub(2) {
        Some(n) if n > 0 => crc16(&frame[..n]) == u16::from_be_bytes([frame[n], frame[n + 1]]),
        _ => false,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn genibus_check_value() {
        // The catalogue check value of CRC-16/GENIBUS.
        assert_eq!(crc16(b"123456789"), 0xD64E);
    }

    #[test]
    fn frames_check_and_a_flipped_bit_fails() {
        let mut f = [0x41u8, 0x42, 0x43, 0x14, 0, 0, 0];
        let c = crc16(&f[..5]).to_be_bytes();
        f[5] = c[0];
        f[6] = c[1];
        assert!(frame_ok(&f));
        for i in 0..f.len() * 8 {
            let mut g = f;
            g[i / 8] ^= 1 << (i % 8);
            assert!(!frame_ok(&g), "bit {i}");
        }
        assert!(!frame_ok(&f[..2]));
    }
}
