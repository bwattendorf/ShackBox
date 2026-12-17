//! The (7,4) Hamming code that protects IL2P's optional trailing CRC.
//!
//! From the specification's parity rules: parity bit 0 = d0 ^ d2 ^ d3,
//! bit 1 = d0 ^ d1 ^ d3, bit 2 = d0 ^ d1 ^ d2; the codeword is the 4 data
//! bits in the low nibble and the 3 parity bits above them, bit 7 zero.
//! The tables are built from those rules (the tests check them against the
//! encode table and the decode example printed in the specification).

const fn enc(d: u8) -> u8 {
    let (b0, b1, b2, b3) = (d & 1, (d >> 1) & 1, (d >> 2) & 1, (d >> 3) & 1);
    let p0 = b0 ^ b2 ^ b3;
    let p1 = b0 ^ b1 ^ b3;
    let p2 = b0 ^ b1 ^ b2;
    (d & 0xF) | (p0 << 4) | (p1 << 5) | (p2 << 6)
}

const fn build_decode() -> [u8; 128] {
    let mut t = [0u8; 128];
    let mut w = 0;
    while w < 128 {
        // The codeword nearest to w (the code is perfect: always one at
        // distance 0 or 1).
        let mut best = 0u8;
        let mut best_d = 8u32;
        let mut d = 0u8;
        while d < 16 {
            let dist = ((w as u8) ^ enc(d)).count_ones();
            if dist < best_d {
                best_d = dist;
                best = d;
            }
            d += 1;
        }
        t[w] = best;
        w += 1;
    }
    t
}

static DECODE: [u8; 128] = build_decode();

/// The 7-bit codeword for the low 4 bits of `d`.
pub fn encode(d: u8) -> u8 {
    enc(d & 0xF)
}

/// The 4 data bits of a received byte (bit 7 ignored), one bit error
/// corrected.
pub fn decode(w: u8) -> u8 {
    DECODE[(w & 0x7F) as usize]
}

/// The four bytes sent after the packet for a 16-bit CRC, high nibble
/// first.
pub fn encode_crc(crc: u16) -> [u8; 4] {
    [
        encode((crc >> 12) as u8),
        encode((crc >> 8) as u8),
        encode((crc >> 4) as u8),
        encode(crc as u8),
    ]
}

/// The CRC from the four received bytes.
pub fn decode_crc(b: &[u8; 4]) -> u16 {
    ((decode(b[0]) as u16) << 12)
        | ((decode(b[1]) as u16) << 8)
        | ((decode(b[2]) as u16) << 4)
        | decode(b[3]) as u16
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn matches_the_printed_encode_table() {
        // As printed in the specification (typed from it).
        let printed = [
            0x00, 0x71, 0x62, 0x13, 0x54, 0x25, 0x36, 0x47, 0x38, 0x49, 0x5a, 0x2b, 0x6c, 0x1d,
            0x0e, 0x7f,
        ];
        for d in 0..16u8 {
            assert_eq!(encode(d), printed[d as usize]);
        }
        // The decode example: 0x06 decodes as 0xE.
        assert_eq!(decode(0x06), 0xE);
    }

    #[test]
    fn corrects_any_single_bit() {
        for d in 0..16u8 {
            let c = encode(d);
            assert_eq!(decode(c), d);
            for i in 0..7 {
                assert_eq!(decode(c ^ (1 << i)), d);
            }
            assert_eq!(decode(c | 0x80), d, "bit 7 is padding");
        }
    }

    #[test]
    fn crc_round_trip() {
        for crc in [0u16, 0xFFFF, 0x1234, 0xBEEF, 0x8001] {
            let mut b = encode_crc(crc);
            assert_eq!(decode_crc(&b), crc);
            for (i, byte) in b.iter_mut().enumerate() {
                *byte ^= 1 << (i + 1);
            }
            assert_eq!(decode_crc(&b), crc);
        }
    }
}
