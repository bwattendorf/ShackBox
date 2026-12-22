//! Bands by frequency, for the band filter.
//!
//! The names and edges match [`logbook::band`] (ADIF 3.1.8 Band
//! Enumeration), but this crate keeps its own small copy so it has no
//! dependency: the DX cluster library only needs the HF and VHF/UHF bands
//! that appear on a cluster, each with an index for a bitmask filter.
//! Both edges inclusive, Hz.

/// (name, low Hz, high Hz), inclusive. At most 32 so a `u32` mask has a
/// bit per band. Bands above 9 cm start beyond 4.294967295 GHz, which a
/// `u32` of Hz cannot hold, so (like [`logbook::band`]) they are left out.
const BANDS: [(&str, u32, u32); 19] = [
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
    ("6M", 50_000_000, 54_000_000),
    ("4M", 70_000_000, 71_000_000),
    ("2M", 144_000_000, 148_000_000),
    ("1.25M", 222_000_000, 225_000_000),
    ("70CM", 420_000_000, 450_000_000),
    ("33CM", 902_000_000, 928_000_000),
    ("23CM", 1_240_000_000, 1_300_000_000),
    ("13CM", 2_300_000_000, 2_450_000_000),
    ("9CM", 3_300_000_000, 3_500_000_000),
];

/// Number of bands (index 0..COUNT).
pub const COUNT: usize = BANDS.len();

/// The band index a frequency falls in, or `None` outside every band.
pub fn index(hz: u32) -> Option<u8> {
    BANDS
        .iter()
        .position(|b| hz >= b.1 && hz <= b.2)
        .map(|i| i as u8)
}

/// The ADIF name of a band index (empty for an unknown index).
pub fn name(idx: u8) -> &'static str {
    BANDS.get(idx as usize).map_or("", |b| b.0)
}

/// The bitmask bit for a band index (0 for an out-of-range index).
pub fn bit(idx: u8) -> u32 {
    if (idx as usize) < COUNT {
        1u32 << idx
    } else {
        0
    }
}
