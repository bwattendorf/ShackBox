//! Band names from frequency, the way ADIF names them.
//!
//! The names and edges are ADIF 3.1.8's Band Enumeration (section III.B.4,
//! https://adif.org/318/ADIF_318.htm, checked 2026-12-20; see
//! docs/PROVENANCE.md), both edges inclusive. Enumeration values are
//! case-insensitive in ADIF (III.A), so the upper-case names here are valid
//! as written. Only bands whose upper edge fits a `u32` of Hz are listed:
//! the spec's 6cm band and everything above it start beyond 4294.967295
//! MHz, which the log's frequency type cannot hold. A frequency outside
//! every band gets an empty name; logging still works.

/// (name, low Hz, high Hz), inclusive.
const BANDS: [(&str, u32, u32); 24] = [
    ("2190M", 135_700, 137_800),
    ("630M", 472_000, 479_000),
    ("560M", 501_000, 504_000),
    ("160M", 1_800_000, 2_000_000),
    ("80M", 3_500_000, 4_000_000),
    ("60M", 5_060_000, 5_450_000),
    ("40M", 7_000_000, 7_300_000),
    ("30M", 10_100_000, 10_150_000),
    ("20M", 14_000_000, 14_350_000),
    ("17M", 18_068_000, 18_168_000),
    ("15M", 21_000_000, 21_450_000),
    ("12M", 24_890_000, 24_990_000),
    ("10M", 28_000_000, 29_700_000),
    ("8M", 40_000_000, 45_000_000),
    ("6M", 50_000_000, 54_000_000),
    ("5M", 54_000_001, 69_900_000),
    ("4M", 70_000_000, 71_000_000),
    ("2M", 144_000_000, 148_000_000),
    ("1.25M", 222_000_000, 225_000_000),
    ("70CM", 420_000_000, 450_000_000),
    ("33CM", 902_000_000, 928_000_000),
    ("23CM", 1_240_000_000, 1_300_000_000),
    ("13CM", 2_300_000_000, 2_450_000_000),
    ("9CM", 3_300_000_000, 3_500_000_000),
];

pub fn name(hz: u32) -> &'static str {
    BANDS
        .iter()
        .find(|b| hz >= b.1 && hz <= b.2)
        .map_or("", |b| b.0)
}

/// Number of named bands.
pub const COUNT: u8 = BANDS.len() as u8;

/// A small index (0..[`COUNT`]) for a band name, or [`NONE`] for an unknown
/// or empty name: a byte for the on-card index.
pub const NONE: u8 = 0xFF;

pub fn id(name: &[u8]) -> u8 {
    BANDS
        .iter()
        .position(|b| name.eq_ignore_ascii_case(b.0.as_bytes()))
        .map_or(NONE, |i| i as u8)
}

/// The band name for an index from [`id`], or `""` for [`NONE`]/out of range.
pub fn name_of(id: u8) -> &'static str {
    BANDS.get(id as usize).map_or("", |b| b.0)
}
