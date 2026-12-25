//! Maidenhead locator parsing and great-circle geometry: the centre of a
//! 4- or 6-character locator as micro-degrees, the short-path distance in
//! kilometres, and the initial bearing in whole degrees.
//!
//! The locator definition (fields A-R, squares 0-9, subsquares a-x) and
//! the spherical formulae (haversine for the distance, the standard
//! initial-bearing formula) are the plain published maths, not taken from
//! any code. The trig runs in `f64` through `libm`, as the sibling
//! great-circle code in `crates/propagation` and `crates/aprs` does; the
//! results come back as integers and no `f64` crosses the C interface.

use core::f64::consts::PI;
use libm::{asin, atan2, cos, round, sin, sqrt};

/// Mean Earth radius in kilometres (IUGG mean), as `crates/propagation`.
pub const EARTH_KM: f64 = 6371.0;

/// A position in millionths of a degree (north and east positive).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Point {
    pub lat_e6: i32,
    pub lon_e6: i32,
}

impl Point {
    pub const fn new(lat_e6: i32, lon_e6: i32) -> Point {
        Point { lat_e6, lon_e6 }
    }
}

fn rad(deg: f64) -> f64 {
    deg * PI / 180.0
}

fn deg(p: Point) -> (f64, f64) {
    (f64::from(p.lat_e6) / 1e6, f64::from(p.lon_e6) / 1e6)
}

/// The centre of the cell a 4- or 6-character locator names, or `None` for
/// a bad length or character. Any letter case is accepted.
pub fn to_point(locator: &[u8]) -> Option<Point> {
    if locator.len() != 4 && locator.len() != 6 {
        return None;
    }
    let field = |c: u8| -> Option<i64> {
        let u = c.to_ascii_uppercase();
        (b'A'..=b'R').contains(&u).then(|| i64::from(u - b'A'))
    };
    let digit = |c: u8| -> Option<i64> { c.is_ascii_digit().then(|| i64::from(c - b'0')) };
    let sub = |c: u8| -> Option<i64> {
        let l = c.to_ascii_lowercase();
        (b'a'..=b'x').contains(&l).then(|| i64::from(l - b'a'))
    };

    let f_lon = field(*locator.first()?)?;
    let f_lat = field(*locator.get(1)?)?;
    let s_lon = digit(*locator.get(2)?)?;
    let s_lat = digit(*locator.get(3)?)?;

    // South-west corner of the 2 deg by 1 deg square, micro-degrees.
    let mut lon = -180_000_000 + f_lon * 20_000_000 + s_lon * 2_000_000;
    let mut lat = -90_000_000 + f_lat * 10_000_000 + s_lat * 1_000_000;

    if locator.len() == 6 {
        let ss_lon = sub(*locator.get(4)?)?;
        let ss_lat = sub(*locator.get(5)?)?;
        // Subsquare: 5 arc-min lon (83_333.3 micro-deg) by 2.5 arc-min lat
        // (41_666.7 micro-deg); move to its centre.
        lon += ss_lon * 83_333 + 41_667;
        lat += ss_lat * 41_667 + 20_833;
    } else {
        lon += 1_000_000;
        lat += 500_000;
    }

    Some(Point {
        lat_e6: lat as i32,
        lon_e6: lon as i32,
    })
}

/// The great-circle (short-path) distance between two points, kilometres,
/// rounded to the nearest kilometre (haversine).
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

/// The initial great-circle bearing from `from` to `to`, whole degrees
/// 0..=359 (0 = true north, 90 = east). When the two points coincide the
/// bearing is not defined; this returns 0.
pub fn bearing_deg(from: Point, to: Point) -> u16 {
    let (la1, lo1) = deg(from);
    let (la2, lo2) = deg(to);
    let (la1, la2) = (rad(la1), rad(la2));
    let dlon = rad(lo2 - lo1);
    let y = sin(dlon) * cos(la2);
    let x = cos(la1) * sin(la2) - sin(la1) * cos(la2) * cos(dlon);
    let mut b = atan2(y, x) * 180.0 / PI;
    // Normalise to 0..360 and round.
    if b < 0.0 {
        b += 360.0;
    }
    let r = round(b) as i64;
    (r.rem_euclid(360)) as u16
}

#[cfg(test)]
mod tests {
    use super::*;

    fn pt(lat: f64, lon: f64) -> Point {
        Point {
            lat_e6: (lat * 1e6) as i32,
            lon_e6: (lon * 1e6) as i32,
        }
    }

    #[test]
    fn grid_length_and_characters() {
        assert!(to_point(b"FN").is_none());
        assert!(to_point(b"FN4").is_none());
        assert!(to_point(b"FN420").is_none());
        assert!(to_point(b"SN42").is_none());
        assert!(to_point(b"FN4X").is_none());
        assert!(to_point(b"FN42zz").is_none());
    }

    #[test]
    fn fn42_is_near_boston() {
        let p = to_point(b"FN42").unwrap();
        assert_eq!(p.lat_e6, 42_500_000);
        assert_eq!(p.lon_e6, -71_000_000);
        // Case does not matter.
        assert_eq!(to_point(b"fn42"), to_point(b"FN42"));
    }

    #[test]
    fn distance_known_pairs() {
        // Same independently-computed values crates/propagation uses.
        let boston = pt(42.3601, -71.0589);
        let new_york = pt(40.7128, -74.0060);
        assert!((305..=308).contains(&distance_km(boston, new_york)));
        let london = pt(51.5074, -0.1278);
        let paris = pt(48.8566, 2.3522);
        assert!((342..=346).contains(&distance_km(london, paris)));
        assert_eq!(distance_km(boston, boston), 0);
    }

    #[test]
    fn bearing_cardinals() {
        let origin = pt(0.0, 0.0);
        // Due north and due south along a meridian.
        assert_eq!(bearing_deg(origin, pt(10.0, 0.0)), 0);
        assert_eq!(bearing_deg(origin, pt(-10.0, 0.0)), 180);
        // Due east and due west along the equator.
        assert_eq!(bearing_deg(origin, pt(0.0, 10.0)), 90);
        assert_eq!(bearing_deg(origin, pt(0.0, -10.0)), 270);
    }

    #[test]
    fn bearing_london_to_paris_is_southeast() {
        // London -> Paris initial bearing is about 148 deg (as the
        // radar tests in crates/aprs independently note).
        let london = pt(51.5074, -0.1278);
        let paris = pt(48.8566, 2.3522);
        let b = bearing_deg(london, paris);
        assert!((143..=153).contains(&b), "London->Paris bearing {b}");
    }

    #[test]
    fn bearing_is_in_range_and_reverses() {
        let a = pt(42.5, -71.0);
        let b = pt(60.18, 24.83);
        let f = bearing_deg(a, b);
        let r = bearing_deg(b, a);
        assert!(f < 360 && r < 360);
        // Forward is roughly north-east from Boston to Finland.
        assert!((20..=70).contains(&f), "Boston->Espoo bearing {f}");
    }
}
