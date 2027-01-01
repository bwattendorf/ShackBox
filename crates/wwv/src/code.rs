//! The WWV/WWVH time-code frame: the second-by-second layout, the BCD
//! fields and the decode to a [`TimeCode`]. Pure logic, no audio.
//!
//! Source (public-domain US Government publications; no other decoder's
//! code read): NIST Special Publication 432, *NIST Time and Frequency
//! Services* (2002 edition), the WWV/WWVH time-code section and its
//! second-by-second table; and NIST SP 250-67. The code is a modified
//! IRIG-H format: one bit a second, a 60-second (1-minute) frame, BCD with
//! 1-2-4-8 weighting, least-significant bit first.
//!
//! Each second carries one 100 Hz burst whose length (after the 30 ms hole
//! that opens every second) says what the bit is: 170 ms a binary 0, 470 ms
//! a binary 1, 770 ms a position marker. The first second of the minute has
//! no burst at all (the "hole"); this is the frame reference. So the unique
//! marker-then-hole pair (the P0 marker at second 59 followed by the hole at
//! second 0) marks the top of the minute.

/// Seconds in a frame (one minute).
pub const FRAME_LEN: usize = 60;

/// One second's symbol on the 100 Hz subcarrier.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Sym {
    /// No burst this second (the frame-reference hole at second 0).
    Hole,
    /// 170 ms burst: binary 0.
    Zero,
    /// 470 ms burst: binary 1.
    One,
    /// 770 ms burst: a position marker.
    Marker,
    /// Could not be told apart (noise, or a length between the classes).
    Unknown,
}

/// The six 770 ms position markers P1..P5 and P0, at seconds 9, 19, 29, 39,
/// 49 and 59 (every tenth second). SP 432 Table 3.13.
pub const MARKERS: [usize; 6] = [9, 19, 29, 39, 49, 59];

/// Reserved bits, always sent as binary 0 (SP 432 Table 3.13). Used only as
/// a quality check: a good frame reads them all as [`Sym::Zero`].
pub const RESERVED: [usize; 15] = [1, 8, 14, 18, 24, 27, 28, 34, 42, 43, 44, 45, 46, 47, 48];

/// (second, weight) pairs of one BCD field, least-significant first.
pub(crate) type Field<'a> = &'a [(usize, u16)];

pub(crate) const YEAR_UNITS: Field = &[(4, 1), (5, 2), (6, 4), (7, 8)];
pub(crate) const YEAR_TENS: Field = &[(51, 10), (52, 20), (53, 40), (54, 80)];
pub(crate) const MIN_UNITS: Field = &[(10, 1), (11, 2), (12, 4), (13, 8)];
pub(crate) const MIN_TENS: Field = &[(15, 10), (16, 20), (17, 40)];
pub(crate) const HOUR_UNITS: Field = &[(20, 1), (21, 2), (22, 4), (23, 8)];
pub(crate) const HOUR_TENS: Field = &[(25, 10), (26, 20)];
pub(crate) const DOY_UNITS: Field = &[(30, 1), (31, 2), (32, 4), (33, 8)];
pub(crate) const DOY_TENS: Field = &[(35, 10), (36, 20), (37, 40), (38, 80)];
pub(crate) const DOY_HUNDREDS: Field = &[(40, 100), (41, 200)];
pub(crate) const UT1_MAG: Field = &[(56, 1), (57, 2), (58, 4)]; // tenths of a second

/// Bit seconds for the single-bit flags.
pub(crate) const DST1_BIT: usize = 2;
pub(crate) const LEAP_BIT: usize = 3;
pub(crate) const UT1_SIGN_BIT: usize = 50; // 1 = +, 0 = -
pub(crate) const DST2_BIT: usize = 55;

