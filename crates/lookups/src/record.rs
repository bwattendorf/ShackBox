//! What a lookup gives: the few fields the radio shows and maps. Only
//! these are kept from an answer; the street address, e-mail, birth year,
//! pictures and the rest are never read out of it, so they can never
//! reach the card, the screen or a log.

use crate::text::Text;

/// A position in millionths of a degree (north and east positive).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Pos {
    pub lat_e6: i32,
    pub lon_e6: i32,
}

/// A station's callbook record (QRZ, HamQTH), a DMR user (RadioID) or an
/// APRS station's place (aprs.fi), in one shape for the screen and the
/// card cache. Empty text and `None` mean "not given".
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct CallRecord {
    pub call: Text<12>,
    /// The name as the station shows it (first and last, or a nickname).
    pub name: Text<40>,
    /// Town or QTH.
    pub qth: Text<32>,
    /// State or province.
    pub state: Text<16>,
    /// Country (the DXCC entity's name where the service gives it).
    pub country: Text<32>,
    /// Maidenhead locator, 4 to 8 characters, upper-cased square letters.
    pub grid: Text<8>,
    pub pos: Option<Pos>,
    /// ADIF DXCC entity number, 0 if not given.
    pub dxcc: u16,
    /// CQ and ITU zones, 0 if not given.
    pub cq: u8,
    pub itu: u8,
    /// DMR ID (RadioID), 0 if none.
    pub dmr_id: u32,
}

/// One user from RadioID.
pub type DmrUser = CallRecord;

/// An APRS station's last position from aprs.fi (`what=loc`).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct AprsLoc {
    pub name: Text<12>,
    /// When the position was first heard and last heard (Unix seconds).
    pub time: u32,
    pub lasttime: u32,
    pub pos: Pos,
    /// Course in degrees, speed in tenths of km/h, altitude in metres:
    /// None when aprs.fi had none.
    pub course: Option<u16>,
    pub speed_kmh_x10: Option<u32>,
    pub alt_m: Option<i32>,
    /// The two APRS symbol characters (table, code).
    pub symbol: Text<2>,
    pub comment: Text<64>,
}

/// An APRS weather station's last report from aprs.fi (`what=wx`).
/// Every value is None when the station did not send it.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct AprsWx {
    pub name: Text<12>,
    pub time: u32,
    pub temp_c_x10: Option<i32>,
    pub pressure_mbar_x10: Option<i32>,
    pub humidity_pct: Option<i32>,
    pub wind_dir_deg: Option<i32>,
    pub wind_ms_x10: Option<i32>,
    pub gust_ms_x10: Option<i32>,
    pub rain_1h_mm_x10: Option<i32>,
    pub rain_24h_mm_x10: Option<i32>,
    pub rain_midnight_mm_x10: Option<i32>,
    pub luminosity_wm2: Option<i32>,
}

/// A decimal degree text to millionths, checked against +-90 (latitude)
/// or +-180 (longitude).
pub fn degrees_e6(text: &[u8], is_lon: bool) -> Option<i32> {
    let v = hamclock::num::scaled(text, 6)?;
    let lim = if is_lon { 180_000_000 } else { 90_000_000 };
    if v.abs() > lim {
        return None;
    }
    i32::try_from(v).ok()
}

/// Both halves of a position, or None if either is missing or bad, or the
/// place is exactly 0,0 (what an empty profile often holds).
pub fn position(lat: &[u8], lon: &[u8]) -> Option<Pos> {
    let p = Pos {
        lat_e6: degrees_e6(lat, false)?,
        lon_e6: degrees_e6(lon, true)?,
    };
    (p != Pos::default()).then_some(p)
}

/// A Maidenhead locator (4, 6 or 8 characters), normalised to `FN42ab`
/// case; None if malformed.
pub fn grid(s: &str) -> Option<Text<8>> {
    let b = s.trim().as_bytes();
    if !matches!(b.len(), 4 | 6 | 8) {
        return None;
    }
    let mut t = Text::new();
    for (i, &c) in b.iter().enumerate() {
        let ok = match i {
            0 | 1 => c.to_ascii_uppercase().is_ascii_uppercase() && c.to_ascii_uppercase() <= b'R',
            2 | 3 | 6 | 7 => c.is_ascii_digit(),
            _ => c.to_ascii_lowercase().is_ascii_lowercase() && c.to_ascii_lowercase() <= b'x',
        };
        if !ok {
            return None;
        }
        let c = if i < 2 {
            c.to_ascii_uppercase()
        } else {
            c.to_ascii_lowercase()
        };
        t.push(char::from(c));
    }
    Some(t)
}

/// A small unsigned number (zones, DXCC numbers).
pub fn small_number<T: TryFrom<i64>>(text: &[u8]) -> Option<T> {
    T::try_from(hamclock::num::scaled(text, 0)?).ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn degrees() {
        assert_eq!(degrees_e6(b"41.714775", false), Some(41_714_775));
        assert_eq!(degrees_e6(b"-72.727260", true), Some(-72_727_260));
        assert_eq!(degrees_e6(b"90", false), Some(90_000_000));
        assert_eq!(degrees_e6(b"90.000001", false), None);
        assert_eq!(degrees_e6(b"180.0", true), Some(180_000_000));
        assert_eq!(degrees_e6(b"-180.1", true), None);
        assert_eq!(degrees_e6(b"N41", false), None);
        assert_eq!(degrees_e6(b"", false), None);
        assert_eq!(position(b"0", b"0.0"), None);
        assert_eq!(position(b"1", b"x"), None);
    }

    #[test]
    fn grids() {
        assert_eq!(grid("fn42"), Some(Text::from_str_lossy("FN42")));
        assert_eq!(grid("Fn42AB"), Some(Text::from_str_lossy("FN42ab")));
        assert_eq!(grid("FN42ab12"), Some(Text::from_str_lossy("FN42ab12")));
        assert!(grid("SN42").is_none(), "fields stop at R");
        assert!(grid("FN42ay").is_none(), "subsquares stop at X");
        assert!(grid("FN4").is_none());
        assert!(grid("FN42a").is_none());
        assert!(grid("FNA2").is_none());
    }

    #[test]
    fn small_numbers() {
        assert_eq!(small_number::<u8>(b"5"), Some(5));
        assert_eq!(small_number::<u8>(b"300"), None);
        assert_eq!(small_number::<u16>(b"291"), Some(291));
        assert_eq!(small_number::<u16>(b"-1"), None);
    }
}
