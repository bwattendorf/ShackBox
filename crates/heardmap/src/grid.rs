//! Maidenhead locators (2, 4, 6 or 8 characters) to a position in
//! microdegrees (degrees x 1,000,000, north and east positive).
//!
//! The middle of the cell is returned, so a 4-character grid lands in the
//! centre of its square and a 6-character one in the centre of its
//! subsquare. Worked in 1/2400 degree units so every cell edge is a whole
//! number (lon cells 20, 2, 1/12, 1/120 degree; lat cells 10, 1, 1/24,
//! 1/240), the same scheme the firmware's other grid code uses.

/// Longitude cell sizes per pair, in 1/2400 degree.
const LON_CELL: [i64; 4] = [48_000, 4_800, 200, 20];
/// Latitude cell sizes per pair, in 1/2400 degree.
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
        && g.chunks(2).enumerate().all(|(i, p)| {
            matches!(
                (pair_value(i, p[0]), pair_value(i, p[1])),
                (Some(_), Some(_))
            )
        })
}

fn units_to_e6(u: i64) -> i32 {
    // u / 2400 degree = u * 1_000_000 / 2400 = u * 1250 / 3, rounded.
    let n = u * 1250;
    let r = if n >= 0 { (n + 1) / 3 } else { (n - 1) / 3 };
    // |u| <= 180 * 2400, so this is within +-180e6.
    i32::try_from(r).unwrap_or(0)
}

/// The middle of a locator's cell as (lat, lon) in microdegrees, or `None`
/// if `g` is not a valid 2/4/6/8-character locator.
pub fn centre(g: &[u8]) -> Option<(i32, i32)> {
    if !valid(g) {
        return None;
    }
    let pairs = g.len() / 2;
    let (mut lon, mut lat) = (0i64, 0i64);
    for (i, p) in g.chunks(2).enumerate() {
        lon += pair_value(i, p[0])? * LON_CELL.get(i)?;
        lat += pair_value(i, p[1])? * LAT_CELL.get(i)?;
    }
    lon += LON_CELL.get(pairs - 1)? / 2 - 180 * 2400;
    lat += LAT_CELL.get(pairs - 1)? / 2 - 90 * 2400;
    Some((units_to_e6(lat), units_to_e6(lon)))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn four_char_squares() {
        // FN31: 72..74 W, 41..42 N, middle 73 W 41.5 N.
        assert_eq!(centre(b"FN31"), Some((41_500_000, -73_000_000)));
        assert_eq!(centre(b"fn31"), Some((41_500_000, -73_000_000)));
        // JJ00: field and square at 0,0 -> middle 1 E, 0.5 N.
        assert_eq!(centre(b"JJ00"), Some((500_000, 1_000_000)));
        // AA: 180 W..160 W, 90 S..80 S.
        assert_eq!(centre(b"AA"), Some((-85_000_000, -170_000_000)));
    }

    #[test]
    fn six_char_subsquares_are_inside_the_square() {
        let (sqla, sqlo) = centre(b"FN31").unwrap();
        let (ssla, sslo) = centre(b"FN31pr").unwrap();
        // The subsquare centre sits within half a square of the square
        // centre (square is 1 deg lat x 2 deg lon).
        assert!((ssla - sqla).abs() <= 500_000);
        assert!((sslo - sqlo).abs() <= 1_000_000);
        // RR99xx far corner stays on the globe.
        let (la, lo) = centre(b"RR99xx").unwrap();
        assert!((-90_000_000..=90_000_000).contains(&la));
        assert!((-180_000_000..=180_000_000).contains(&lo));
    }

    #[test]
    fn rejects_bad_grids() {
        for g in [
            &b""[..],
            b"F",
            b"FN3",
            b"SN31",
            b"FN3a",
            b"FN31py",
            b"FN31pr0",
            b"F131",
            b"0011",
        ] {
            assert!(centre(g).is_none(), "{:?}", core::str::from_utf8(g));
        }
    }
}
