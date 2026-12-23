//! UTC dates and times as seconds since 1970-01-01 00:00 UTC.
//!
//! Days from a civil date by the era / day-of-era method (Howard Hinnant,
//! "chrono-Compatible Low-Level Date Algorithms", public description).

/// Days since 1970-01-01 of a proleptic Gregorian date; `None` for a date
/// that does not exist or is before 1970 or after 2105.
pub fn days(y: i32, m: u32, d: u32) -> Option<i64> {
    if !(1970..=2105).contains(&y) || !(1..=12).contains(&m) || d == 0 || d > month_len(y, m) {
        return None;
    }
    let y = i64::from(if m <= 2 { y - 1 } else { y });
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let m = i64::from(m);
    let mp = (m + 9) % 12;
    let doy = (153 * mp + 2) / 5 + i64::from(d) - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    Some(era * 146_097 + doe - 719_468)
}

fn month_len(y: i32, m: u32) -> u32 {
    match m {
        4 | 6 | 9 | 11 => 30,
        2 if (y % 4 == 0 && y % 100 != 0) || y % 400 == 0 => 29,
        2 => 28,
        _ => 31,
    }
}

/// Seconds since 1970 of a date and time; `None` if any part is out of range.
pub fn unix(y: i32, mo: u32, d: u32, h: u32, mi: u32, s: u32) -> Option<u32> {
    if h > 23 || mi > 59 || s > 59 {
        return None;
    }
    let t = days(y, mo, d)? * 86_400 + i64::from(h * 3600 + mi * 60 + s);
    u32::try_from(t).ok()
}

fn digits(b: &[u8]) -> Option<u32> {
    if b.is_empty() || !b.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(b.iter().fold(0u32, |a, &c| a * 10 + u32::from(c - b'0')))
}

/// An ISO 8601 time tag as SWPC writes them: `2026-12-17T22:00:00`,
/// optionally with `Z`, fractional seconds, a space for the `T`, or no
/// seconds. `None` for anything else.
pub fn parse_tag(t: &[u8]) -> Option<u32> {
    if t.len() < 16
        || t[4] != b'-'
        || t[7] != b'-'
        || !(t[10] == b'T' || t[10] == b' ')
        || t[13] != b':'
    {
        return None;
    }
    let y = i32::try_from(digits(&t[0..4])?).ok()?;
    let (mo, d, h, mi) = (
        digits(&t[5..7])?,
        digits(&t[8..10])?,
        digits(&t[11..13])?,
        digits(&t[14..16])?,
    );
    let mut rest = &t[16..];
    let mut s = 0;
    if let Some(r) = rest.strip_prefix(b":") {
        s = digits(r.get(0..2)?)?;
        rest = &r[2..];
        if let Some(f) = rest.strip_prefix(b".") {
            let n = f.iter().take_while(|c| c.is_ascii_digit()).count();
            if n == 0 {
                return None;
            }
            rest = &f[n..];
        }
    }
    if !(rest.is_empty() || rest == b"Z") {
        return None;
    }
    unix(y, mo, d, h, mi, s)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn known_days() {
        // Values checked with Python's datetime.
        assert_eq!(days(1970, 1, 1), Some(0));
        assert_eq!(days(2000, 3, 1), Some(11_017));
        assert_eq!(days(2026, 12, 18), Some(20_805));
        assert_eq!(days(2024, 2, 29), Some(19_782));
        assert_eq!(days(2026, 2, 29), None);
        assert_eq!(days(2100, 2, 29), None);
        assert_eq!(days(2026, 13, 1), None);
        assert_eq!(days(1969, 12, 31), None);
    }

    #[test]
    fn days_advance_by_one_every_day() {
        let mut prev = days(1970, 1, 1);
        for y in 1970..=2105 {
            for m in 1..=12 {
                for d in 1..=31 {
                    if let Some(n) = days(y, m, d) {
                        if (y, m, d) != (1970, 1, 1) {
                            assert_eq!(Some(n), prev.map(|p| p + 1), "{y}-{m}-{d}");
                        }
                        prev = Some(n);
                    }
                }
            }
        }
    }

    #[test]
    fn tags() {
        // 2026-12-17T22:00:00Z = 1797544800 (Python: datetime(2026,12,17,22,tzinfo=utc).timestamp()).
        assert_eq!(parse_tag(b"2026-12-17T22:00:00"), Some(1_797_544_800));
        assert_eq!(parse_tag(b"2026-12-17T22:00:00Z"), Some(1_797_544_800));
        assert_eq!(parse_tag(b"2026-12-17 22:00:00"), Some(1_797_544_800));
        assert_eq!(parse_tag(b"2026-12-17T22:00"), Some(1_797_544_800));
        assert_eq!(parse_tag(b"2026-12-17T22:00:07.000Z"), Some(1_797_544_807));
        for bad in [
            &b"2026-12-17"[..],
            b"2026-12-17T24:00:00",
            b"2026-12-17T22:00:00X",
            b"2026/12/17T22:00:00",
            b"2026-12-17T22:00:",
            b"2026-12-17T22:00:00.Z",
            b"20x6-12-17T22:00:00",
        ] {
            assert_eq!(parse_tag(bad), None, "{:?}", core::str::from_utf8(bad));
        }
    }
}
