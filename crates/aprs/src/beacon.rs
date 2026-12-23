//! Beacon settings blocks: a fixed APRS position for when there is no GPS
//! fix, SmartBeaconing tuning with documented ranges, and the WSPR
//! transmit interval and offset. Each is a small, fixed settings block
//! that serializes to and from the on-card byte layout.
//!
//! Two different rules apply to building a block and to loading one:
//!
//! - **Building** (the constructors and the C setters) refuses bad input
//!   with [`Error`]: a latitude or longitude out of range, a malformed
//!   grid, or a SmartBeaconing or WSPR value outside its documented range.
//!   Nothing is ever clamped silently.
//! - **Loading** ([`FixedPos::from_bytes`] and the others) is forgiving:
//!   a shorter or older buffer loads with safe defaults for the missing
//!   trailing fields, and a stored value that is out of range (a corrupt
//!   or future byte layout) falls back to its default rather than
//!   panicking. A buffer the block itself wrote always round-trips.
//!
//! Positions are in millionths of a degree (e6), north and east positive,
//! the same convention as the weather and pskreport crates.

/// Why building a block was refused. (Loading never errors; see the module
/// comment.)
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Latitude outside -90..=90 degrees.
    Lat,
    /// Longitude outside -180..=180 degrees.
    Lon,
    /// Not a valid 4- or 6-character Maidenhead locator.
    Grid,
    /// SmartBeaconing low speed outside its range.
    LowSpeed,
    /// SmartBeaconing high speed outside its range, or not above low speed.
    HighSpeed,
    /// SmartBeaconing slow rate outside its range.
    SlowRate,
    /// SmartBeaconing fast rate outside its range, or not below the slow rate.
    FastRate,
    /// SmartBeaconing turn angle outside its range.
    TurnAngle,
    /// SmartBeaconing turn slope outside its range.
    TurnSlope,
    /// SmartBeaconing turn time outside its range.
    TurnTime,
    /// WSPR transmit interval outside its range (or odd when non-zero).
    Interval,
    /// WSPR transmit offset outside its range.
    Offset,
}

/// A little-endian reader that yields `None` once the buffer runs out, so
/// a short or truncated buffer loads trailing fields as defaults.
struct Cur<'a> {
    b: &'a [u8],
    i: usize,
}

impl<'a> Cur<'a> {
    fn new(b: &'a [u8]) -> Self {
        Cur { b, i: 0 }
    }
    fn u8(&mut self) -> Option<u8> {
        let v = self.b.get(self.i).copied();
        self.i += 1;
        v
    }
    fn u16(&mut self) -> Option<u16> {
        Some(u16::from_le_bytes([self.u8()?, self.u8()?]))
    }
    fn i32(&mut self) -> Option<i32> {
        Some(i32::from_le_bytes([
            self.u8()?,
            self.u8()?,
            self.u8()?,
            self.u8()?,
        ]))
    }
}

const LAT_MIN_E6: i32 = -90_000_000;
const LAT_MAX_E6: i32 = 90_000_000;
const LON_MIN_E6: i32 = -180_000_000;
const LON_MAX_E6: i32 = 180_000_000;

fn lat_ok(lat_e6: i32) -> bool {
    (LAT_MIN_E6..=LAT_MAX_E6).contains(&lat_e6)
}
fn lon_ok(lon_e6: i32) -> bool {
    (LON_MIN_E6..=LON_MAX_E6).contains(&lon_e6)
}

/// A fixed station position for APRS beacons when the GPS has no fix.
///
/// `enabled` says whether the fixed position should be used at all; the
/// firmware prefers a live GPS fix and falls back to this only when
/// `enabled` is set and there is no fix. Build it from a latitude and
/// longitude with [`FixedPos::from_latlon_e6`] or from a Maidenhead
/// locator with [`FixedPos::from_grid`]; both validate and refuse bad
/// input. [`FixedPos::disabled`] is the safe default (no fixed position).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FixedPos {
    enabled: bool,
    lat_e6: i32,
    lon_e6: i32,
}

impl FixedPos {
    /// Serialized length: enabled flag, latitude e6, longitude e6.
    pub const BYTES: usize = 9;

    /// No fixed position (the safe default).
    pub const fn disabled() -> Self {
        FixedPos {
            enabled: false,
            lat_e6: 0,
            lon_e6: 0,
        }
    }

