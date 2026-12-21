//! Named time zones a net's time can be written in, and local time to UTC.
//!
//! The names are the plain US short names (ET, CT, ...) and the usual
//! region/city names for the places whose daylight-saving rule the `tz`
//! crate has built in. A zone whose rule is not built in cannot be named;
//! write the net's time in UTC or as a fixed offset (`UTC-03:00`) instead.

use tz::rules::offset_at;
use tz::{Rule, Zone};

/// A named zone: names it is known by (the first is written on export),
/// standard offset in minutes east of UTC, rule.
pub struct Named {
    pub names: &'static [&'static str],
    pub zone: Zone,
}

const fn z(std_min: i16, rule: Rule) -> Zone {
    Zone { std_min, rule }
}

/// The built-in names. Index + 1 is the zone's id in [`crate::TzSel::Named`]
/// and in the C interface; never reorder, only append.
pub const NAMED: &[Named] = &[
    Named {
        names: &[
            "America/New_York",
            "ET",
            "EST",
            "EDT",
            "Eastern",
            "US/Eastern",
        ],
        zone: z(-300, Rule::Us),
    },
    Named {
        names: &[
            "America/Chicago",
            "CT",
            "CST",
            "CDT",
            "Central",
            "US/Central",
        ],
        zone: z(-360, Rule::Us),
    },
    Named {
        names: &[
            "America/Denver",
            "MT",
            "MST",
            "MDT",
            "Mountain",
            "US/Mountain",
        ],
        zone: z(-420, Rule::Us),
    },
    Named {
        names: &["America/Phoenix", "AZ", "US/Arizona"],
        zone: z(-420, Rule::None),
    },
    Named {
        names: &[
            "America/Los_Angeles",
            "PT",
            "PST",
            "PDT",
            "Pacific",
            "US/Pacific",
        ],
        zone: z(-480, Rule::Us),
    },
    Named {
        names: &["America/Anchorage", "AKT", "AKST", "AKDT", "US/Alaska"],
        zone: z(-540, Rule::Us),
    },
    Named {
        names: &["Pacific/Honolulu", "HT", "HST", "US/Hawaii"],
        zone: z(-600, Rule::None),
    },
    Named {
        names: &["America/Halifax", "AT", "AST", "ADT", "Atlantic"],
        zone: z(-240, Rule::Us),
    },
    Named {
        names: &["America/St_Johns", "NT", "NST", "NDT"],
        zone: z(-210, Rule::Us),
    },
    Named {
        names: &["America/Puerto_Rico"],
        zone: z(-240, Rule::None),
    },
    Named {
        names: &["Europe/London", "UK"],
        zone: z(0, Rule::Eu),
    },
    Named {
        names: &["Europe/Berlin", "CET", "CEST"],
        zone: z(60, Rule::Eu),
    },
    Named {
        names: &["Europe/Athens", "EET", "EEST"],
        zone: z(120, Rule::Eu),
    },
    Named {
        names: &["Australia/Sydney", "AEST", "AEDT"],
        zone: z(600, Rule::Au),
    },
    Named {
        names: &["Australia/Melbourne"],
        zone: z(600, Rule::Au),
    },
    Named {
        names: &["Australia/Brisbane"],
        zone: z(600, Rule::None),
    },
    Named {
        names: &["Pacific/Auckland", "NZST", "NZDT"],
        zone: z(720, Rule::Nz),
    },
    Named {
        names: &["Asia/Tokyo", "JST"],
        zone: z(540, Rule::None),
    },
];

fn eq_ci(a: &[u8], b: &str) -> bool {
    a.len() == b.len()
        && a.iter()
            .zip(b.bytes())
            .all(|(x, y)| x.eq_ignore_ascii_case(&y))
}

/// The id (1-based) of a named zone.
pub fn find(name: &[u8]) -> Option<u8> {
    NAMED
        .iter()
        .position(|n| n.names.iter().any(|s| eq_ci(name, s)))
        .and_then(|i| u8::try_from(i + 1).ok())
}

