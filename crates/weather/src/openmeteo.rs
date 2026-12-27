//! A reader for Open-Meteo's forecast API (api.open-meteo.com), for
//! weather outside the United States (the NWS reader in [`crate::nws`]
//! covers the US only). Open-Meteo is global, needs no API key and no
//! identifying User-Agent, so a request carries nothing about the
//! operator (see [`request::USER_AGENT`]; Open-Meteo asks for no header
//! at all). Format and terms as published in its documentation, read
//! 2026-12-24; see docs/cloud/weather-world.md and docs/PROVENANCE.md.
//!
//! The request this reader is built for asks for `current` and `daily`
//! blocks with `timeformat=unixtime` and `timezone=GMT`, so times arrive
//! as plain seconds since 1970 UTC and no local-offset guessing is
//! needed; an ISO-8601 time (`2026-12-24T12:00`) is read too, in case a
//! request asks for the default time format. Default units (°C, km/h,
//! hPa) are turned into the crate's fixed units (tenths of °C, tenths of
//! km/h, tenths of hPa), the same inside units as the NWS reader, so the
//! same [`crate::units`] conversions and the same page serve both
//! sources.
//!
//! `no_std`, no allocation. The body is untrusted: bad, cut or huge input
//! gives an error, never a panic; values out of a sane range and text
//! that cannot be read are left out (`None`), not guessed.

use crate::time::{parse_date_time, parse_iso};
use crate::units::div_round;
use core::fmt::Write;
use hamclock::jscan::{Members, Val};
use hamclock::SliceWriter;

/// Where every forecast request goes; the only host this reader serves.
pub const HOST: &str = "api.open-meteo.com";

/// The `current` variables the request asks for, in a stable order.
pub const CURRENT_VARS: &str = "temperature_2m,relative_humidity_2m,apparent_temperature,\
weather_code,surface_pressure,wind_speed_10m,wind_direction_10m,wind_gusts_10m";

/// The `daily` variables the request asks for.
pub const DAILY_VARS: &str = "weather_code,temperature_2m_max,temperature_2m_min,\
precipitation_probability_max,wind_speed_10m_max,wind_direction_10m_dominant";

/// The `hourly` variables the request asks for (the hour-by-hour
/// forecast). Kept small: what one line a row needs.
pub const HOURLY_VARS: &str = "temperature_2m,precipitation_probability,weather_code,\
wind_speed_10m,wind_direction_10m";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Not a JSON object (or cut short).
    NotJson,
    /// An Open-Meteo error answer (`{"error":true,"reason":"..."}`).
    Api,
    /// JSON, but neither a `current` nor a usable `daily` block.
    Missing,
}

/// A time either as a unix timestamp (`timeformat=unixtime`) or as an
/// ISO-8601 string. The default time format gives hourly/current times
/// with a `T` (`2026-12-24T12:00`) and daily times as a bare date
/// (`2026-12-24`, taken as that day's midnight UTC with `timezone=GMT`).
fn time_val(v: Val) -> Option<u32> {
    match v {
        Val::Num(_) => v.scaled(0).and_then(|s| u32::try_from(s).ok()),
        Val::Str(s) => parse_iso(s).or_else(|| {
            // A bare 10-character date with no time component.
            (s.len() == 10).then(|| parse_date_time(s, b"")).flatten()
        }),
        _ => None,
    }
}

/// A temperature in tenths of °C from a `°C` number, within a sane range.
fn temp_c10(v: Val) -> Option<i16> {
    let c10 = v.scaled(1)?;
    (-1000..=700).contains(&c10).then_some(())?;
    i16::try_from(c10).ok()
}

/// A wind speed in tenths of km/h from a `km/h` number (nothing on the
/// ground blows past 600 km/h).
fn kmh10(v: Val) -> Option<u16> {
    let k = v.scaled(1)?;
    (0..=6000).contains(&k).then_some(())?;
    u16::try_from(k).ok()
}