    /// A fixed position from a latitude and longitude in millionths of a
    /// degree. Refuses a latitude outside -90..=90 or a longitude outside
    /// -180..=180 degrees.
    pub fn from_latlon_e6(lat_e6: i32, lon_e6: i32) -> Result<Self, Error> {
        if !lat_ok(lat_e6) {
            return Err(Error::Lat);
        }
        if !lon_ok(lon_e6) {
            return Err(Error::Lon);
        }
        Ok(FixedPos {
            enabled: true,
            lat_e6,
            lon_e6,
        })
    }

    /// A fixed position from a 4- or 6-character Maidenhead locator (any
    /// case), placed at the centre of the grid square. Refuses anything
    /// that is not a valid locator.
    pub fn from_grid(s: &str) -> Result<Self, Error> {
        let (lat_e6, lon_e6) = grid_center_e6(s).ok_or(Error::Grid)?;
        Ok(FixedPos {
            enabled: true,
            lat_e6,
            lon_e6,
        })
    }

    /// Is a fixed position set and enabled?
    pub fn is_enabled(&self) -> bool {
        self.enabled
    }

    /// The latitude in millionths of a degree.
    pub fn lat_e6(&self) -> i32 {
        self.lat_e6
    }

    /// The longitude in millionths of a degree.
    pub fn lon_e6(&self) -> i32 {
        self.lon_e6
    }

    /// Write the block to `buf` and return the number of bytes written
    /// ([`FixedPos::BYTES`]). Writes nothing and returns 0 if `buf` is too
    /// small.
    pub fn to_bytes(&self, buf: &mut [u8]) -> usize {
        if buf.len() < Self::BYTES {
            return 0;
        }
        buf[0] = self.enabled as u8;
        buf[1..5].copy_from_slice(&self.lat_e6.to_le_bytes());
        buf[5..9].copy_from_slice(&self.lon_e6.to_le_bytes());
        Self::BYTES
    }

    /// Read the block from `buf`. A short buffer and out-of-range or
    /// nonsensical stored values both fall back to [`FixedPos::disabled`]
    /// rather than failing.
    pub fn from_bytes(buf: &[u8]) -> Self {
        let mut c = Cur::new(buf);
        let enabled = c.u8().unwrap_or(0) != 0;
        // The whole block must be present and in range; a truncated or
        // out-of-range block loads as disabled rather than as (0, 0).
        match (enabled, c.i32(), c.i32()) {
            (true, Some(lat_e6), Some(lon_e6)) if lat_ok(lat_e6) && lon_ok(lon_e6) => FixedPos {
                enabled: true,
                lat_e6,
                lon_e6,
            },
            _ => FixedPos::disabled(),
        }
    }
}

impl Default for FixedPos {
    fn default() -> Self {
        FixedPos::disabled()
    }
}

/// The centre of a 4- or 6-character Maidenhead locator in e6 microdegrees
/// (lat, lon), or `None` if the string is not a valid locator. The centre
/// of the grid square (field for a 4-character locator, subsquare for a
/// 6-character one) is returned, so it round-trips with pskreport's
/// locator-from-position within the same square.
pub fn grid_center_e6(s: &str) -> Option<(i32, i32)> {
    let b = s.as_bytes();
    if b.len() != 4 && b.len() != 6 {
        return None;
    }
    let field_lon = field(*b.first()?)?;
    let field_lat = field(*b.get(1)?)?;
    let sq_lon = digit(*b.get(2)?)?;
    let sq_lat = digit(*b.get(3)?)?;

    // Field and square give the south-west corner of the 2 deg x 1 deg cell.
    let lon_base = LON_MIN_E6 + field_lon * 20_000_000 + sq_lon * 2_000_000;
    let lat_base = LAT_MIN_E6 + field_lat * 10_000_000 + sq_lat * 1_000_000;

    let (lat_e6, lon_e6) = if b.len() == 4 {
        // Centre of the 2 deg x 1 deg cell.
        (lat_base + 500_000, lon_base + 1_000_000)
    } else {
        let sub_lon = sub(*b.get(4)?)?;
        let sub_lat = sub(*b.get(5)?)?;
        // Centre of the subsquare: the cell is divided into 24 x 24.
        let lon = lon_base + (sub_lon * 2_000_000 + 1_000_000) / 24;
        let lat = lat_base + (sub_lat * 1_000_000 + 500_000) / 24;
        (lat, lon)
    };
    Some((lat_e6, lon_e6))
}

