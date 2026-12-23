//! Maidenhead locators (2, 4, 6 or 8 characters: field A-R, square 0-9,
//! subsquare a-x, extended square 0-9) to and from positions in
//! microdegrees (degrees x 1,000,000, north and east positive).
//!
//! Positions are worked in 1/2400 degree units so every cell edge is a
//! whole number: longitude cells are 20, 2, 1/12 and 1/120 degree,
//! latitude cells 10, 1, 1/24 and 1/240.

/// The longitude and latitude sizes of each pair's cell, in 1/2400 degree.
const LON_CELL: [i64; 4] = [48_000, 4_800, 200, 20];
const LAT_CELL: [i64; 4] = [24_000, 2_400, 100, 10];

fn pair_value(i: usize, c: u8) -> Option<i64> {
    let c = c.to_ascii_uppercase();
    let v = match i {
        0 if (b'A'..=b'R').contains(&c) => c - b'A',
        2 if (b'A'..=b'X').contains(&c) => c - b'A',
        1 | 3 if c.is_ascii_digit() => c - b'0',
        _ => return None,
    };
    Some(i64::from(v))
}

/// True if `g` is a locator of 2, 4, 6 or 8 characters (any letter case).
pub fn valid(g: &[u8]) -> bool {
    matches!(g.len(), 2 | 4 | 6 | 8)
        && g.chunks(2)
            .enumerate()
            .all(|(i, p)| pair_value(i, p[0]).is_some() && pair_value(i, p[1]).is_some())
}

fn units_to_e6(u: i64) -> i32 {
    // u / 2400 degrees = u * 1_000_000 / 2400 = u * 1250 / 3, rounded.
    let n = u * 1250;
    let r = if n >= 0 { (n + 1) / 3 } else { (n - 1) / 3 };
    // |u| <= 180 * 2400, so this is within +-180e6.
    i32::try_from(r).unwrap_or(0)
}

/// The middle of a locator's cell as (lat, lon) in microdegrees; `None` if
/// it is not a valid locator.
pub fn centre(g: &[u8]) -> Option<(i32, i32)> {
    if !valid(g) {
        return None;
    }
    let (mut lon, mut lat) = (0i64, 0i64);
    let pairs = g.len() / 2;
    for (i, p) in g.chunks(2).enumerate() {
        lon += pair_value(i, p[0])? * LON_CELL[i];
        lat += pair_value(i, p[1])? * LAT_CELL[i];
    }
    lon += LON_CELL[pairs - 1] / 2 - 180 * 2400;
    lat += LAT_CELL[pairs - 1] / 2 - 90 * 2400;
    Some((units_to_e6(lat), units_to_e6(lon)))
}

/// The 6-character locator (`FN31pr` style: field and subsquare letters in
/// upper and lower case) of a position; `None` off the globe.
pub fn from_pos(lat_e6: i32, lon_e6: i32) -> Option<[u8; 6]> {
    if !(-90_000_000..=90_000_000).contains(&lat_e6)
        || !(-180_000_000..=180_000_000).contains(&lon_e6)
    {
        return None;
    }
    // To 1/2400 degree, floor, kept inside the last cell at +90 / +180.
    let to_units = |v: i32, half: i64| -> i64 {
        let n = (i64::from(v) * 3).div_euclid(1250);
        (n + half * 2400).clamp(0, 2 * half * 2400 - 1)
    };
    let lon = to_units(lon_e6, 180);
    let lat = to_units(lat_e6, 90);
    let digit =
        |u: i64, cell: i64, modulo: i64| -> u8 { u8::try_from((u / cell) % modulo).unwrap_or(0) };
    Some([
        b'A' + digit(lon, LON_CELL[0], 18),
        b'A' + digit(lat, LAT_CELL[0], 18),
        b'0' + digit(lon, LON_CELL[1], 10),
        b'0' + digit(lat, LAT_CELL[1], 10),
        b'a' + digit(lon, LON_CELL[2], 24),
        b'a' + digit(lat, LAT_CELL[2], 24),
    ])
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn centres_of_known_cells() {
        // FN31: 72..74 W, 41..42 N, middle 73 W 41.5 N.
        assert_eq!(centre(b"FN31"), Some((41_500_000, -73_000_000)));
        assert_eq!(centre(b"fn31"), Some((41_500_000, -73_000_000)));
        // JJ00: the field and square at 0, 0 (middle 1 E, 0.5 N).
        assert_eq!(centre(b"JJ00"), Some((500_000, 1_000_000)));
        // AA: 180 W..160 W, 90 S..80 S.
        assert_eq!(centre(b"AA"), Some((-85_000_000, -170_000_000)));
        // RR99xx: the far corner's last subsquare.
        let (la, lo) = centre(b"RR99xx").unwrap();
        assert_eq!((la, lo), (89_979_167, 179_958_333));
        // An extended square: FN31pr00 = the subsquare's south-west corner + half a 1/120 x 1/240 cell.
        let (sla, slo) = centre(b"FN31pr").unwrap();
        let (ela, elo) = centre(b"FN31pr00").unwrap();
        assert_eq!(ela, sla - 20_833 + 2_083);
        assert_eq!(elo, slo - 41_667 + 4_167);
    }

    #[test]
    fn invalid_locators() {
        for g in [
            &b""[..],
            b"F",
            b"FN3",
            b"SN31",
            b"FN3a",
            b"FN31py",
            b"FN31pr0",
            b"FN31pr0a",
            b"FN31prab",
            b"F131",
        ] {
            assert!(centre(g).is_none(), "{:?}", core::str::from_utf8(g));
        }
    }

    #[test]
    fn round_trip_through_every_subsquare_centre() {
        for f0 in 0..18u8 {
            for f1 in 0..18u8 {
                for s in [0u8, 5, 9] {
                    for ss in [0u8, 11, 23] {
                        let g = [
                            b'A' + f0,
                            b'A' + f1,
                            b'0' + s,
                            b'0' + (9 - s),
                            b'a' + ss,
                            b'a' + (23 - ss),
                        ];
                        let (la, lo) = centre(&g).unwrap();
                        assert_eq!(from_pos(la, lo), Some(g), "{:?}", core::str::from_utf8(&g));
                    }
                }
            }
        }
    }

    #[test]
    fn edges_and_off_globe() {
        assert_eq!(&from_pos(90_000_000, 180_000_000).unwrap(), b"RR99xx");
        assert_eq!(&from_pos(-90_000_000, -180_000_000).unwrap(), b"AA00aa");
        assert_eq!(&from_pos(0, 0).unwrap(), b"JJ00aa");
        assert_eq!(&from_pos(-1, -1).unwrap(), b"II99xx");
        assert!(from_pos(90_000_001, 0).is_none());
        assert!(from_pos(0, -180_000_001).is_none());
    }
}
