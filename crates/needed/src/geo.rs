//! Great-circle-ish distance for the location rules (WAS "within 50 miles",
//! VUCC "within 200 km"), in integers only.
//!
//! An equirectangular approximation with an integer cosine table is plenty:
//! the awards only ask whether two of our own operating positions are
//! within a small circle, far from the poles and over short distances.

/// A position in microdegrees. `known` false means "no position": the
/// location rule then passes (we cannot say it is outside).
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Loc {
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub known: bool,
}

impl Loc {
    pub const fn new() -> Self {
        Loc {
            lat_e6: 0,
            lon_e6: 0,
            known: false,
        }
    }

    pub const fn at(lat_e6: i32, lon_e6: i32) -> Self {
        Loc {
            lat_e6,
            lon_e6,
            known: true,
        }
    }
}

/// cos(0°,5°,...,90°) scaled by 4096.
const COS: [i64; 19] = [
    4096, 4080, 4034, 3956, 3849, 3712, 3547, 3355, 3138, 2896, 2633, 2349, 2048, 1731, 1401, 1060,
    711, 357, 0,
];

/// cos(latitude) * 4096, latitude in microdegrees, linear between the
/// 5° table steps. Clamped to 0..=90°.
fn cos4096(lat_e6: i32) -> i64 {
    let deg = (lat_e6.unsigned_abs() / 1_000_000).min(90) as usize;
    let frac = (lat_e6.unsigned_abs() % 1_000_000) as i64;
    let lo = deg / 5;
    if lo >= 18 {
        return 0;
    }
    let a = COS[lo];
    let b = COS[lo + 1];
    // position within the 5° step, in microdegrees 0..5_000_000
    let step = (deg % 5) as i64 * 1_000_000 + frac;
    a + (b - a) * step / 5_000_000
}

/// Integer square root of a non-negative value.
fn isqrt(n: u64) -> u64 {
    if n == 0 {
        return 0;
    }
    let mut x = n;
    let mut y = x.div_ceil(2);
    while y < x {
        x = y;
        y = (x + n / x) / 2;
    }
    x
}

/// Distance between two positions in metres (approximate).
pub fn dist_m(a: Loc, b: Loc) -> u64 {
    // metres per microdegree of latitude ~= 0.111195 m; keep it as a
    // rational (111195 / 1_000_000) to stay in integers.
    let dlat = (a.lat_e6 as i64) - (b.lat_e6 as i64);
    let mut dlon = (a.lon_e6 as i64) - (b.lon_e6 as i64);
    // shortest way round the globe
    let full = 360_000_000i64;
    if dlon > full / 2 {
        dlon -= full;
    } else if dlon < -full / 2 {
        dlon += full;
    }
    let midlat = (a.lat_e6 / 2) + (b.lat_e6 / 2);
    let y = dlat * 111_195 / 1_000_000;
    // dlon scaled by cos(lat)
    let x = dlon * 111_195 / 1_000_000 * cos4096(midlat) / 4096;
    isqrt((x * x + y * y) as u64)
}

/// Are two positions within `metres` of each other? An unknown position
/// counts as within (we cannot prove it is outside).
pub fn within(a: Loc, b: Loc, metres: u64) -> bool {
    if !a.known || !b.known {
        return true;
    }
    dist_m(a, b) <= metres
}

/// 50 statute miles in metres (WAS).
pub const MILES_50: u64 = 80_467;
/// 200 kilometres in metres (VUCC).
pub const KM_200: u64 = 200_000;

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn same_point_is_zero() {
        let p = Loc::at(41_700_000, -71_500_000);
        assert_eq!(dist_m(p, p), 0);
        assert!(within(p, p, 1));
    }

    #[test]
    fn unknown_passes() {
        let p = Loc::at(41_000_000, -71_000_000);
        assert!(within(p, Loc::new(), MILES_50));
        assert!(within(Loc::new(), p, MILES_50));
    }

    #[test]
    fn about_one_degree_lat_is_111_km() {
        let a = Loc::at(41_000_000, -71_000_000);
        let b = Loc::at(42_000_000, -71_000_000);
        let d = dist_m(a, b);
        assert!((110_000..=112_500).contains(&d), "d = {d}");
    }

    #[test]
    fn one_twenty_miles_is_outside_fifty() {
        // ~120 miles ~= 193 km, roughly 1.7° of latitude.
        let home = Loc::at(41_700_000, -71_500_000);
        let away = Loc::at(44_200_000, -71_500_000); // 2.5° north ~= 278 km
        assert!(!within(home, away, MILES_50));
        assert!(within(home, home, MILES_50));
    }
}