fn field(c: u8) -> Option<i32> {
    let u = c.to_ascii_uppercase();
    (b'A'..=b'R').contains(&u).then_some((u - b'A') as i32)
}
fn digit(c: u8) -> Option<i32> {
    c.is_ascii_digit().then_some((c - b'0') as i32)
}
fn sub(c: u8) -> Option<i32> {
    let l = c.to_ascii_lowercase();
    (b'a'..=b'x').contains(&l).then_some((l - b'a') as i32)
}

/// SmartBeaconing tuning as whole units, with documented ranges. Speeds in
/// km/h, rates and times in seconds, the turn angle in degrees.
///
/// Ranges (each refused, never clamped, when out of range):
/// - `low_speed`: 1..=50 km/h. Below this the slow rate is used.
/// - `high_speed`: above `low_speed`, up to 400 km/h. At and above this the
///   fast rate is used; between the two the interval scales with speed.
/// - `slow_rate`: 60..=7200 s between beacons when parked or slow.
/// - `fast_rate`: 5..=600 s between beacons when fast, and not more than
///   `slow_rate`.
/// - `turn_angle`: 5..=90 degrees, the smallest heading change that counts
///   as a corner on its own.
/// - `turn_slope`: 10..=1000, added to the turn angle divided by speed, so
///   slower travel needs a sharper turn.
/// - `turn_time`: 5..=255 s, the least time between corner beacons.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SmartBeaconSettings {
    pub low_speed: u16,
    pub high_speed: u16,
    pub slow_rate: u16,
    pub fast_rate: u16,
    pub turn_angle: u8,
    pub turn_slope: u16,
    pub turn_time: u16,
}

impl SmartBeaconSettings {
    /// Serialized length.
    pub const BYTES: usize = 11;

    /// Common car defaults (HamHUD's published starting values).
    pub const CAR: SmartBeaconSettings = SmartBeaconSettings {
        low_speed: 5,
        high_speed: 90,
        slow_rate: 1800,
        fast_rate: 60,
        turn_angle: 28,
        turn_slope: 255,
        turn_time: 15,
    };

    /// Check every field against its documented range, refusing (never
    /// clamping) anything out of range.
    pub fn validate(&self) -> Result<(), Error> {
        if !(1..=50).contains(&self.low_speed) {
            return Err(Error::LowSpeed);
        }
        if self.high_speed <= self.low_speed || self.high_speed > 400 {
            return Err(Error::HighSpeed);
        }
        if !(60..=7200).contains(&self.slow_rate) {
            return Err(Error::SlowRate);
        }
        if !(5..=600).contains(&self.fast_rate) || self.fast_rate > self.slow_rate {
            return Err(Error::FastRate);
        }
        if !(5..=90).contains(&self.turn_angle) {
            return Err(Error::TurnAngle);
        }
        if !(10..=1000).contains(&self.turn_slope) {
            return Err(Error::TurnSlope);
        }
        if !(5..=255).contains(&self.turn_time) {
            return Err(Error::TurnTime);
        }
        Ok(())
    }

    /// Build from whole units, refusing anything out of range.
    #[allow(clippy::too_many_arguments)]
    pub fn new(
        low_speed: u16,
        high_speed: u16,
        slow_rate: u16,
        fast_rate: u16,
        turn_angle: u8,
        turn_slope: u16,
        turn_time: u16,
    ) -> Result<Self, Error> {
        let s = SmartBeaconSettings {
            low_speed,
            high_speed,
            slow_rate,
            fast_rate,
            turn_angle,
            turn_slope,
            turn_time,
        };
        s.validate()?;
        Ok(s)
    }

    /// The matching [`crate::smartbeacon::Params`] for the beacon engine.
    pub fn params(&self) -> crate::smartbeacon::Params {
        crate::smartbeacon::Params {
            fast_speed: self.high_speed as f32,
            fast_rate: self.fast_rate as f32,
            slow_speed: self.low_speed as f32,
            slow_rate: self.slow_rate as f32,
            min_turn_time: self.turn_time as f32,
            min_turn_angle: self.turn_angle as f32,
            turn_slope: self.turn_slope as f32,
        }
    }

