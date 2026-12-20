//! Maidenhead locators: checking the operator's, and making one from a
//! GPS position (used only when the operator picks "from GPS").

/// A locator of 4 or 6 characters, normalised as `FN42` / `FN42hn`.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Grid {
    b: [u8; 6],
    n: u8,
}

impl Grid {
    /// No locator.
    pub const NONE: Grid = Grid { b: [0; 6], n: 0 };

    /// Check and normalise a 4- or 6-character locator (any case).
    pub fn parse(s: &str) -> Option<Grid> {
        let s = s.as_bytes();
        if s.len() != 4 && s.len() != 6 {
            return None;
        }
        let mut b = [0u8; 6];
        for (i, c) in s.iter().enumerate() {
            let v = match i {
                0 | 1 => {
                    let u = c.to_ascii_uppercase();
                    (b'A'..=b'R').contains(&u).then_some(u)
                }
                2 | 3 => c.is_ascii_digit().then_some(*c),
                _ => {
                    let l = c.to_ascii_lowercase();
                    (b'a'..=b'x').contains(&l).then_some(l)
                }
            }?;
            *b.get_mut(i)? = v;
        }
        Some(Grid {
            b,
            n: s.len() as u8,
        })
    }

    /// The locator text ("" for none).
    pub fn as_str(&self) -> &str {
        let n = usize::from(self.n).min(6);
        self.b
            .get(..n)
            .and_then(|b| core::str::from_utf8(b).ok())
            .unwrap_or("")
    }

    /// Is there a locator?
    pub fn is_some(&self) -> bool {
        self.n != 0
    }
}

/// The locator (4 or 6 characters) of a position in millionths of a
/// degree (north and east positive). `None` for a bad position or length.
pub fn from_e6(lat_e6: i32, lon_e6: i32, chars: u8) -> Option<Grid> {
    if chars != 4 && chars != 6 {
        return None;
    }
    if !(-90_000_000..=90_000_000).contains(&lat_e6)
        || !(-180_000_000..=180_000_000).contains(&lon_e6)
    {
        return None;
    }
    // the north pole and 180 degrees east fall in the last square
    let lon = i64::from(lon_e6 + 180_000_000).min(359_999_999);
    let lat = i64::from(lat_e6 + 90_000_000).min(179_999_999);
    let lon_field = lon / 20_000_000;
    let lon_sq = (lon % 20_000_000) / 2_000_000;
    let lon_sub = (lon % 2_000_000) * 24 / 2_000_000;
    let lat_field = lat / 10_000_000;
    let lat_sq = (lat % 10_000_000) / 1_000_000;
    let lat_sub = (lat % 1_000_000) * 24 / 1_000_000;
    // all values are small and non-negative here
    let b = [
        b'A' + lon_field as u8,
        b'A' + lat_field as u8,
        b'0' + lon_sq as u8,
        b'0' + lat_sq as u8,
        b'a' + lon_sub as u8,
        b'a' + lat_sub as u8,
    ];
    Some(Grid { b, n: chars })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parse_normalises_and_refuses() {
        assert_eq!(Grid::parse("fn42HN").map(|g| g.as_str().len()), Some(6));
        assert_eq!(Grid::parse("fn42HN").unwrap().as_str(), "FN42hn");
        assert_eq!(Grid::parse("FN42").unwrap().as_str(), "FN42");
        for bad in [
            "", "FN4", "FN42h", "SN42", "FNA2", "FN42hy", "FN42hn1", "FN42 n",
        ] {
            assert!(Grid::parse(bad).is_none(), "{bad}");
        }
    }

    #[test]
    fn positions_land_in_their_square() {
        // made-up test positions, computed by hand from the grid rules:
        // 42.36 N 71.06 W: lon 108.94 -> F, 4, l; lat 132.36 -> N, 2, i
        assert_eq!(
            from_e6(42_360_000, -71_060_000, 6).unwrap().as_str(),
            "FN42li"
        );
        assert_eq!(
            from_e6(42_360_000, -71_060_000, 4).unwrap().as_str(),
            "FN42"
        );
        // corners
        assert_eq!(
            from_e6(-90_000_000, -180_000_000, 6).unwrap().as_str(),
            "AA00aa"
        );
        assert_eq!(
            from_e6(90_000_000, 180_000_000, 6).unwrap().as_str(),
            "RR99xx"
        );
        assert!(from_e6(90_000_001, 0, 6).is_none());
        assert!(from_e6(0, 0, 5).is_none());
    }

    #[test]
    fn every_generated_grid_parses_back() {
        let mut lat = -90_000_000i32;
        while lat <= 90_000_000 {
            let mut lon = -180_000_000i32;
            while lon <= 180_000_000 {
                let g = from_e6(lat, lon, 6).unwrap();
                assert_eq!(Grid::parse(g.as_str()), Some(g));
                lon += 7_123_457;
            }
            lat += 3_456_789;
        }
    }
}