/// The zone of an id from [`find`].
pub fn zone(id: u8) -> Option<Zone> {
    NAMED.get(usize::from(id).checked_sub(1)?).map(|n| n.zone)
}

/// The name written on export for an id.
pub fn name(id: u8) -> Option<&'static str> {
    NAMED
        .get(usize::from(id).checked_sub(1)?)
        .and_then(|n| n.names.first().copied())
}

/// UTC (seconds since 1970) of a local wall-clock time in `z`, given as
/// seconds since 1970 as if local time were UTC.
///
/// When the clocks go back the hour happens twice: the first (daylight
/// time) is given. When they go forward the skipped hour does not exist: it
/// is read as standard time, so 02:30 on that morning in New York gives
/// 07:30 UTC, which is 03:30 daylight time.
pub fn local_to_utc(z: Zone, local: i64) -> i64 {
    let std = i64::from(z.std_min) * 60;
    let dst = std + 3600;
    let a = local - dst;
    let b = local - std;
    if offset_at(z, a).dst {
        a
    } else {
        b
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use tz::rules::days_from_civil;

    #[test]
    fn names_are_unique_and_found() {
        for (i, n) in NAMED.iter().enumerate() {
            for s in n.names {
                assert_eq!(find(s.as_bytes()), Some((i + 1) as u8), "{s}");
                let lower: std::string::String = s.to_ascii_lowercase();
                assert_eq!(find(lower.as_bytes()), Some((i + 1) as u8));
            }
        }
        assert_eq!(find(b"Mars/Olympus"), None);
        assert_eq!(zone(0), None);
        assert_eq!(zone(NAMED.len() as u8 + 1), None);
    }

    #[test]
    fn local_to_utc_round_trips_away_from_changes() {
        let ny = zone(1).unwrap();
        // 2026-07-01 20:00 EDT = 2026-07-02 00:00 UTC
        let local = days_from_civil(2026, 7, 1) * 86400 + 20 * 3600;
        assert_eq!(local_to_utc(ny, local), days_from_civil(2026, 7, 2) * 86400);
        // 2026-01-15 20:00 EST = 2026-01-16 01:00 UTC
        let local = days_from_civil(2026, 1, 15) * 86400 + 20 * 3600;
        assert_eq!(
            local_to_utc(ny, local),
            days_from_civil(2026, 1, 16) * 86400 + 3600
        );
    }

    #[test]
    fn gap_and_overlap() {
        let ny = zone(1).unwrap();
        // 2026-03-08: 02:30 does not exist; read as 02:30 EST = 07:30 UTC.
        let d = days_from_civil(2026, 3, 8) * 86400;
        assert_eq!(local_to_utc(ny, d + 2 * 3600 + 1800), d + 7 * 3600 + 1800);
        // 2026-11-01: 01:30 happens twice; the first is EDT = 05:30 UTC.
        let d = days_from_civil(2026, 11, 1) * 86400;
        assert_eq!(local_to_utc(ny, d + 3600 + 1800), d + 5 * 3600 + 1800);
        // 00:30 that day is EDT, 02:30 is EST.
        assert_eq!(local_to_utc(ny, d + 1800), d + 4 * 3600 + 1800);
        assert_eq!(local_to_utc(ny, d + 2 * 3600 + 1800), d + 7 * 3600 + 1800);
    }

    #[test]
    fn southern_and_european_zones() {
        let syd = zone(find(b"Australia/Sydney").unwrap()).unwrap();
        // January is summer (AEDT +11): 2026-01-10 19:00 = 08:00 UTC.
        let d = days_from_civil(2026, 1, 10) * 86400;
        assert_eq!(local_to_utc(syd, d + 19 * 3600), d + 8 * 3600);
        let ldn = zone(find(b"Europe/London").unwrap()).unwrap();
        let d = days_from_civil(2026, 6, 10) * 86400;
        assert_eq!(local_to_utc(ldn, d + 19 * 3600), d + 18 * 3600);
    }
}
