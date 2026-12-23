//! Learned state kept by the caller (on the radio: a file on the SD card).
//!
//! What is learned is two generator states, the seeds. They are written
//! into a caller's buffer of [`SEEDS_BYTES`] bytes:
//!
//! | Bytes | What |
//! |---|---|
//! | 0..4 | `VSD1` |
//! | 4..6 | [`FORMAT_GENERATION`], little-endian |
//! | 6..8 | zero |
//! | 8..12 | table seed state, little-endian |
//! | 12..16 | whitening seed state, little-endian |
//! | 16..18 | checksum of bytes 0..16 (the frame checksum), big-endian |
//!
//! Loading refuses a buffer that is short, damaged, from another format
//! generation, or holds states that cannot be seeded states.

use crate::crc::crc16;
use crate::format::{FORMAT_GENERATION, SEEDED_LOW_BYTE};

/// Bytes of saved seeds.
pub const SEEDS_BYTES: usize = 18;
const MAGIC: [u8; 4] = *b"VSD1";

/// Write the seeds into `out`. Returns the bytes written, or 0 if `out` is
/// too short.
pub fn save_seeds(table: u32, white: u32, out: &mut [u8]) -> usize {
    let Some(o) = out.get_mut(..SEEDS_BYTES) else {
        return 0;
    };
    o[..4].copy_from_slice(&MAGIC);
    o[4..6].copy_from_slice(&FORMAT_GENERATION.to_le_bytes());
    o[6..8].fill(0);
    o[8..12].copy_from_slice(&table.to_le_bytes());
    o[12..16].copy_from_slice(&white.to_le_bytes());
    let c = crc16(&o[..16]);
    o[16..18].copy_from_slice(&c.to_be_bytes());
    SEEDS_BYTES
}

/// Read seeds written by [`save_seeds`]: (table, whitening).
pub fn load_seeds(buf: &[u8]) -> Option<(u32, u32)> {
    let b = buf.get(..SEEDS_BYTES)?;
    if b[..4] != MAGIC || crc16(&b[..16]).to_be_bytes() != [b[16], b[17]] {
        return None;
    }
    if u16::from_le_bytes([b[4], b[5]]) != FORMAT_GENERATION || b[6] != 0 || b[7] != 0 {
        return None;
    }
    let table = u32::from_le_bytes([b[8], b[9], b[10], b[11]]);
    let white = u32::from_le_bytes([b[12], b[13], b[14], b[15]]);
    let ok = |s: u32| s >> 24 == 0 && s & 0xFF == SEEDED_LOW_BYTE;
    (ok(table) && ok(white)).then_some((table, white))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn seeds_come_back_and_damage_is_refused() {
        let mut b = [0u8; SEEDS_BYTES + 3];
        assert_eq!(
            save_seeds(0xC0_4586, 0x00_7286, &mut b[..SEEDS_BYTES - 1]),
            0
        );
        assert_eq!(save_seeds(0xC0_4586, 0x00_7286, &mut b), SEEDS_BYTES);
        assert_eq!(load_seeds(&b), Some((0xC0_4586, 0x00_7286)));
        assert_eq!(load_seeds(&b[..SEEDS_BYTES - 1]), None);
        for i in 0..SEEDS_BYTES {
            for bit in 0..8 {
                let mut d = b;
                d[i] ^= 1 << bit;
                assert_eq!(load_seeds(&d), None, "byte {i} bit {bit}");
            }
        }
        // Another format generation is refused even with a good checksum.
        let mut d = b;
        d[4] ^= 1;
        let c = crc16(&d[..16]).to_be_bytes();
        d[16..18].copy_from_slice(&c);
        assert_eq!(load_seeds(&d), None);
        // States that no seeding gives are refused.
        save_seeds(0x12_3456, 0x00_7286, &mut b);
        assert_eq!(load_seeds(&b), None);
    }
}