/// A decoded frame. The time is UTC at the top of the frame's minute (the
/// second-0 reference). `year` is the full year (the code carries two
/// digits; 2000 is added). `confidence` is 0..=100, how many of the frame's
/// structural slots (the hole, the six markers and the fifteen reserved
/// zeros) read as expected.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct TimeCode {
    pub year: u16,
    pub day_of_year: u16,
    pub month: u8,
    pub day: u8,
    pub hour: u8,
    pub minute: u8,
    /// DST-change flag at second 2 (changes 24 h before the status at 55).
    pub dst1: bool,
    /// DST-in-effect flag at second 55.
    pub dst2: bool,
    /// Set in the month a leap second will be inserted.
    pub leap_warning: bool,
    /// UT1 - UTC sign: `true` = positive.
    pub ut1_positive: bool,
    /// |UT1 - UTC| in tenths of a second, 0..=7.
    pub ut1_dsec: u8,
    pub confidence: u8,
}

/// `true` if `year` (full, e.g. 2026) is a leap year by the Gregorian rule.
pub fn is_leap(year: u16) -> bool {
    year.is_multiple_of(4) && (!year.is_multiple_of(100) || year.is_multiple_of(400))
}

/// Days in each month (1..=12) of `year`.
fn month_len(year: u16, month: u8) -> u8 {
    match month {
        1 | 3 | 5 | 7 | 8 | 10 | 12 => 31,
        4 | 6 | 9 | 11 => 30,
        2 if is_leap(year) => 29,
        2 => 28,
        _ => 0,
    }
}

/// Convert a 1-based day of year to (month, day) for `year`. `None` if
/// `doy` is 0 or past the end of the year.
pub fn doy_to_date(year: u16, doy: u16) -> Option<(u8, u8)> {
    if doy == 0 {
        return None;
    }
    let mut left = doy;
    for m in 1u8..=12 {
        let len = month_len(year, m) as u16;
        if left <= len {
            return Some((m, left as u8));
        }
        left -= len;
    }
    None
}

/// Read one BCD field: `None` if any of its bits is not a clean 0 or 1
/// (a marker, a hole or noise in a data bit makes the whole field suspect,
/// so the frame is rejected rather than decoded wrong).
fn bcd(syms: &[Sym; FRAME_LEN], field: Field) -> Option<u16> {
    let mut v = 0u16;
    for &(sec, w) in field {
        match syms[sec] {
            Sym::One => v += w,
            Sym::Zero => {}
            _ => return None,
        }
    }
    Some(v)
}

/// Read a single flag bit: `None` if it is not a clean 0 or 1.
fn bit(syms: &[Sym; FRAME_LEN], sec: usize) -> Option<bool> {
    match syms[sec] {
        Sym::One => Some(true),
        Sym::Zero => Some(false),
        _ => None,
    }
}

/// How many of the 22 structural slots (hole + 6 markers + 15 reserved
/// zeros) read as expected. Used for the confidence figure.
pub fn structure_score(syms: &[Sym; FRAME_LEN]) -> u8 {
    let mut n = 0u8;
    if syms[0] == Sym::Hole {
        n += 1;
    }
    for &m in &MARKERS {
        if syms[m] == Sym::Marker {
            n += 1;
        }
    }
    for &r in &RESERVED {
        if syms[r] == Sym::Zero {
            n += 1;
        }
    }
    n
}

/// Total structural slots (hole + markers + reserved).
pub const STRUCT_SLOTS: u8 = 1 + MARKERS.len() as u8 + RESERVED.len() as u8;

/// How many of the six markers read as [`Sym::Marker`].
fn marker_count(syms: &[Sym; FRAME_LEN]) -> u8 {
    MARKERS.iter().filter(|&&m| syms[m] == Sym::Marker).count() as u8
}