/// A pressure in tenths of hPa from an `hPa` number, within a sane range.
fn hpa10(v: Val) -> Option<u16> {
    let h = v.scaled(1)?;
    u16::try_from(h).ok().filter(|p| (5000..=12000).contains(p))
}

/// A direction in whole degrees (0..=360).
fn deg(v: Val) -> Option<u16> {
    let d = v.scaled(0)?;
    u16::try_from(d).ok().filter(|d| *d <= 360)
}

/// A percentage (0..=100).
fn pct(v: Val) -> Option<u8> {
    let p = v.scaled(0)?;
    u8::try_from(p).ok().filter(|p| *p <= 100)
}

/// A WMO weather code (0..=99); anything else is dropped.
fn code(v: Val) -> Option<u16> {
    let c = v.scaled(0)?;
    u16::try_from(c).ok().filter(|c| *c <= 99)
}

/// Current conditions (`current` block), in the crate's fixed units.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Current {
    /// When these are valid, seconds since 1970 UTC; 0 unknown.
    pub time: u32,
    /// WMO weather code; see [`wmo_text`]. `None` if the answer had none.
    pub code: Option<u16>,
    pub temp_c10: Option<i16>,
    /// Apparent ("feels like") temperature.
    pub feels_c10: Option<i16>,
    pub rh: Option<u8>,
    pub wind_kmh10: Option<u16>,
    pub gust_kmh10: Option<u16>,
    pub wind_dir: Option<u16>,
    pub press_hpa10: Option<u16>,
}

fn parse_current(o: &[u8]) -> Current {
    let g = |k: &[u8]| Members::get(o, k);
    Current {
        time: g(b"time").and_then(time_val).unwrap_or(0),
        code: g(b"weather_code").and_then(code),
        temp_c10: g(b"temperature_2m").and_then(temp_c10),
        feels_c10: g(b"apparent_temperature").and_then(temp_c10),
        rh: g(b"relative_humidity_2m").and_then(pct),
        wind_kmh10: g(b"wind_speed_10m").and_then(kmh10),
        gust_kmh10: g(b"wind_gusts_10m").and_then(kmh10),
        wind_dir: g(b"wind_direction_10m").and_then(deg),
        press_hpa10: g(b"surface_pressure").and_then(hpa10),
    }
}

/// One day of the daily forecast.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Day {
    /// The day's start, seconds since 1970 UTC (00:00 with `timezone=GMT`).
    pub date: u32,
    pub code: Option<u16>,
    /// High and low temperature, tenths of °C.
    pub hi_c10: Option<i16>,
    pub lo_c10: Option<i16>,
    /// Greatest chance of precipitation that day, percent.
    pub pop: Option<u8>,
    /// Greatest wind speed that day, tenths of km/h.
    pub wind_hi_kmh10: Option<u16>,
    /// Dominant wind direction, degrees.
    pub wind_dir: Option<u16>,
}

impl Day {
    const EMPTY: Day = Day {
        date: 0,
        code: None,
        hi_c10: None,
        lo_c10: None,
        pop: None,
        wind_hi_kmh10: None,
        wind_dir: None,
    };
}

/// The first `N` days of the daily forecast.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Daily<const N: usize> {
    pub n: u8,
    pub days: [Day; N],
}

impl<const N: usize> Default for Daily<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Daily<N> {
    pub const fn new() -> Self {
        Daily {
            n: 0,
            days: [Day::EMPTY; N],
        }
    }

    pub fn days(&self) -> &[Day] {
        self.days.get(..usize::from(self.n)).unwrap_or(&[])
    }
}

