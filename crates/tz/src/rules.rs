//! Daylight-saving rules and civil dates (proleptic Gregorian, UTC).

use crate::{Rule, Zone};

const DAY: i64 = 86_400;

/// Days since 1970-01-01 of a date (month 1..12, day 1..31). The method is
/// Howard Hinnant's public-domain `days_from_civil`.
pub fn days_from_civil(y: i32, m: u32, d: u32) -> i64 {
    let y = if m <= 2 { y as i64 - 1 } else { y as i64 };
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let mp = (m as i64 + 9) % 12;
    let doy = (153 * mp + 2) / 5 + d as i64 - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146_097 + doe - 719_468
}

/// (year, month, day) of a day count since 1970-01-01 (Hinnant's
/// `civil_from_days`).
pub fn civil_from_days(z: i64) -> (i32, u32, u32) {
    let z = z + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let y = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = (doy - (153 * mp + 2) / 5 + 1) as u32;
    let m = if mp < 10 { mp + 3 } else { mp - 9 } as u32;
    ((if m <= 2 { y + 1 } else { y }) as i32, m, d)
}

/// Day of the week of a day count: 0 Sunday .. 6 Saturday.
pub fn weekday(days: i64) -> u32 {
    (days + 4).rem_euclid(7) as u32
}

fn days_in_month(y: i32, m: u32) -> u32 {
    let next = if m == 12 {
        days_from_civil(y + 1, 1, 1)
    } else {
        days_from_civil(y, m + 1, 1)
    };
    (next - days_from_civil(y, m, 1)) as u32
}

/// Day count of the `n`th (1-based) Sunday of a month.
pub fn nth_sunday(y: i32, m: u32, n: u32) -> i64 {
    let first = days_from_civil(y, m, 1);
    let to_sunday = (7 - weekday(first)) % 7;
    first + to_sunday as i64 + 7 * (n.max(1) as i64 - 1)
}

/// Day count of the last Sunday of a month.
pub fn last_sunday(y: i32, m: u32) -> i64 {
    let last = days_from_civil(y, m, days_in_month(y, m));
    last - weekday(last) as i64
}

/// The UTC instants (seconds since 1970) when daylight-saving time starts
/// and ends in `year` for a zone; `None` for a zone without (or with an
/// unknown) rule. For the southern rules the end comes before the start in
/// the same year.
pub fn transitions(z: Zone, year: i32) -> Option<(i64, i64)> {
    let std = z.std_min as i64 * 60;
    Some(match z.rule {
        Rule::None | Rule::Unknown => return None,
        Rule::Us => (
            nth_sunday(year, 3, 2) * DAY + 2 * 3600 - std,
            nth_sunday(year, 11, 1) * DAY + 2 * 3600 - std - 3600,
        ),
        Rule::Eu => (
            last_sunday(year, 3) * DAY + 3600,
            last_sunday(year, 10) * DAY + 3600,
        ),
        Rule::Au => (
            nth_sunday(year, 10, 1) * DAY + 2 * 3600 - std,
            nth_sunday(year, 4, 1) * DAY + 3 * 3600 - std - 3600,
        ),
        Rule::Nz => (
            last_sunday(year, 9) * DAY + 2 * 3600 - std,
            nth_sunday(year, 4, 1) * DAY + 3 * 3600 - std - 3600,
        ),
    })
}

/// The offset in force at a UTC time.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Offset {
    /// Minutes east of UTC.
    pub minutes: i16,
    /// Daylight-saving time is in force.
    pub dst: bool,
    /// False when the place keeps a daylight-saving rule not built in (the
    /// standard offset is given).
    pub known: bool,
}

/// The offset in force in a zone at `unix` (seconds since 1970, UTC).
pub fn offset_at(z: Zone, unix: i64) -> Offset {
    let (year, _, _) = civil_from_days(unix.div_euclid(DAY));
    let known = z.rule != Rule::Unknown;
    let dst = match transitions(z, year) {
        None => false,
        Some((start, end)) if start < end => unix >= start && unix < end,
        Some((start, end)) => unix < end || unix >= start,
    };
    Offset {
        minutes: z.std_min.saturating_add(if dst { 60 } else { 0 }),
        dst,
        known,
    }
}
