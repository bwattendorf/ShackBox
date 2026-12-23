//! Maidenhead locators to positions (the centre of the square), for
//! gateways listed with a grid but no latitude and longitude.

/// Centre of a 2-, 4-, 6- or 8-character locator in 1e-7 degrees
/// (latitude, longitude), or `None` if it is not a locator.
pub fn center_e7(g: &[u8]) -> Option<(i32, i32)> {
    if g.is_empty() || !g.len().is_multiple_of(2) || g.len() > 8 {
        return None;
    }
    // work in units of 1e-7 degree * 240 so every step is a whole number
    // (subsquares are 1/24 degree of latitude, extended squares 1/240)
    const U: i64 = 240;
    let mut lon: i64 = -180 * 10_000_000 * U;
    let mut lat: i64 = -90 * 10_000_000 * U;
    // (longitude step, latitude step, characters allowed) per pair
    let steps: [(i64, i64, u8, u8); 4] = [
        (20 * 10_000_000 * U, 10 * 10_000_000 * U, b'A', b'R'),
        (2 * 10_000_000 * U, 10_000_000 * U, b'0', b'9'),
        (2 * 10_000_000 * U / 24, 10_000_000 * U / 24, b'A', b'X'),
        (2 * 10_000_000 * U / 240, 10_000_000 * U / 240, b'0', b'9'),
    ];
    let mut last = (0i64, 0i64);
    for (pair, &(dlon, dlat, lo, hi)) in g.chunks(2).zip(steps.iter()) {
        let a = pair.first()?.to_ascii_uppercase();
        let b = pair.get(1)?.to_ascii_uppercase();
        if !(lo..=hi).contains(&a) || !(lo..=hi).contains(&b) {
            return None;
        }
        lon += i64::from(a - lo) * dlon;
        lat += i64::from(b - lo) * dlat;
        last = (dlon, dlat);
    }
    lon += last.0 / 2;
    lat += last.1 / 2;
    Some(((lat / U) as i32, (lon / U) as i32))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn known_squares() {
        // FN31: 41..42 N, 74..72 W, centre 41.5 N 73 W
        assert_eq!(center_e7(b"FN31"), Some((415_000_000, -730_000_000)));
        // FN31pr: lon -74 + 15*(2/24) + 1/24 = -72.708333.., lat 41 + 17/24 + 1/48 = 41.729166..
        assert_eq!(center_e7(b"fn31pr"), Some((417_291_666, -727_083_333)));
        assert_eq!(center_e7(b"AA"), Some((-850_000_000, -1_700_000_000)));
        assert_eq!(center_e7(b"RR99XX99"), Some((899_979_166, 1_799_958_333)));
    }

    #[test]
    fn longer_locators_fall_inside_shorter() {
        let (la4, lo4) = center_e7(b"PK04").unwrap();
        let (la6, lo6) = center_e7(b"PK04QA").unwrap();
        assert!((la6 - la4).abs() <= 5_000_000 && (lo6 - lo4).abs() <= 10_000_000);
    }

    #[test]
    fn not_locators() {
        for g in [
            &b""[..],
            b"F",
            b"FN3",
            b"SN31",
            b"FNA1",
            b"FN31ZZ",
            b"FN31pr1",
            b"FN31pr123",
        ] {
            assert_eq!(center_e7(g), None, "{:?}", core::str::from_utf8(g));
        }
    }
}