/// One hour of the hour-by-hour forecast.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Hour {
    /// The hour's start, seconds since 1970 UTC.
    pub time: u32,
    pub code: Option<u16>,
    /// Temperature, tenths of °C.
    pub temp_c10: Option<i16>,
    /// Chance of precipitation, percent.
    pub pop: Option<u8>,
    /// Wind speed, tenths of km/h.
    pub wind_kmh10: Option<u16>,
    /// Wind direction, degrees.
    pub wind_dir: Option<u16>,
}

impl Hour {
    const EMPTY: Hour = Hour {
        time: 0,
        code: None,
        temp_c10: None,
        pop: None,
        wind_kmh10: None,
        wind_dir: None,
    };
}

/// The first `H` hours of the hour-by-hour forecast. Read with
/// [`Hourly::parse_into`] from the same answer the daily forecast comes
/// from (the request asks for a `hourly` block too).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Hourly<const H: usize> {
    pub n: u8,
    pub hours: [Hour; H],
}

impl<const H: usize> Default for Hourly<H> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const H: usize> Hourly<H> {
    pub const fn new() -> Self {
        Hourly {
            n: 0,
            hours: [Hour::EMPTY; H],
        }
    }

    pub fn hours(&self) -> &[Hour] {
        self.hours.get(..usize::from(self.n)).unwrap_or(&[])
    }

    /// Read the `hourly` block of an answer into `self`. On any error
    /// `self` is left as it was (the last good hours stay). `NotJson` for
    /// a broken document, `Missing` if there is no `hourly` block (or it
    /// holds no hour with a readable time).
    pub fn parse_into(&mut self, body: &[u8]) -> Result<(), Error> {
        let mut m = Members::new(body);
        let mut hourly: Option<&[u8]> = None;
        let mut api_error = false;
        for (k, v) in m.by_ref() {
            match (k, v) {
                (b"error", Val::Bool(true)) => api_error = true,
                (b"hourly", Val::Obj(o)) => hourly = Some(o),
                _ => {}
            }
        }
        if m.failed {
            return Err(Error::NotJson);
        }
        if api_error {
            return Err(Error::Api);
        }
        let hrs = hourly.map(parse_hourly::<H>).unwrap_or_default();
        if hrs.n == 0 {
            return Err(Error::Missing);
        }
        *self = hrs;
        Ok(())
    }
}

/// A whole forecast answer: where it is for, current conditions and the
/// daily forecast.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Forecast<const N: usize> {
    /// The grid cell Open-Meteo used, microdegrees (may be a few km from
    /// the point asked for).
    pub lat_e6: i32,
    pub lon_e6: i32,
    /// Cell elevation, metres; `None` if the answer had none.
    pub elevation_m: Option<i32>,
    pub current: Option<Current>,
    pub daily: Daily<N>,
}

impl<const N: usize> Default for Forecast<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Forecast<N> {
    pub const fn new() -> Self {
        Forecast {
            lat_e6: 0,
            lon_e6: 0,
            elevation_m: None,
            current: None,
            daily: Daily::new(),
        }
    }

    /// Read an answer into `self`. On any error `self` is left as it was
    /// (the last good forecast stays). `Api` for Open-Meteo's own error
    /// answer, `Missing` if there is neither a current nor a daily block.
    pub fn parse_into(&mut self, body: &[u8]) -> Result<(), Error> {
        // One pass to find the blocks and refuse a broken document.
        let mut m = Members::new(body);
        let mut lat = None;
        let mut lon = None;
        let mut elev = None;
        let mut cur: Option<&[u8]> = None;
        let mut daily: Option<&[u8]> = None;
        let mut api_error = false;
        for (k, v) in m.by_ref() {
            match (k, v) {
                (b"error", Val::Bool(true)) => api_error = true,
                (b"latitude", v) => lat = v.scaled(6),
                (b"longitude", v) => lon = v.scaled(6),
                (b"elevation", v) => elev = v.scaled(0),
                (b"current", Val::Obj(o)) => cur = Some(o),
                (b"daily", Val::Obj(o)) => daily = Some(o),
                _ => {}
            }
        }
        if m.failed {
            return Err(Error::NotJson);
        }
        if api_error {
            return Err(Error::Api);
        }
        let current = cur.map(parse_current);
        let days = daily.map(parse_daily::<N>).unwrap_or_default();
        if current.is_none() && days.n == 0 {
            return Err(Error::Missing);
        }
        self.lat_e6 = lat.and_then(|v| i32::try_from(v).ok()).unwrap_or(0);
        self.lon_e6 = lon.and_then(|v| i32::try_from(v).ok()).unwrap_or(0);
        self.elevation_m = elev.and_then(|v| i32::try_from(v).ok());
        self.current = current;
        self.daily = days;
        Ok(())
    }
}

