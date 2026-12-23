//! Great-circle distance and initial bearing between two positions in
//! microdegrees, as integer metres and integer degrees true.
//!
//! The same haversine the firmware's radar uses, output as whole numbers
//! so nothing floating crosses the C interface.

/// Mean Earth radius, metres (IUGG R1).
const EARTH_R_M: f64 = 6_371_008.8;

/// Great-circle distance (metres, rounded) and initial bearing (degrees
/// true, 0..=359) from `a` to `b`, both in microdegrees.
pub fn distance_bearing_e6(
    a_lat_e6: i32,
    a_lon_e6: i32,
    b_lat_e6: i32,
    b_lon_e6: i32,
) -> (u32, u16) {
    let p1 = (f64::from(a_lat_e6) / 1e6).to_radians();
    let p2 = (f64::from(b_lat_e6) / 1e6).to_radians();
    let dp = p2 - p1;
    let dl = (f64::from(b_lon_e6) / 1e6 - f64::from(a_lon_e6) / 1e6).to_radians();

    let sdp = libm::sin(dp / 2.0);
    let sdl = libm::sin(dl / 2.0);
    let h = sdp * sdp + libm::cos(p1) * libm::cos(p2) * sdl * sdl;
    let h = h.clamp(0.0, 1.0);
    let d_m = 2.0 * EARTH_R_M * libm::atan2(libm::sqrt(h), libm::sqrt(1.0 - h));

    let y = libm::sin(dl) * libm::cos(p2);
    let x = libm::cos(p1) * libm::sin(p2) - libm::sin(p1) * libm::cos(p2) * libm::cos(dl);
    let mut b = libm::atan2(y, x).to_degrees();
    if b < 0.0 {
        b += 360.0;
    }

    let d = libm::round(d_m);
    let dist = if d.is_finite() && d >= 0.0 && d <= f64::from(u32::MAX) {
        d as u32
    } else {
        0
    };
    let bearing = (libm::round(b) as i64).rem_euclid(360) as u16;
    (dist, bearing)
}

#[cfg(test)]
mod tests {
    use super::*;

    // Independently computed great-circle pairs (geographiclib / the
    // haversine by hand); allow a small tolerance for rounding and the
    // grid-centre positions.
    #[test]
    fn known_pairs() {
        // Boston ~FN42 to New York ~FN30: about 300 km, bearing ~ SW.
        let (d, b) = distance_bearing_e6(42_375_000, -71_050_000, 40_750_000, -73_980_000);
        assert!((280_000..=320_000).contains(&d), "d={d}");
        assert!((225..=245).contains(&b), "b={b}");

        // London to Paris: ~343 km, bearing ~ 148 deg.
        let (d, b) = distance_bearing_e6(51_507_000, -127_000, 48_857_000, 2_352_000);
        assert!((335_000..=350_000).contains(&d), "d={d}");
        assert!((140..=156).contains(&b), "b={b}");
    }

    #[test]
    fn same_point_is_zero() {
        let (d, _) = distance_bearing_e6(10_000_000, 20_000_000, 10_000_000, 20_000_000);
        assert_eq!(d, 0);
    }

    #[test]
    fn antipode_is_about_half_circumference() {
        let (d, _) = distance_bearing_e6(0, 0, 0, 180_000_000);
        // Half the Earth's great circle ~ 20,015 km.
        assert!((19_900_000..=20_100_000).contains(&d), "d={d}");
    }

    #[test]
    fn bearing_is_always_in_range() {
        for &(la, lo) in &[
            (10_000_000, 10_000_000),
            (-45_000_000, 170_000_000),
            (80_000_000, -179_000_000),
        ] {
            let (_, b) = distance_bearing_e6(0, 0, la, lo);
            assert!(b < 360);
        }
    }
}
