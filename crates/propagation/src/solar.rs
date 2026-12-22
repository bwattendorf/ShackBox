//! Where the Sun is, and how high it stands over a point, from the day of
//! the year and the time of day (UTC). This drives the day/night and the
//! amount of ionisation the estimate needs.
//!
//! - Declination: Cooper's equation, `d = 23.44 deg * sin(360 deg *
//!   (N + 284) / 365)` (P. I. Cooper, 1969, widely reprinted in solar and
//!   antenna texts), where `N` is the day of the year.
//! - Sub-solar longitude: `180 deg - 15 deg * h` for UTC hour `h`
//!   (the Sun is overhead at local apparent noon; the equation of time is
//!   ignored, good to about four minutes of time).
//! - Zenith angle: the standard spherical relation
//!   `cos z = sin(lat) sin(dec) + cos(lat) cos(dec) cos(H)` with the hour
//!   angle `H = lon - sub-solar lon` (any astronomy text).
//!
//! The trig runs in `f64` through `libm`. The day of year and the UTC hour
//! are integers in; `cos z` comes back as a signed Q15 fixed-point value
//! (`32768` is `+1`), so nothing downstream needs a float from here.

use core::f64::consts::PI;
use libm::{cos, sin};

fn rad(deg: f64) -> f64 {
    deg * PI / 180.0
}

/// Solar declination in degrees for day-of-year `doy` (1..366), by
/// Cooper's equation.
pub fn declination_deg(doy: u16) -> f64 {
    let n = f64::from(doy);
    23.44 * sin(rad(360.0 * (n + 284.0) / 365.0))
}

/// Sub-solar longitude in degrees east for UTC time, given as tenths of an
/// hour (0..240). `180 - 15 * h`, normalised to -180..180.
pub fn subsolar_lon_deg(utc_hour_x10: u16) -> f64 {
    let h = f64::from(utc_hour_x10) / 10.0;
    let mut lon = 180.0 - 15.0 * h;
    while lon > 180.0 {
        lon -= 360.0;
    }
    while lon <= -180.0 {
        lon += 360.0;
    }
    lon
}

/// `cos(zenith)` at a point (micro-degrees) for the given declination and
/// sub-solar longitude (both degrees), as a signed Q15 value: `32768` is
/// the Sun overhead, `0` on the horizon, negative below it (night).
pub fn cos_zenith_q15(lat_e6: i32, lon_e6: i32, dec_deg: f64, subsolar_lon_deg: f64) -> i32 {
    let lat = rad(f64::from(lat_e6) / 1e6);
    let dec = rad(dec_deg);
    let h = rad(f64::from(lon_e6) / 1e6 - subsolar_lon_deg);
    let cz = sin(lat) * sin(dec) + cos(lat) * cos(dec) * cos(h);
    libm::round(cz.clamp(-1.0, 1.0) * 32768.0) as i32
}

/// Is the Sun above the horizon there and then?
pub fn is_day(cos_zenith_q15: i32) -> bool {
    cos_zenith_q15 > 0
}

/// The day of the year (1..366) and the UTC hour in tenths (0..239) for a
/// Unix time (seconds since 1970-01-01 UTC). Proleptic Gregorian calendar
/// (Howard Hinnant's `civil_from_days`), so it is right for any year this
/// firmware will see.
pub fn from_unix(utc_secs: u32) -> (u16, u16) {
    let secs = i64::from(utc_secs);
    let days = secs.div_euclid(86_400);
    let sod = secs.rem_euclid(86_400);
    let hour_x10 = (sod * 10 / 3600) as u16;
    let (y, m, d) = civil_from_days(days);
    (day_of_year(y, m, d), hour_x10)
}

/// (year, month 1..12, day 1..31) from days since 1970-01-01.
fn civil_from_days(z: i64) -> (i64, u32, u32) {
    let z = z + 719_468;
    let era = if z >= 0 { z } else { z - 146_096 } / 146_097;
    let doe = z - era * 146_097; // 0..146096
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365; // 0..399
    let y = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100); // 0..365 (from Mar 1)
    let mp = (5 * doy + 2) / 153; // 0..11 (Mar=0)
    let d = (doy - (153 * mp + 2) / 5 + 1) as u32;
    let m = if mp < 10 { mp + 3 } else { mp - 9 } as u32;
    (if m <= 2 { y + 1 } else { y }, m, d)
}

fn is_leap(y: i64) -> bool {
    (y % 4 == 0 && y % 100 != 0) || y % 400 == 0
}

fn day_of_year(y: i64, m: u32, d: u32) -> u16 {
    const CUM: [u16; 12] = [0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334];
    let mut n = CUM[(m as usize - 1).min(11)] + d as u16;
    if m > 2 && is_leap(y) {
        n += 1;
    }
    n
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn declination_at_the_turning_points() {
        // Equinox (about day 81), the Sun is on the equator.
        assert!(declination_deg(81).abs() < 0.5);
        // June solstice (day 172), near +23.44.
        assert!((declination_deg(172) - 23.44).abs() < 0.3);
        // December solstice (day 355), near -23.44.
        assert!((declination_deg(355) + 23.44).abs() < 0.3);
    }

    #[test]
    fn subsolar_longitude_tracks_the_clock() {
        assert!((subsolar_lon_deg(120)).abs() < 0.001); // 12:00 UTC over 0 deg
        assert!((subsolar_lon_deg(0) - 180.0).abs() < 0.001); // 00:00 over 180
        assert!((subsolar_lon_deg(180) + 90.0).abs() < 0.001); // 18:00 over 90 W
    }

    #[test]
    fn noon_overhead_at_the_subsolar_point() {
        // On the equinox, at 12:00 UTC, the Sun is overhead at 0 N, 0 E.
        let dec = declination_deg(81);
        let ss = subsolar_lon_deg(120);
        let cz = cos_zenith_q15(0, 0, dec, ss);
        assert!(cz > 32_000, "near overhead: {cz}");
        assert!(is_day(cz));
        // At the same moment it is the middle of the night at 0 N, 180 E.
        let cz = cos_zenith_q15(0, 180_000_000, dec, ss);
        assert!(cz < -32_000, "deep night: {cz}");
        assert!(!is_day(cz));
    }

    #[test]
    fn midsummer_sun_is_up_at_the_north_pole() {
        let dec = declination_deg(172); // +23.44
        let ss = subsolar_lon_deg(120);
        let cz = cos_zenith_q15(90_000_000, 0, dec, ss);
        assert!(is_day(cz), "polar day");
        // And down at the south pole.
        assert!(!is_day(cos_zenith_q15(-90_000_000, 0, dec, ss)));
    }

    #[test]
    fn unix_to_day_and_hour() {
        // 2000-01-01 00:00:00 UTC = 946_684_800.
        assert_eq!(from_unix(946_684_800), (1, 0));
        // 2000-03-01 12:30 UTC: 2000 is a leap year, so day 61.
        // 946_684_800 + 60*86400 + 12*3600 + 30*60 = 951_913_800.
        let (doy, h) = from_unix(951_913_800);
        assert_eq!(doy, 61);
        assert_eq!(h, 125); // 12.5 h -> tenths 125
                            // 2021-12-31 23:00 UTC -> day 365, hour 230.
                            // 1_640_991_600.
        let (doy, h) = from_unix(1_640_991_600);
        assert_eq!(doy, 365);
        assert_eq!(h, 230);
    }
}
