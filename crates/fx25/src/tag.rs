//! FX.25 correlation tags and the codes they name.
//!
//! The FX.25 specification (Stensat Group, draft 0.01.06, 2006) makes each
//! tag from a Gold code: two 6-bit LFSR sequences with the polynomials
//! x^6 + x^5 and x^6 + x^5 + x^3 + x^2, the first seeded 0x3F and the
//! second seeded with the tag number, XORed, 63 bits, with a zero bit put
//! in front to make 64. The register form is not spelt out there; the one
//! below (Fibonacci, output and shift from the top bit, a new bit in at
//! the bottom; the first sequence bit becomes value bit 1, the leading zero
//! is bit 0) is the one that reproduces every tag value printed in the
//! specification's table, which the tests check against the typed values.
//! On air the 64-bit value is sent low byte first, each byte LSB first.

/// One FX.25 code: tag number, tag value, block length and data bytes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Code {
    pub tag: u8,
    pub value: u64,
    /// Codeblock length, data plus check bytes.
    pub n: u8,
    /// Data bytes.
    pub k: u8,
}

impl Code {
    pub fn check_bytes(&self) -> usize {
        (self.n - self.k) as usize
    }
}

/// The tag value for tag number `index` (0..=63) by the specification's
/// Gold-code rule.
pub const fn gold_tag(index: u8) -> u64 {
    let mut a: u8 = 0x3F;
    let mut b: u8 = index & 0x3F;
    let mut v: u64 = 0;
    let mut i = 0;
    while i < 63 {
        let bit = ((a >> 5) ^ (b >> 5)) & 1;
        v |= (bit as u64) << (i + 1);
        // x^6 + x^5: feedback from bits 5 and 4.
        let fa = ((a >> 5) ^ (a >> 4)) & 1;
        // x^6 + x^5 + x^3 + x^2: feedback from bits 5, 4, 2 and 1.
        let fb = ((b >> 5) ^ (b >> 4) ^ (b >> 2) ^ (b >> 1)) & 1;
        a = ((a << 1) | fa) & 0x3F;
        b = ((b << 1) | fb) & 0x3F;
        i += 1;
    }
    v
}

const fn code(tag: u8, n: u8, k: u8) -> Code {
    Code {
        tag,
        value: gold_tag(tag),
        n,
        k,
    }
}

/// The codes defined by the specification, tags 0x01..=0x0B (0x00 and
/// 0x0C.. are reserved or undefined there).
pub const CODES: [Code; 11] = [
    code(0x01, 255, 239),
    code(0x02, 144, 128),
    code(0x03, 80, 64),
    code(0x04, 48, 32),
    code(0x05, 255, 223),
    code(0x06, 160, 128),
    code(0x07, 96, 64),
    code(0x08, 64, 32),
    code(0x09, 255, 191),
    code(0x0A, 192, 128),
    code(0x0B, 128, 64),
];

/// The code for a tag number.
pub fn by_tag(tag: u8) -> Option<&'static Code> {
    CODES.iter().find(|c| c.tag == tag)
}

/// The closest defined tag to the 64 bits `reg`, if within `max_errors`
/// differing bits.
pub fn match_tag(reg: u64, max_errors: u32) -> Option<(&'static Code, u32)> {
    let mut best: Option<(&'static Code, u32)> = None;
    for c in CODES.iter() {
        let d = (reg ^ c.value).count_ones();
        if d <= max_errors && best.is_none_or(|(_, bd)| d < bd) {
            best = Some((c, d));
        }
    }
    best
}

/// The smallest code with exactly `check` check bytes (16, 32 or 64) that
/// holds `bytes` data bytes.
pub fn smallest(bytes: usize, check: usize) -> Option<&'static Code> {
    CODES
        .iter()
        .filter(|c| c.check_bytes() == check && c.k as usize >= bytes)
        .min_by_key(|c| c.n)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Tag values as printed in the specification's Table 1 (typed from
    /// it; see docs/PROVENANCE.md), 0x00 to 0x0F.
    const PRINTED: [u64; 16] = [
        0x566E_D271_7946_107E,
        0xB74D_B7DF_8A53_2F3E,
        0x26FF_60A6_00CC_8FDE,
        0xC7DC_0508_F3D9_B09E,
        0x8F05_6EB4_3696_60EE,
        0x6E26_0B1A_C583_5FAE,
        0xFF94_DC63_4F1C_FF4E,
        0x1EB7_B9CD_BC09_C00E,
        0xDBF8_69BD_2DBB_1776,
        0x3ADB_0C13_DEAE_2836,
        0xAB69_DB6A_5431_88D6,
        0x4A4A_BEC4_A724_B796,
        0x0293_D578_626B_67E6,
        0xE3B0_B0D6_917E_58A6,
        0x7202_67AF_1BE1_F846,
        0x9321_0201_E8F4_C706,
    ];

    #[test]
    fn gold_rule_reproduces_the_printed_tags() {
        for (i, &v) in PRINTED.iter().enumerate() {
            assert_eq!(gold_tag(i as u8), v, "tag {i:#04x}");
        }
    }

    #[test]
    fn spec_byte_order_example() {
        // The specification's example: Tag_01 goes out as 3E 2F 53 8A DF
        // B7 4D B7.
        assert_eq!(
            CODES[0].value.to_le_bytes(),
            [0x3E, 0x2F, 0x53, 0x8A, 0xDF, 0xB7, 0x4D, 0xB7]
        );
    }

    #[test]
    fn codes_are_shortened_parents() {
        for c in CODES.iter() {
            assert!(matches!(c.check_bytes(), 16 | 32 | 64));
            assert!(c.n as usize <= 255 && c.k < c.n);
        }
    }

    #[test]
    fn tags_are_far_apart() {
        // Gold codes: every pair differs in many bits, so a small error
        // threshold can never pick the wrong one.
        let mut min = 64;
        for (i, a) in CODES.iter().enumerate() {
            for b in &CODES[i + 1..] {
                min = min.min((a.value ^ b.value).count_ones());
            }
        }
        assert!(
            min > 2 * crate::rx::DEFAULT_TAG_ERRORS,
            "min distance {min}"
        );
    }

    #[test]
    fn match_finds_with_errors_and_not_beyond() {
        let c = CODES[4];
        let mut r = c.value;
        for i in 0..8 {
            r ^= 1 << (i * 7);
            assert_eq!(match_tag(r, 8).map(|(c, d)| (c.tag, d)), Some((5, i + 1)));
        }
        r ^= 1 << 63;
        assert_eq!(match_tag(r, 8), None);
    }

    #[test]
    fn smallest_picks_by_size() {
        assert_eq!(smallest(1, 16).map(|c| c.tag), Some(4));
        assert_eq!(smallest(33, 16).map(|c| c.tag), Some(3));
        assert_eq!(smallest(239, 16).map(|c| c.tag), Some(1));
        assert_eq!(smallest(240, 16), None);
        assert_eq!(smallest(100, 32).map(|c| c.tag), Some(6));
        assert_eq!(smallest(129, 64).map(|c| c.tag), Some(9));
        assert_eq!(smallest(10, 8), None);
    }
}