    /// Write the block to `buf`; returns the bytes written, or 0 if `buf`
    /// is too small.
    pub fn to_bytes(&self, buf: &mut [u8]) -> usize {
        if buf.len() < Self::BYTES {
            return 0;
        }
        buf[0..2].copy_from_slice(&self.low_speed.to_le_bytes());
        buf[2..4].copy_from_slice(&self.high_speed.to_le_bytes());
        buf[4..6].copy_from_slice(&self.slow_rate.to_le_bytes());
        buf[6..8].copy_from_slice(&self.fast_rate.to_le_bytes());
        buf[8] = self.turn_angle;
        buf[9..11].copy_from_slice(&self.turn_time.to_le_bytes());
        // turn_slope is written last so an older 9-byte reader still gets a
        // valid block; it defaults to the CAR slope when absent.
        if buf.len() >= Self::BYTES + 2 {
            buf[11..13].copy_from_slice(&self.turn_slope.to_le_bytes());
            return Self::BYTES + 2;
        }
        Self::BYTES
    }

    /// Read the block from `buf`. Missing trailing fields and any field out
    /// of its documented range fall back to the [`SmartBeaconSettings::CAR`]
    /// default, so a short or corrupt buffer always loads a valid block.
    pub fn from_bytes(buf: &[u8]) -> Self {
        let d = Self::CAR;
        let mut c = Cur::new(buf);
        let mut s = SmartBeaconSettings {
            low_speed: c.u16().unwrap_or(d.low_speed),
            high_speed: c.u16().unwrap_or(d.high_speed),
            slow_rate: c.u16().unwrap_or(d.slow_rate),
            fast_rate: c.u16().unwrap_or(d.fast_rate),
            turn_angle: c.u8().unwrap_or(d.turn_angle),
            turn_time: c.u16().unwrap_or(d.turn_time),
            turn_slope: c.u16().unwrap_or(d.turn_slope),
        };
        if s.validate().is_err() {
            s = d;
        }
        s
    }
}

impl Default for SmartBeaconSettings {
    fn default() -> Self {
        SmartBeaconSettings::CAR
    }
}

/// WSPR transmit interval and offset, with documented ranges.
///
/// - `interval_min`: minutes between transmissions. 0 means never transmit
///   on a timer (manual only). A non-zero value must be even (WSPR slots
///   begin on even minutes) and at most 120.
/// - `offset_hz`: the audio tone offset in hertz within the 200 Hz WSPR
///   sub-band, 0..=200. The default 100 places the signal in the middle of
///   the sub-band.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct WsprTxSettings {
    pub interval_min: u16,
    pub offset_hz: u16,
}

impl WsprTxSettings {
    /// Serialized length.
    pub const BYTES: usize = 4;

    /// The safe default: transmit every 10 minutes, centred in the sub-band.
    pub const DEFAULT: WsprTxSettings = WsprTxSettings {
        interval_min: 10,
        offset_hz: 100,
    };

    /// Check both fields against their documented ranges.
    pub fn validate(&self) -> Result<(), Error> {
        if self.interval_min > 120
            || (self.interval_min != 0 && !self.interval_min.is_multiple_of(2))
        {
            return Err(Error::Interval);
        }
        if self.offset_hz > 200 {
            return Err(Error::Offset);
        }
        Ok(())
    }

    /// Build, refusing anything out of range.
    pub fn new(interval_min: u16, offset_hz: u16) -> Result<Self, Error> {
        let s = WsprTxSettings {
            interval_min,
            offset_hz,
        };
        s.validate()?;
        Ok(s)
    }

    /// Write the block to `buf`; returns the bytes written, or 0 if too small.
    pub fn to_bytes(&self, buf: &mut [u8]) -> usize {
        if buf.len() < Self::BYTES {
            return 0;
        }
        buf[0..2].copy_from_slice(&self.interval_min.to_le_bytes());
        buf[2..4].copy_from_slice(&self.offset_hz.to_le_bytes());
        Self::BYTES
    }

    /// Read the block; a short or out-of-range buffer defaults safely.
    pub fn from_bytes(buf: &[u8]) -> Self {
        let d = Self::DEFAULT;
        let mut c = Cur::new(buf);
        let s = WsprTxSettings {
            interval_min: c.u16().unwrap_or(d.interval_min),
            offset_hz: c.u16().unwrap_or(d.offset_hz),
        };
        if s.validate().is_err() {
            d
        } else {
            s
        }
    }
}