/// Element `i` of an array (a fresh walk each time), or `None`.
fn nth(a: Option<&[u8]>, i: usize) -> Option<Val<'_>> {
    hamclock::jscan::Elems::new(a?).nth(i)
}

/// The `daily` block: parallel arrays, one entry per day. Day `i` takes
/// element `i` of each array; a day with no date is skipped.
fn parse_daily<const N: usize>(o: &[u8]) -> Daily<N> {
    let arr = |k: &[u8]| match Members::get(o, k) {
        Some(Val::Arr(a)) => Some(a),
        _ => None,
    };
    let Some(time) = arr(b"time") else {
        return Daily::new();
    };
    let code_a = arr(b"weather_code");
    let hi_a = arr(b"temperature_2m_max");
    let lo_a = arr(b"temperature_2m_min");
    let pop_a = arr(b"precipitation_probability_max");
    let wind_a = arr(b"wind_speed_10m_max");
    let dir_a = arr(b"wind_direction_10m_dominant");
    let mut d = Daily::<N>::new();
    let mut n = 0usize;
    for i in 0..N {
        let Some(date) = nth(Some(time), i).and_then(time_val) else {
            // Stop at the first day with no readable date: the arrays are
            // parallel, so a gap means the end (or a broken answer).
            break;
        };
        let Some(slot) = d.days.get_mut(n) else { break };
        *slot = Day {
            date,
            code: nth(code_a, i).and_then(code),
            hi_c10: nth(hi_a, i).and_then(temp_c10),
            lo_c10: nth(lo_a, i).and_then(temp_c10),
            pop: nth(pop_a, i).and_then(pct),
            wind_hi_kmh10: nth(wind_a, i).and_then(kmh10),
            wind_dir: nth(dir_a, i).and_then(deg),
        };
        n += 1;
    }
    d.n = u8::try_from(n).unwrap_or(u8::MAX);
    d
}

/// The `hourly` block: parallel arrays, one entry per hour. Hour `i`
/// takes element `i` of each array; it stops at the first hour with no
/// readable time.
fn parse_hourly<const H: usize>(o: &[u8]) -> Hourly<H> {
    let arr = |k: &[u8]| match Members::get(o, k) {
        Some(Val::Arr(a)) => Some(a),
        _ => None,
    };
    let Some(time) = arr(b"time") else {
        return Hourly::new();
    };
    let temp_a = arr(b"temperature_2m");
    let pop_a = arr(b"precipitation_probability");
    let code_a = arr(b"weather_code");
    let wind_a = arr(b"wind_speed_10m");
    let dir_a = arr(b"wind_direction_10m");
    let mut h = Hourly::<H>::new();
    let mut n = 0usize;
    for i in 0..H {
        let Some(t) = nth(Some(time), i).and_then(time_val) else {
            break;
        };
        let Some(slot) = h.hours.get_mut(n) else {
            break;
        };
        *slot = Hour {
            time: t,
            code: nth(code_a, i).and_then(code),
            temp_c10: nth(temp_a, i).and_then(temp_c10),
            pop: nth(pop_a, i).and_then(pct),
            wind_kmh10: nth(wind_a, i).and_then(kmh10),
            wind_dir: nth(dir_a, i).and_then(deg),
        };
        n += 1;
    }
    h.n = u8::try_from(n).unwrap_or(u8::MAX);
    h
}

