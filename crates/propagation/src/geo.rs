//! Great-circle geometry between two positions: path length and the
//! mid-point. Standard spherical trigonometry (the haversine formula and
//! the great-circle mid-point); nothing here is taken from any code.
//!
//! Positions come in as integer micro-degrees; the trig runs in `f64`
//! through `libm`, as the sibling great-circle code in `crates/aprs`
//! (`radar.rs`) and `crates/sat` does, and the results come back as
//! integers (kilometres, micro-degrees). No value crosses the C interface
//! as a float.

use crate::grid::Point;
use core::f64::consts::PI;
use libm::{asin, atan2, cos, round, sin, sqrt};

/// Mean Earth radius in kilometres (IUGG mean).
pub const EARTH_KM: f64 = 6371.0;

/// Degrees to radians.
fn rad(deg: f64) -> f64 {
    deg * PI / 180.0
}

/// A position's latitude and longitude in degrees.
fn deg(p: Point) -> (f64, f64) {
    (f64::from(p.lat_e6) / 1e6, f64::from(p.lon_e6) / 1e6)
}

/// The great-circle (short-path) distance between two points, kilometres,
/// rounded to the nearest kilometre. The long path is
/// [`HALF_CIRCUMFERENCE_KM`] times two minus this.
pub fn distance_km(a: Point, b: Point) -> u32 {
    let (la1, lo1) = deg(a);
    let (la2, lo2) = deg(b);
    let (la1, lo1, la2, lo2) = (rad(la1), rad(lo1), rad(la2), rad(lo2));
    let dlat = la2 - la1;
    let dlon = lo2 - lo1;
    let sh_lat = sin(dlat / 2.0);
    let sh_lon = sin(dlon / 2.0);
    let h = sh_lat * sh_lat + cos(la1) * cos(la2) * sh_lon * sh_lon;
    let c = 2.0 * asin(sqrt(h.clamp(0.0, 1.0)));
    (EARTH_KM * c + 0.5) as u32
}

/// Half the Earth's great-circle circumference, kilometres: the longest a
/// short path can be.
pub const HALF_CIRCUMFERENCE_KM: u32 = 20_015; // pi * EARTH_KM, rounded

/// The long-path distance for a short-path distance, kilometres: the other
/// way round the great circle.
pub fn long_path_km(short_km: u32) -> u32 {
    (2 * HALF_CIRCUMFERENCE_KM).saturating_sub(short_km)
}

/// The great-circle mid-point of the short path between two points, as
/// micro-degrees. For two nearly-antipodal points the mid-point is not
/// well defined; the formula still returns a point on the great circle.
pub fn midpoint(a: Point, b: Point) -> Point {
    let (la1, lo1) = deg(a);
    let (la2, lo2) = deg(b);
    let (la1, lo1, la2, lo2) = (rad(la1), rad(lo1), rad(la2), rad(lo2));
    let dlon = lo2 - lo1;
    let bx = cos(la2) * cos(dlon);
    let by = cos(la2) * sin(dlon);
    let lat = atan2(
        sin(la1) + sin(la2),
        sqrt((cos(la1) + bx) * (cos(la1) + bx) + by * by),
    );
    let lon = lo1 + atan2(by, cos(la1) + bx);
    let lat_deg = lat * 180.0 / PI;
    let mut lon_deg = lon * 180.0 / PI;
    // Normalise longitude to -180..180.
    while lon_deg > 180.0 {
        lon_deg -= 360.0;
    }
    while lon_deg < -180.0 {
        lon_deg += 360.0;
    }
    Point {
        lat_e6: round(lat_deg * 1e6) as i32,
        lon_e6: round(lon_deg * 1e6) as i32,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::grid::to_point;

    fn pt(lat: f64, lon: f64) -> Point {
        Point {
            lat_e6: (lat * 1e6) as i32,
            lon_e6: (lon * 1e6) as i32,
        }
    }

    // Worked examples: distances computed independently from the haversine
    // formula (the same values crates/aprs/src/radar.rs tests use).
    #[test]
    fn known_city_pairs() {
        let boston = pt(42.3601, -71.0589);
        let new_york = pt(40.7128, -74.0060);
        let d = distance_km(boston, new_york);
        assert!((305..=308).contains(&d), "Boston-NY {d} km");

        let london = pt(51.5074, -0.1278);
        let paris = pt(48.8566, 2.3522);
        let d = distance_km(london, paris);
        assert!((342..=346).contains(&d), "London-Paris {d} km");

        // Antipodal-ish: Boston to Perth, Australia is a long haul.
        let perth = pt(-31.95, 115.86);
        let d = distance_km(boston, perth);
        assert!((18_000..=19_000).contains(&d), "Boston-Perth {d} km");
    }

    #[test]
    fn same_point_is_zero() {
        let p = to_point(b"FN42").unwrap();
        assert_eq!(distance_km(p, p), 0);
    }

    #[test]
    fn long_path_complements_short() {
        let a = pt(42.0, -71.0);
        let b = pt(-31.95, 115.86);
        let s = distance_km(a, b);
        let l = long_path_km(s);
        assert!(l > s);
        // The two together are one full circumference (within rounding).
        let full = i64::from(s) + i64::from(l);
        assert!((full - 2 * i64::from(HALF_CIRCUMFERENCE_KM)).abs() <= 1);
    }

    #[test]
    fn midpoint_on_a_meridian() {
        // Two points on the same meridian: the mid-point is the mean
        // latitude, same longitude.
        let a = pt(20.0, 10.0);
        let b = pt(40.0, 10.0);
        let m = midpoint(a, b);
        assert!((m.lat_e6 - 30_000_000).abs() < 50_000);
        assert!((m.lon_e6 - 10_000_000).abs() < 50_000);
    }

    #[test]
    fn midpoint_is_about_equidistant() {
        let a = pt(42.36, -71.06);
        let b = pt(51.51, -0.13);
        let m = midpoint(a, b);
        let da = distance_km(a, m);
        let db = distance_km(m, b);
        let diff = (i64::from(da) - i64::from(db)).abs();
        assert!(diff <= 2, "{da} vs {db}");
    }
}
