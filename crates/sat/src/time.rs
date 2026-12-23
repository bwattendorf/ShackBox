//! Time: civil dates, Unix time and sidereal time.
//!
//! Times are kept as Unix milliseconds (`i64`, UTC, leap seconds ignored as
//! Unix time does) at the edges and as fractional days since 1970-01-01
//! (`f64`) inside. An `f64` day count near 20,000 resolves about 0.3 µs.
//! UT1 is taken equal to UTC: the difference is under 0.9 s, which moves the
//! Earth under a satellite by at most about 0.4 km at the equator (well
//! under the accuracy of SGP4 itself).

use core::f64::consts::TAU;

/// Julian date of 1970-01-01 00:00 UTC.
pub const JD_UNIX_EPOCH: f64 = 2_440_587.5;
pub const MS_PER_DAY: f64 = 86_400_000.0;

/// Days from 1970-01-01 to the given proleptic Gregorian date
/// (the well-known "days from civil" construction of the Gregorian
/// calendar's 400-year cycle, starting the year in March).
pub fn days_from_civil(y: i32, m: u32, d: u32) -> i32 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = if y >= 0 { y } else { y - 399 } / 400;
    let yoe = y - era * 400;
    let mp = (m as i32 + 9) % 12;
    let doy = (153 * mp + 2) / 5 + d as i32 - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146_097 + doe - 719_468
}

/// Unix milliseconds to fractional days since 1970-01-01.
pub fn unix_ms_to_days(ms: i64) -> f64 {
    // Split so the fraction keeps full precision.
    let d = ms.div_euclid(86_400_000);
    let r = ms.rem_euclid(86_400_000);
    d as f64 + r as f64 / MS_PER_DAY
}

/// Fractional days since 1970 to Unix milliseconds (rounded).
pub fn days_to_unix_ms(days: f64) -> i64 {
    libm::round(days * MS_PER_DAY) as i64
}

/// Greenwich mean sidereal time, radians 0..2π, for days since 1970 (UT1).
///
/// IAU 1982 GMST polynomial (Aoki et al. 1982), as used with SGP4 in
/// Vallado et al. 2006: seconds of time
/// 67310.54841 + (876600 h + 8640184.812866) T + 0.093104 T² − 6.2e-6 T³,
/// T in Julian centuries of UT1 from J2000.0.
pub fn gmst(days_since_1970: f64) -> f64 {
    let t = (days_since_1970 + JD_UNIX_EPOCH - 2_451_545.0) / 36_525.0;
    let secs = -6.2e-6 * t * t * t
        + 0.093_104 * t * t
        + (876_600.0 * 3600.0 + 8_640_184.812_866) * t
        + 67_310.548_41;
    // 240 seconds of time per degree.
    let g = libm::fmod(secs * (TAU / 86_400.0), TAU);
    if g < 0.0 {
        g + TAU
    } else {
        g
    }
}