impl Default for WsprTxSettings {
    fn default() -> Self {
        WsprTxSettings::DEFAULT
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fixed_pos_latlon_validated() {
        let p = FixedPos::from_latlon_e6(42_360_000, -71_060_000).unwrap();
        assert!(p.is_enabled());
        assert_eq!(p.lat_e6(), 42_360_000);
        assert_eq!(p.lon_e6(), -71_060_000);
        // Edges are allowed.
        assert!(FixedPos::from_latlon_e6(90_000_000, 180_000_000).is_ok());
        assert!(FixedPos::from_latlon_e6(-90_000_000, -180_000_000).is_ok());
        // Just past the edges is refused, never clamped.
        assert_eq!(FixedPos::from_latlon_e6(90_000_001, 0), Err(Error::Lat));
        assert_eq!(FixedPos::from_latlon_e6(0, -180_000_001), Err(Error::Lon));
    }

    #[test]
    fn fixed_pos_from_grid() {
        // FN42 centre is 42.5 N, 71.0 W.
        let p = FixedPos::from_grid("FN42").unwrap();
        assert_eq!(p.lat_e6(), 42_500_000);
        assert_eq!(p.lon_e6(), -71_000_000);
        // Any case; 6 characters land inside the same square.
        let q = FixedPos::from_grid("fn42li").unwrap();
        assert!((q.lat_e6() - 42_360_000).abs() < 1_000_000);
        assert!((q.lon_e6() + 71_060_000).abs() < 2_000_000);
        for bad in [
            "", "FN4", "FN42h", "SN42", "FNA2", "FN42hy", "FN42hn1", "zz99",
        ] {
            assert_eq!(FixedPos::from_grid(bad), Err(Error::Grid), "{bad}");
        }
    }

    #[test]
    fn grid_center_round_trips_with_pskreport_squares() {
        // Centres land in the same square the locator names: the corners.
        assert_eq!(grid_center_e6("AA00"), Some((-89_500_000, -179_000_000)));
        assert_eq!(grid_center_e6("RR99"), Some((89_500_000, 179_000_000)));
    }

    #[test]
    fn fixed_pos_round_trip() {
        for p in [
            FixedPos::disabled(),
            FixedPos::from_latlon_e6(42_360_000, -71_060_000).unwrap(),
            FixedPos::from_grid("JO65").unwrap(),
        ] {
            let mut buf = [0u8; FixedPos::BYTES];
            assert_eq!(p.to_bytes(&mut buf), FixedPos::BYTES);
            assert_eq!(FixedPos::from_bytes(&buf), p);
        }
    }

    #[test]
    fn fixed_pos_old_bytes_default_safely() {
        // Empty and short buffers load the disabled default, no panic.
        assert_eq!(FixedPos::from_bytes(&[]), FixedPos::disabled());
        assert_eq!(FixedPos::from_bytes(&[1, 2, 3]), FixedPos::disabled());
        // An enabled flag with an out-of-range latitude falls back.
        let mut buf = [0u8; FixedPos::BYTES];
        buf[0] = 1;
        buf[1..5].copy_from_slice(&999_000_000i32.to_le_bytes());
        assert_eq!(FixedPos::from_bytes(&buf), FixedPos::disabled());
    }

    #[test]
    fn smartbeacon_ranges_refused_not_clamped() {
        assert!(SmartBeaconSettings::CAR.validate().is_ok());
        let ok = SmartBeaconSettings::new(5, 90, 1800, 60, 28, 255, 15);
        assert_eq!(ok.unwrap(), SmartBeaconSettings::CAR);
        // low_speed 0 and 51 both refused.
        assert_eq!(
            SmartBeaconSettings::new(0, 90, 1800, 60, 28, 255, 15),
            Err(Error::LowSpeed)
        );
        assert_eq!(
            SmartBeaconSettings::new(51, 90, 1800, 60, 28, 255, 15),
            Err(Error::LowSpeed)
        );
        // high_speed not above low_speed.
        assert_eq!(
            SmartBeaconSettings::new(40, 40, 1800, 60, 28, 255, 15),
            Err(Error::HighSpeed)
        );
        // high_speed above its ceiling.
        assert_eq!(
            SmartBeaconSettings::new(40, 401, 1800, 60, 28, 255, 15),
            Err(Error::HighSpeed)
        );
        // fast_rate above slow_rate.
        assert_eq!(
            SmartBeaconSettings::new(5, 90, 60, 120, 28, 255, 15),
            Err(Error::FastRate)
        );
        // turn_angle, slope, time edges.
        assert_eq!(
            SmartBeaconSettings::new(5, 90, 1800, 60, 4, 255, 15),
            Err(Error::TurnAngle)
        );
        assert_eq!(
            SmartBeaconSettings::new(5, 90, 1800, 60, 28, 9, 15),
            Err(Error::TurnSlope)
        );
        assert_eq!(
            SmartBeaconSettings::new(5, 90, 1800, 60, 28, 255, 4),
            Err(Error::TurnTime)
        );
    }

    #[test]
    fn smartbeacon_round_trip() {
        let s = SmartBeaconSettings::new(8, 100, 1200, 30, 30, 200, 20).unwrap();
        let mut buf = [0u8; SmartBeaconSettings::BYTES + 2];
        let n = s.to_bytes(&mut buf);
        assert_eq!(n, SmartBeaconSettings::BYTES + 2);
        assert_eq!(SmartBeaconSettings::from_bytes(&buf[..n]), s);
    }

    #[test]
    fn smartbeacon_old_bytes_default_safely() {
        // Empty buffer -> CAR default, no panic.
        assert_eq!(
            SmartBeaconSettings::from_bytes(&[]),
            SmartBeaconSettings::CAR
        );
        // A 9-byte buffer (an older layout without turn_slope) loads the
        // first fields and defaults turn_time/turn_slope safely.
        let s = SmartBeaconSettings::new(8, 100, 1200, 30, 30, 255, 15).unwrap();
        let mut buf = [0u8; SmartBeaconSettings::BYTES + 2];
        s.to_bytes(&mut buf);
        let old = SmartBeaconSettings::from_bytes(&buf[..9]);
        assert_eq!(old.low_speed, 8);
        assert_eq!(old.high_speed, 100);
        assert_eq!(old.slow_rate, 1200);
        assert_eq!(old.fast_rate, 30);
        assert_eq!(old.turn_angle, 30);
        assert_eq!(old.turn_time, SmartBeaconSettings::CAR.turn_time);
        assert_eq!(old.turn_slope, SmartBeaconSettings::CAR.turn_slope);
        // A corrupt stored block loads the whole default.
        let bad = [0u8; SmartBeaconSettings::BYTES + 2];
        assert_eq!(
            SmartBeaconSettings::from_bytes(&bad),
            SmartBeaconSettings::CAR
        );
    }

    #[test]
    fn smartbeacon_params_match_engine() {
        let p = SmartBeaconSettings::CAR.params();
        assert_eq!(p, crate::smartbeacon::Params::CAR);
    }

    #[test]
    fn wspr_tx_ranges_refused_not_clamped() {
        assert!(WsprTxSettings::DEFAULT.validate().is_ok());
        assert!(WsprTxSettings::new(0, 0).is_ok()); // 0 = manual, allowed
        assert!(WsprTxSettings::new(120, 200).is_ok());
        assert_eq!(WsprTxSettings::new(121, 0), Err(Error::Interval));
        assert_eq!(WsprTxSettings::new(9, 0), Err(Error::Interval)); // odd
        assert_eq!(WsprTxSettings::new(10, 201), Err(Error::Offset));
    }

    #[test]
    fn wspr_tx_round_trip() {
        let s = WsprTxSettings::new(4, 150).unwrap();
        let mut buf = [0u8; WsprTxSettings::BYTES];
        assert_eq!(s.to_bytes(&mut buf), WsprTxSettings::BYTES);
        assert_eq!(WsprTxSettings::from_bytes(&buf), s);
    }

    #[test]
    fn wspr_tx_old_bytes_default_safely() {
        assert_eq!(WsprTxSettings::from_bytes(&[]), WsprTxSettings::DEFAULT);
        assert_eq!(WsprTxSettings::from_bytes(&[2]), WsprTxSettings::DEFAULT);
        // Out-of-range stored offset -> whole default.
        let mut buf = [0u8; WsprTxSettings::BYTES];
        buf[0..2].copy_from_slice(&4u16.to_le_bytes());
        buf[2..4].copy_from_slice(&999u16.to_le_bytes());
        assert_eq!(WsprTxSettings::from_bytes(&buf), WsprTxSettings::DEFAULT);
    }
}