/// A short, plain-English name for a WMO weather code (our own wording,
/// from the standard WMO code meanings; not copied from any source). An
/// unknown code gives an em dash so the page shows the number alone.
pub fn wmo_text(code: u16) -> &'static str {
    match code {
        0 => "Clear",
        1 => "Mainly clear",
        2 => "Partly cloudy",
        3 => "Overcast",
        45 => "Fog",
        48 => "Rime fog",
        51 => "Light drizzle",
        53 => "Drizzle",
        55 => "Heavy drizzle",
        56 => "Light freezing drizzle",
        57 => "Freezing drizzle",
        61 => "Light rain",
        63 => "Rain",
        65 => "Heavy rain",
        66 => "Light freezing rain",
        67 => "Freezing rain",
        71 => "Light snow",
        73 => "Snow",
        75 => "Heavy snow",
        77 => "Snow grains",
        80 => "Light showers",
        81 => "Showers",
        82 => "Heavy showers",
        85 => "Light snow showers",
        86 => "Snow showers",
        95 => "Thunderstorm",
        96 => "Thunderstorm, hail",
        97 => "Severe thunderstorm",
        99 => "Thunderstorm, heavy hail",
        _ => "\u{2014}",
    }
}

/// Write a coordinate (microdegrees) rounded to 2 decimals (about 1 km:
/// enough for a forecast, and the operator's own place is not told any
/// closer), no trailing zeros.
fn coord(w: &mut SliceWriter, e6: i32) {
    let v = i64::from(e6);
    // Round to 1e-2 degree (10,000 microdegrees), halves away from zero.
    let t = div_round(v, 10_000);
    let neg = t < 0;
    let a = t.unsigned_abs();
    let (int, mut frac) = (a / 100, a % 100);
    let _ = write!(w, "{}{}", if neg && a != 0 { "-" } else { "" }, int);
    if frac != 0 {
        let mut digits = 2;
        while frac % 10 == 0 {
            frac /= 10;
            digits -= 1;
        }
        let _ = write!(w, ".{:0width$}", frac, width = digits);
    }
}