/// Decode a full 60-symbol frame (index = second of the minute).
///
/// Returns `None` unless the frame is structurally sound and every BCD
/// field is clean and in range: the reference hole at second 0, at least
/// five of the six markers, and valid minute (0..=59), hour (0..=23) and
/// day of year (1..=366) fields. This hard gate means a returned
/// [`TimeCode`] is trustworthy; `confidence` grades the rest.
pub fn decode_frame(syms: &[Sym; FRAME_LEN]) -> Option<TimeCode> {
    if syms[0] != Sym::Hole {
        return None;
    }
    if marker_count(syms) < 5 {
        return None;
    }

    let minute = bcd(syms, MIN_TENS)? + bcd(syms, MIN_UNITS)?;
    let hour = bcd(syms, HOUR_TENS)? + bcd(syms, HOUR_UNITS)?;
    let doy = bcd(syms, DOY_HUNDREDS)? + bcd(syms, DOY_TENS)? + bcd(syms, DOY_UNITS)?;
    let yy = bcd(syms, YEAR_TENS)? + bcd(syms, YEAR_UNITS)?;
    if minute > 59 || hour > 23 || doy == 0 {
        return None;
    }
    let year = 2000 + yy;
    let max_doy = if is_leap(year) { 366 } else { 365 };
    if doy > max_doy {
        return None;
    }
    let (month, day) = doy_to_date(year, doy)?;

    let dst1 = bit(syms, DST1_BIT)?;
    let dst2 = bit(syms, DST2_BIT)?;
    let leap_warning = bit(syms, LEAP_BIT)?;
    let ut1_positive = bit(syms, UT1_SIGN_BIT)?;
    let ut1_dsec = bcd(syms, UT1_MAG)? as u8; // 0..=7

    let confidence = ((structure_score(syms) as u32 * 100) / STRUCT_SLOTS as u32) as u8;

    Some(TimeCode {
        year,
        day_of_year: doy,
        month,
        day,
        hour: hour as u8,     // validated 0..=23
        minute: minute as u8, // validated 0..=59
        dst1,
        dst2,
        leap_warning,
        ut1_positive,
        ut1_dsec,
        confidence,
    })
}

