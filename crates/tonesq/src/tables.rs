//! The tone and code lists.
//!
//! Sources (docs/PROVENANCE.md): the CTCSS frequencies are the 50 tones
//! of the usual radio tone table: the EIA/TIA-603 list as printed in the
//! "Continuous Tone-Coded Squelch System" article's table (Wikipedia,
//! read 2026-12-20), less 150.0 Hz (NATO, not offered by amateur radios).
//! The DCS codes are the 104 codes of Icom's DTCS table (IC-80AD
//! instruction manual, page 128, read through ManualsLib 2026-12-20),
//! the same list amateur radios offer. Both are lists of public facts,
//! typed here in ascending order.

/// The 50 CTCSS tones in tenths of a hertz, lowest first.
pub const CTCSS_DHZ: [u16; 50] = [
    670, 693, 719, 744, 770, 797, 825, 854, 885, 915, //
    948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230, 1273, //
    1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679, //
    1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995, //
    2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541,
];

/// The 104 standard DCS codes as 9-bit values (the three octal digits),
/// lowest first. `0o023` is "DCS 023".
pub const DCS_CODES: [u16; 104] = [
    0o023, 0o025, 0o026, 0o031, 0o032, 0o036, 0o043, 0o047, 0o051, 0o053, //
    0o054, 0o065, 0o071, 0o072, 0o073, 0o074, 0o114, 0o115, 0o116, 0o122, //
    0o125, 0o131, 0o132, 0o134, 0o143, 0o145, 0o152, 0o155, 0o156, 0o162, //
    0o165, 0o172, 0o174, 0o205, 0o212, 0o223, 0o225, 0o226, 0o243, 0o244, //
    0o245, 0o246, 0o251, 0o252, 0o255, 0o261, 0o263, 0o265, 0o266, 0o271, //
    0o274, 0o306, 0o311, 0o315, 0o325, 0o331, 0o332, 0o343, 0o346, 0o351, //
    0o356, 0o364, 0o365, 0o371, 0o411, 0o412, 0o413, 0o423, 0o431, 0o432, //
    0o445, 0o446, 0o452, 0o454, 0o455, 0o462, 0o464, 0o465, 0o466, 0o503, //
    0o506, 0o516, 0o523, 0o526, 0o532, 0o546, 0o565, 0o606, 0o612, 0o624, //
    0o627, 0o631, 0o632, 0o654, 0o662, 0o664, 0o703, 0o712, 0o723, 0o731, //
    0o732, 0o734, 0o743, 0o754,
];

/// Index of a CTCSS tone given in tenths of a hertz, if it is one of the 50.
pub fn ctcss_index(dhz: u16) -> Option<usize> {
    CTCSS_DHZ.iter().position(|&t| t == dhz)
}

/// Whether a 9-bit DCS code is one of the 104 standard codes.
pub fn dcs_is_standard(code: u16) -> bool {
    DCS_CODES.contains(&code)
}
