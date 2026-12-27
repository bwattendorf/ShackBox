//! The CSBK CRC (ETSI TS 102 361-1, B.3.11).
//!
//! A CSBK is 96 bits: 80 information bits then a 16-bit CRC. The CRC is
//! CRC-CCITT (generator x^16 + x^12 + x^5 + 1, i.e. 0x1021) computed over the
//! 80 information bits with an initial value of 0, and the stored CRC is the
//! computed value XORed with a data-type mask.
//!
//! The mask: the standard's Table B.21 lists a per-data-type mask. Public
//! write-ups disagree on the exact value for a CSBK (0xA5A5 vs 0x5A5A), and
//! the difference is only reproducible against a real burst. Both are offered
//! here; the follower checks against [`MASK_CSBK`] by default and the firmware
//! can switch to [`MASK_CSBK_ALT`] once a radio capture settles which is
//! right. Our own tests use whichever [`check`] uses, so they pass either way.
//! This is flagged in `docs/cloud/rc1-19-trunking.md` as a radio check.

/// CRC-CCITT mask for a CSBK as most public descriptions give it.
pub const MASK_CSBK: u16 = 0xA5A5;
/// The alternative mask reported by at least one decoder validated on real
/// bursts (see the module note).
pub const MASK_CSBK_ALT: u16 = 0x5A5A;

/// CRC-CCITT (0x1021), initial value 0, over the first `nbits` bits of `data`
/// (bit 0 = MSB of `data[0]`, the first on the air). The 16-bit remainder is
/// returned, most-significant bit first in the usual 16-bit integer.
pub fn ccitt(data: &[u8], nbits: usize) -> u16 {
    let mut crc: u16 = 0x0000;
    for i in 0..nbits {
        let byte = data.get(i >> 3).copied().unwrap_or(0);
        let bit = (byte >> (7 - (i & 7))) & 1;
        let top = (crc >> 15) & 1;
        crc <<= 1;
        if (top ^ u16::from(bit)) != 0 {
            crc ^= 0x1021;
        }
    }
    crc
}

/// The 16-bit CRC stored in a 96-bit (12-byte) CSBK: bits 80..95, i.e. the
/// last two bytes, MSB first.
pub fn stored(csbk: &[u8]) -> u16 {
    let hi = csbk.get(10).copied().unwrap_or(0);
    let lo = csbk.get(11).copied().unwrap_or(0);
    (u16::from(hi) << 8) | u16::from(lo)
}

/// True if a 12-byte CSBK's stored CRC matches the CRC computed over its 80
/// information bits with `mask` applied.
pub fn check_with(csbk: &[u8], mask: u16) -> bool {
    ccitt(csbk, 80) ^ mask == stored(csbk)
}

/// True if a 12-byte CSBK's CRC checks with the default CSBK mask.
pub fn check(csbk: &[u8]) -> bool {
    check_with(csbk, MASK_CSBK)
}

/// Build the two CRC bytes for `info80` (a 12-byte buffer whose first 80 bits
/// are the information bits) with `mask`. Used by the tests' own encoder.
pub fn make(info80: &mut [u8; 12], mask: u16) {
    let crc = ccitt(info80, 80) ^ mask;
    info80[10] = (crc >> 8) as u8;
    info80[11] = (crc & 0xFF) as u8;
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trip_default_mask() {
        let mut b = [0u8; 12];
        b[0] = 0x31; // a CSBK header-ish byte
        b[1] = 0x00;
        b[2] = 0x12;
        b[9] = 0xAB;
        make(&mut b, MASK_CSBK);
        assert!(check(&b));
        // a flipped information bit fails
        b[2] ^= 0x01;
        assert!(!check(&b));
    }

    #[test]
    fn alt_mask_distinct() {
        let mut b = [0u8; 12];
        b[0] = 0x19;
        make(&mut b, MASK_CSBK_ALT);
        assert!(check_with(&b, MASK_CSBK_ALT));
        assert!(!check_with(&b, MASK_CSBK));
    }

    #[test]
    fn empty_crc_is_mask() {
        // CRC of 80 zero bits is 0, so stored = mask.
        let mut b = [0u8; 12];
        make(&mut b, MASK_CSBK);
        assert_eq!(stored(&b), MASK_CSBK);
    }
}