/// The forecast-request URL for a position (microdegrees) into `buf`; its
/// length, or `None` if it does not fit. Asks for the [`CURRENT_VARS`],
/// [`DAILY_VARS`] and (when `forecast_hours` > 0) [`HOURLY_VARS`] blocks,
/// `forecast_days` days and `forecast_hours` hours, unix times and GMT. No
/// API key and nothing that names the operator.
pub fn url(
    lat_e6: i32,
    lon_e6: i32,
    forecast_days: u8,
    forecast_hours: u8,
    buf: &mut [u8],
) -> Option<usize> {
    let days = forecast_days.clamp(1, 16);
    let mut w = SliceWriter::new(buf);
    w.put(b"https://api.open-meteo.com/v1/forecast?latitude=");
    coord(&mut w, lat_e6);
    w.put(b"&longitude=");
    coord(&mut w, lon_e6);
    w.put(b"&current=");
    w.put(CURRENT_VARS.as_bytes());
    w.put(b"&daily=");
    w.put(DAILY_VARS.as_bytes());
    if forecast_hours > 0 {
        let hours = forecast_hours.min(48);
        w.put(b"&hourly=");
        w.put(HOURLY_VARS.as_bytes());
        let _ = write!(w, "&forecast_hours={hours}");
    }
    let _ = write!(w, "&forecast_days={days}");
    w.put(b"&timeformat=unixtime&timezone=GMT");
    (!w.full).then_some(w.len)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn codes_have_text_and_unknowns_dash() {
        assert_eq!(wmo_text(0), "Clear");
        assert_eq!(wmo_text(3), "Overcast");
        assert_eq!(wmo_text(95), "Thunderstorm");
        assert_eq!(wmo_text(99), "Thunderstorm, heavy hail");
        assert_eq!(wmo_text(4), "\u{2014}");
        assert_eq!(wmo_text(100), "\u{2014}");
    }

    #[test]
    fn ranges_are_checked() {
        assert_eq!(temp_c10(Val::Num(b"5.3")), Some(53));
        assert_eq!(temp_c10(Val::Num(b"-40")), Some(-400));
        assert_eq!(temp_c10(Val::Num(b"80")), None); // 80 C is out of range
        assert_eq!(kmh10(Val::Num(b"12.5")), Some(125));
        assert_eq!(kmh10(Val::Num(b"-1")), None);
        assert_eq!(kmh10(Val::Num(b"700")), None);
        assert_eq!(hpa10(Val::Num(b"1013.2")), Some(10132));
        assert_eq!(hpa10(Val::Num(b"3000")), None);
        assert_eq!(deg(Val::Num(b"270")), Some(270));
        assert_eq!(deg(Val::Num(b"361")), None);
        assert_eq!(pct(Val::Num(b"60")), Some(60));
        assert_eq!(pct(Val::Num(b"101")), None);
        assert_eq!(code(Val::Num(b"45")), Some(45));
        assert_eq!(code(Val::Num(b"200")), None);
    }

    #[test]
    fn time_unix_or_iso() {
        assert_eq!(time_val(Val::Num(b"1766577600")), Some(1_766_577_600));
        assert_eq!(
            time_val(Val::Str(b"2026-12-24T12:00")),
            crate::time::parse_iso(b"2026-12-24T12:00")
        );
        assert_eq!(time_val(Val::Str(b"not a time")), None);
        assert_eq!(time_val(Val::Bool(true)), None);
    }

    fn url_str(lat: i32, lon: i32) -> String {
        let mut b = [0u8; 640];
        let n = url(lat, lon, 7, 12, &mut b).unwrap();
        String::from_utf8(b[..n].to_vec()).unwrap()
    }

    #[test]
    fn urls_round_coordinates_and_carry_no_operator_data() {
        let u = url_str(51_507_400, -127_900);
        assert!(
            u.starts_with("https://api.open-meteo.com/v1/forecast?latitude=51.51&longitude=-0.13&")
        );
        assert!(u.contains("&forecast_days=7&timeformat=unixtime&timezone=GMT"));
        assert!(u.contains("current=temperature_2m"));
        assert!(u.contains("daily=weather_code"));
        assert!(u.contains("&hourly=temperature_2m,precipitation_probability"));
        assert!(u.contains("&forecast_hours=12"));
        // Nothing but the position is in it.
        assert!(!u.contains("apikey") && !u.contains("@"));
        // No hourly block when 0 hours asked for.
        let mut b0 = [0u8; 640];
        let n0 = url(0, 0, 7, 0, &mut b0).unwrap();
        let u0 = core::str::from_utf8(&b0[..n0]).unwrap();
        assert!(!u0.contains("hourly"));
        assert_eq!(u0, "https://api.open-meteo.com/v1/forecast?latitude=0&longitude=0&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,surface_pressure,wind_speed_10m,wind_direction_10m,wind_gusts_10m&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,wind_speed_10m_max,wind_direction_10m_dominant&forecast_days=7&timeformat=unixtime&timezone=GMT");
        // A buffer too small fits nothing.
        let mut small = [0u8; 40];
        assert_eq!(url(0, 0, 7, 12, &mut small), None);
        // forecast_days is clamped to 1..=16 and forecast_hours to 48.
        let mut b = [0u8; 640];
        let n = url(0, 0, 200, 200, &mut b).unwrap();
        let big = core::str::from_utf8(&b[..n]).unwrap();
        assert!(big.contains("forecast_days=16"));
        assert!(big.contains("forecast_hours=48"));
    }
}