/// Minutes since the start of the UTC day for this frame (0..=1439), for
/// checking that two frames are one minute apart.
pub fn minute_of_day(tc: &TimeCode) -> u16 {
    tc.hour as u16 * 60 + tc.minute as u16
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Build a frame from field values the way WWV sends it, so the
    /// decode tests share one definition.
    #[allow(clippy::too_many_arguments)]
    pub(crate) fn build(
        year: u16,
        doy: u16,
        hour: u8,
        minute: u8,
        dst1: bool,
        dst2: bool,
        leap: bool,
        ut1_pos: bool,
        ut1_dsec: u8,
    ) -> [Sym; FRAME_LEN] {
        let mut f = [Sym::Zero; FRAME_LEN];
        f[0] = Sym::Hole;
        for &m in &MARKERS {
            f[m] = Sym::Marker;
        }
        // Each field is listed ascending by weight, so iterate in reverse
        // for a greedy most-significant-first decomposition.
        let set = |f: &mut [Sym; FRAME_LEN], field: Field, mut v: u16| {
            for &(sec, w) in field.iter().rev() {
                if v >= w {
                    f[sec] = Sym::One;
                    v -= w;
                }
            }
        };
        let yy = year - 2000;
        set(&mut f, YEAR_UNITS, yy % 10);
        set(&mut f, YEAR_TENS, (yy / 10) * 10);
        set(&mut f, MIN_UNITS, minute as u16 % 10);
        set(&mut f, MIN_TENS, (minute as u16 / 10) * 10);
        set(&mut f, HOUR_UNITS, hour as u16 % 10);
        set(&mut f, HOUR_TENS, (hour as u16 / 10) * 10);
        set(&mut f, DOY_UNITS, doy % 10);
        set(&mut f, DOY_TENS, (doy / 10 % 10) * 10);
        set(&mut f, DOY_HUNDREDS, (doy / 100) * 100);
        set(&mut f, UT1_MAG, ut1_dsec as u16);
        f[DST1_BIT] = if dst1 { Sym::One } else { Sym::Zero };
        f[DST2_BIT] = if dst2 { Sym::One } else { Sym::Zero };
        f[LEAP_BIT] = if leap { Sym::One } else { Sym::Zero };
        f[UT1_SIGN_BIT] = if ut1_pos { Sym::One } else { Sym::Zero };
        f
    }

    #[test]
    fn leap_year_rule() {
        assert!(is_leap(2024));
        assert!(is_leap(2000));
        assert!(!is_leap(2026));
        assert!(!is_leap(2100));
    }

    #[test]
    fn day_of_year_to_date() {
        assert_eq!(doy_to_date(2026, 1), Some((1, 1)));
        assert_eq!(doy_to_date(2026, 31), Some((1, 31)));
        assert_eq!(doy_to_date(2026, 32), Some((2, 1)));
        assert_eq!(doy_to_date(2026, 59), Some((2, 28)));
        assert_eq!(doy_to_date(2026, 60), Some((3, 1))); // 2026 not leap
        assert_eq!(doy_to_date(2024, 60), Some((2, 29))); // 2024 leap
        assert_eq!(doy_to_date(2024, 61), Some((3, 1)));
        assert_eq!(doy_to_date(2026, 365), Some((12, 31)));
        assert_eq!(doy_to_date(2026, 366), None); // not a leap year
        assert_eq!(doy_to_date(2024, 366), Some((12, 31)));
        assert_eq!(doy_to_date(2026, 0), None);
    }

    #[test]
    fn decodes_a_clean_frame() {
        // The SP 432 worked example: 2001, day 173, 21:10 UTC.
        let f = build(2001, 173, 21, 10, false, false, false, true, 3);
        let tc = decode_frame(&f).expect("clean frame decodes");
        assert_eq!(tc.year, 2001);
        assert_eq!(tc.day_of_year, 173);
        assert_eq!((tc.hour, tc.minute), (21, 10));
        assert_eq!((tc.month, tc.day), doy_to_date(2001, 173).unwrap());
        assert!(tc.ut1_positive);
        assert_eq!(tc.ut1_dsec, 3);
        assert_eq!(tc.confidence, 100);
    }

    #[test]
    fn decodes_flags() {
        let f = build(2026, 359, 0, 0, true, true, true, false, 7);
        let tc = decode_frame(&f).unwrap();
        assert_eq!(
            (tc.year, tc.day_of_year, tc.hour, tc.minute),
            (2026, 359, 0, 0)
        );
        assert!(tc.dst1 && tc.dst2 && tc.leap_warning);
        assert!(!tc.ut1_positive);
        assert_eq!(tc.ut1_dsec, 7);
        assert_eq!((tc.month, tc.day), (12, 25));
    }

    #[test]
    fn rejects_a_missing_hole() {
        let mut f = build(2026, 100, 12, 34, false, false, false, true, 0);
        f[0] = Sym::Zero; // no reference hole
        assert_eq!(decode_frame(&f), None);
    }

    #[test]
    fn rejects_out_of_range_fields() {
        // Minute 60..=79 can be built by setting the 40 + 20 tens bits.
        let mut f = build(2026, 100, 12, 0, false, false, false, true, 0);
        f[15] = Sym::One; // +10
        f[16] = Sym::One; // +20
        f[17] = Sym::One; // +40  -> minute tens = 70
        assert_eq!(decode_frame(&f), None, "minute 70 is invalid");
    }

    #[test]
    fn rejects_an_unknown_in_a_data_bit() {
        let mut f = build(2026, 100, 12, 34, false, false, false, true, 0);
        f[10] = Sym::Unknown; // a minute-units bit lost to noise
        assert_eq!(decode_frame(&f), None);
    }

    #[test]
    fn five_of_six_markers_still_decode_with_lower_confidence() {
        let mut f = build(2026, 200, 8, 15, false, false, false, true, 1);
        f[29] = Sym::Unknown; // P3 lost
        let tc = decode_frame(&f).expect("5 of 6 markers is enough");
        assert_eq!((tc.hour, tc.minute, tc.day_of_year), (8, 15, 200));
        assert!(tc.confidence < 100);
        // one of 22 slots lost -> 21/22
        assert_eq!(tc.confidence, (21 * 100 / 22) as u8);
    }

    #[test]
    fn four_markers_is_rejected() {
        let mut f = build(2026, 200, 8, 15, false, false, false, true, 1);
        f[9] = Sym::Unknown;
        f[19] = Sym::Unknown;
        assert_eq!(decode_frame(&f), None);
    }

    #[test]
    fn minute_of_day_helper() {
        let tc = decode_frame(&build(2026, 1, 13, 20, false, false, false, true, 0)).unwrap();
        assert_eq!(minute_of_day(&tc), 13 * 60 + 20);
    }
}
