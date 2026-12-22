//! Maidenhead locator (4 or 6 characters) to a position, as the centre of
//! the cell, in millionths of a degree (north and east positive).
//!
//! The locator system (fields A-R of 20 deg lon by 10 deg lat, squares 0-9
//! of 2 deg by 1 deg, subsquares a-x of 5 by 2.5 arc-minutes) is the long
//! established amateur grid; the maths here is the plain definition, not
//! taken from any code. This crate keeps its own small parser so it does
//! not pull in a whole spotting crate for it.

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

/// The centre of the cell a 4- or 6-character locator names, or `None` if
/// the locator is not a valid length or holds a bad character.
///
/// Any letter case is accepted. A 4-character locator gives the centre of
/// its 2 deg by 1 deg square; 6 characters, the centre of the subsquare.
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

    // Micro-degrees of the south-west corner of the 2 deg by 1 deg square.
    let mut lon = -180_000_000 + f_lon * 20_000_000 + s_lon * 2_000_000;
    let mut lat = -90_000_000 + f_lat * 10_000_000 + s_lat * 1_000_000;

    if locator.len() == 6 {
        let ss_lon = sub(*locator.get(4)?)?;
        let ss_lat = sub(*locator.get(5)?)?;
        // Subsquare is 5 arc-min lon (83_333.3 micro-deg) by 2.5 arc-min
        // lat (41_666.7 micro-deg); move to its centre.
        lon += ss_lon * 83_333 + 41_667;
        lat += ss_lat * 41_667 + 20_833;
    } else {
        // Centre of the 2 deg by 1 deg square.
        lon += 1_000_000;
        lat += 500_000;
    }

    Some(Point {
        lat_e6: lat as i32,
        lon_e6: lon as i32,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn length_and_characters() {
        assert!(to_point(b"FN").is_none());
        assert!(to_point(b"FN4").is_none());
        assert!(to_point(b"FN420").is_none());
        assert!(to_point(b"SN42").is_none()); // field only A..R
        assert!(to_point(b"FN4X").is_none()); // square must be a digit
        assert!(to_point(b"FN42zz").is_none()); // subsquare only a..x
    }

    #[test]
    fn fn42_is_near_boston() {
        // FN42 is the square over eastern Massachusetts; its centre is
        // 42.5 N, 71 W (well-known example).
        let p = to_point(b"FN42").unwrap();
        assert_eq!(p.lat_e6, 42_500_000);
        assert_eq!(p.lon_e6, -71_000_000);
    }

    #[test]
    fn six_char_is_inside_the_four_char_square() {
        let four = to_point(b"FN42").unwrap();
        let six = to_point(b"FN42hn").unwrap();
        // Within half a square of the 4-char centre.
        assert!((six.lat_e6 - four.lat_e6).abs() <= 500_000);
        assert!((six.lon_e6 - four.lon_e6).abs() <= 1_000_000);
        // Case does not matter.
        assert_eq!(to_point(b"fn42HN").unwrap(), six);
    }

    #[test]
    fn corners_of_the_world() {
        // AA00 is the south-west corner cell; its centre is just inside
        // 90 S, 180 W.
        let aa = to_point(b"AA00").unwrap();
        assert_eq!(aa.lat_e6, -89_500_000);
        assert_eq!(aa.lon_e6, -179_000_000);
        // RR99 is the north-east corner cell.
        let rr = to_point(b"RR99").unwrap();
        assert_eq!(rr.lat_e6, 89_500_000);
        assert_eq!(rr.lon_e6, 179_000_000);
    }
}
