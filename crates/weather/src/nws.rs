//! Readers for the US National Weather Service API's answers
//! (api.weather.gov; formats as published in its documentation and
//! OpenAPI description, read 2026-12-20; see docs/cloud/weather.md).
//!
//! Each reader takes one whole answer. Both of the API's JSON layouts are
//! read: GeoJSON (the default, values under `properties`) and JSON-LD
//! (values at the top). Numbers come either plain (`"temperature": 34`
//! with `"temperatureUnit": "F"`, `"windSpeed": "5 to 10 mph"`) or as
//! quantitative values (`{"unitCode": "wmoUnit:degC", "value": 1.1}`);
//! both are read, and every value is turned into the crate's fixed units
//! (tenths of °C, tenths of km/h, tenths of hPa, metres). A value the
//! reader cannot use is left out (`None`), not guessed.
//!
//! An error answer (`application/problem+json`: `type`, `title`,
//! `status`, `detail`) is reported as [`Error::Problem`] with its status.

use crate::text::Text;
use crate::time::parse_iso;
use crate::units::{div_round, f10_to_c10};
use hamclock::jscan::{Elems, Members, Val};

/// Where every URL the NWS hands us must point; anything else is refused,
/// so an answer cannot send the radio to another host.
pub const API_BASE: &[u8] = b"https://api.weather.gov/";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Not a JSON object (or cut short).
    NotJson,
    /// An error answer with this HTTP status (0 if it had none).
    Problem(u16),
    /// JSON, but a value the page needs is missing.
    Missing,
}

/// The values of a GeoJSON feature (`properties`) or a JSON-LD document.
fn props(body: &[u8]) -> Result<&[u8], Error> {
    let mut m = Members::new(body);
    let mut props = None;
    let mut status = None;
    let mut title = false;
    for (k, v) in m.by_ref() {
        match (k, v) {
            (b"properties", Val::Obj(o)) => props = Some(o),
            (b"status", v) => status = v.scaled(0),
            (b"title", Val::Str(_)) => title = true,
            _ => {}
        }
    }
    if m.failed {
        return Err(Error::NotJson);
    }
    if let Some(p) = props {
        return Ok(p);
    }
    if title && status.is_some() {
        return Err(Error::Problem(
            status.and_then(|s| u16::try_from(s).ok()).unwrap_or(0),
        ));
    }
    Ok(body)
}

/// A problem+json answer's status, if `body` is one.
pub fn problem(body: &[u8]) -> Option<u16> {
    match props(body) {
        Err(Error::Problem(s)) => Some(s),
        _ => None,
    }
}

fn get<'a>(o: &'a [u8], key: &[u8]) -> Option<Val<'a>> {
    Members::get(o, key)
}

fn get_str<'a>(o: &'a [u8], key: &[u8]) -> Option<&'a [u8]> {
    get(o, key).and_then(Val::str)
}

fn get_obj<'a>(o: &'a [u8], key: &[u8]) -> Option<&'a [u8]> {
    match get(o, key)? {
        Val::Obj(v) => Some(v),
        _ => None,
    }
}

/// A quantitative value's unit and number (`value`, else `maxValue`).
fn qv<'a>(o: &'a [u8]) -> Option<(&'a [u8], Val<'a>)> {
    let unit = get_str(o, b"unitCode").unwrap_or(b"");
    let v = get(o, b"value")
        .filter(|v| *v != Val::Null)
        .or_else(|| get(o, b"maxValue"))
        .filter(|v| *v != Val::Null)?;
    Some((unit, v))
}

fn strip_unit(u: &[u8]) -> &[u8] {
    u.strip_prefix(b"wmoUnit:")
        .or_else(|| u.strip_prefix(b"unit:"))
        .unwrap_or(u)
}

/// A temperature in tenths of °C, from a number and its unit.
fn temp_c10(unit: &[u8], v: Val) -> Option<i16> {
    let c10 = match strip_unit(unit) {
        b"degC" | b"C" => v.scaled(1)?,
        b"degF" | b"F" => f10_to_c10(v.scaled(1)?),
        _ => return None,
    };
    if !(-1000..=700).contains(&c10) {
        return None;
    }
    i16::try_from(c10).ok()
}

/// A speed in tenths of km/h, from its number in thousandths and its unit.
fn speed_kmh10(unit: &[u8], milli: i64) -> Option<u16> {
    let (num, den) = match strip_unit(unit) {
        b"km_h-1" | b"km/h" | b"kmh" => (1, 100),
        b"m_s-1" | b"m/s" => (36, 1000),
        b"mph" | b"mi_h-1" => (1_609_344, 100_000_000),
        b"kn" | b"kt" | b"knots" => (1852, 100_000),
        _ => return None,
    };
    if milli < 0 {
        return None;
    }
    let v = div_round(milli.checked_mul(num)?, den);
    // Nothing on the ground blows past 600 km/h.
    u16::try_from(v).ok().filter(|v| *v <= 6000)
}

fn qv_speed(o: &[u8]) -> Option<u16> {
    let (u, v) = qv(o)?;
    speed_kmh10(u, v.scaled(3)?)
}

fn qv_temp(o: &[u8]) -> Option<i16> {
    let (u, v) = qv(o)?;
    temp_c10(u, v)
}

/// Degrees of a 16-point compass name (`NNW`), rounded.
pub fn compass_deg(name: &[u8]) -> Option<u16> {
    const NAMES: [&[u8]; 16] = [
        b"N", b"NNE", b"NE", b"ENE", b"E", b"ESE", b"SE", b"SSE", b"S", b"SSW", b"SW", b"WSW",
        b"W", b"WNW", b"NW", b"NNW",
    ];
    let i = NAMES.iter().position(|n| *n == name)?;
    // i * 22.5, rounded half up.
    u16::try_from((i * 45).div_ceil(2)).ok()
}

/// The 16-point compass name of a direction in degrees.
pub fn compass_name(deg: u16) -> &'static str {
    const NAMES: [&str; 16] = [
        "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE", "S", "SSW", "SW", "WSW", "W", "WNW",
        "NW", "NNW",
    ];
    let i = ((u32::from(deg % 360) * 2 + 22) / 45) % 16;
    NAMES.get(i as usize).copied().unwrap_or("N")
}

/// A URL the NWS gave, kept only if it is on the API's host and plain.
fn api_url<const N: usize>(u: Option<&[u8]>) -> Text<N> {
    match u {
        Some(u)
            if u.starts_with(API_BASE)
                && u.len() <= Text::<N>::cap()
                && u.iter()
                    .all(|c| c.is_ascii_graphic() && !matches!(c, b'"' | b'\\' | b'<' | b'>')) =>
        {
            Text::from_plain(u)
        }
        _ => Text::new(),
    }
}

/// The last part of a URL path (`.../stations/KBOS` gives `KBOS`).
fn last_segment(u: &[u8]) -> &[u8] {
    u.rsplit(|&c| c == b'/').next().unwrap_or(b"")
}

/// What `/points/{lat},{lon}` says about a place.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Point {
    /// Forecast office (`BOX`).
    pub office: Text<4>,
    pub grid_x: u16,
    pub grid_y: u16,
    pub forecast_url: Text<96>,
    pub hourly_url: Text<104>,
    pub stations_url: Text<96>,
    /// The nearest place's name and state, for the page's heading.
    pub city: Text<24>,
    pub state: Text<4>,
}

/// Read a `/points` answer. `Missing` if it has no office and grid.
pub fn parse_point(body: &[u8]) -> Result<Point, Error> {
    let p = props(body)?;
    let office = get_str(p, b"gridId")
        .or_else(|| get_str(p, b"cwa"))
        .ok_or(Error::Missing)?;
    let gx = get(p, b"gridX")
        .and_then(|v| v.scaled(0))
        .and_then(|v| u16::try_from(v).ok())
        .ok_or(Error::Missing)?;
    let gy = get(p, b"gridY")
        .and_then(|v| v.scaled(0))
        .and_then(|v| u16::try_from(v).ok())
        .ok_or(Error::Missing)?;
    if office.is_empty() || office.len() > 4 || !office.iter().all(u8::is_ascii_alphanumeric) {
        return Err(Error::Missing);
    }
    let rel = get_obj(p, b"relativeLocation");
    let rel = rel.map(|r| get_obj(r, b"properties").unwrap_or(r));
    Ok(Point {
        office: Text::from_plain(office),
        grid_x: gx,
        grid_y: gy,
        forecast_url: api_url(get_str(p, b"forecast")),
        hourly_url: api_url(get_str(p, b"forecastHourly")),
        stations_url: api_url(get_str(p, b"observationStations")),
        city: rel
            .and_then(|r| get_str(r, b"city"))
            .map(Text::from_json)
            .unwrap_or_default(),
        state: rel
            .and_then(|r| get_str(r, b"state"))
            .map(Text::from_json)
            .unwrap_or_default(),
    })
}

/// One forecast period (12 hours for the daily forecast, one hour for the
/// hourly one).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Period {
    pub start: u32,
    pub end: u32,
    pub is_day: bool,
    /// Tenths of °C.
    pub temp_c10: Option<i16>,
    /// Chance of precipitation, percent.
    pub pop: Option<u8>,
    /// Wind speed range, tenths of km/h (`lo` == `hi` for one number).
    pub wind_lo: Option<u16>,
    pub wind_hi: Option<u16>,
    /// Wind direction, degrees (from a compass name).
    pub wind_dir: Option<u16>,
    /// `Tonight`, `Monday Night` (empty for hourly periods).
    pub name: Text<16>,
    /// `Chance Snow Showers`.
    pub short: Text<64>,
}

/// `"5 to 10 mph"`, `"10 mph"`, `"15 km/h"`, `"Calm"`: (low, high).
fn wind_text(s: &[u8]) -> Option<(u16, u16)> {
    if s.eq_ignore_ascii_case(b"calm") {
        return Some((0, 0));
    }
    let mut nums = [0i64; 2];
    let mut n = 0;
    let mut unit: &[u8] = b"";
    for w in s.split(|&c| c == b' ').filter(|w| !w.is_empty()) {
        if let Some(v) = hamclock::num::scaled(w, 3) {
            if n >= 2 {
                return None;
            }
            if let Some(slot) = nums.get_mut(n) {
                *slot = v;
            }
            n += 1;
        } else if w != b"to" {
            unit = w;
        }
    }
    let lo = speed_kmh10(unit, *nums.first()?)?;
    let hi = if n == 2 {
        speed_kmh10(unit, *nums.get(1)?)?
    } else {
        lo
    };
    (n > 0).then_some((lo.min(hi), lo.max(hi)))
}

fn wind_qv(o: &[u8]) -> Option<(u16, u16)> {
    let u = get_str(o, b"unitCode").unwrap_or(b"");
    let one = |k: &[u8]| {
        get(o, k)
            .filter(|v| *v != Val::Null)
            .and_then(|v| v.scaled(3))
            .and_then(|m| speed_kmh10(u, m))
    };
    match (one(b"minValue"), one(b"maxValue"), one(b"value")) {
        (Some(a), Some(b), _) => Some((a.min(b), a.max(b))),
        (_, _, Some(v)) => Some((v, v)),
        _ => None,
    }
}

fn parse_period(o: &[u8]) -> Option<Period> {
    let start = get_str(o, b"startTime").and_then(parse_iso)?;
    let end = get_str(o, b"endTime").and_then(parse_iso).unwrap_or(start);
    let temp = match get(o, b"temperature") {
        Some(Val::Obj(q)) => qv_temp(q),
        Some(v @ Val::Num(_)) => temp_c10(get_str(o, b"temperatureUnit").unwrap_or(b"F"), v),
        _ => None,
    };
    let pop = get_obj(o, b"probabilityOfPrecipitation")
        .and_then(qv)
        .and_then(|(_, v)| v.scaled(0))
        .and_then(|v| u8::try_from(v).ok())
        .filter(|v| *v <= 100);
    let wind = match get(o, b"windSpeed") {
        Some(Val::Str(s)) => wind_text(s),
        Some(Val::Obj(q)) => wind_qv(q),
        _ => None,
    };
    Some(Period {
        start,
        end,
        is_day: get(o, b"isDaytime") == Some(Val::Bool(true)),
        temp_c10: temp,
        pop,
        wind_lo: wind.map(|w| w.0),
        wind_hi: wind.map(|w| w.1),
        wind_dir: get_str(o, b"windDirection").and_then(compass_deg),
        name: get_str(o, b"name").map(Text::from_json).unwrap_or_default(),
        short: get_str(o, b"shortForecast")
            .map(Text::from_json)
            .unwrap_or_default(),
    })
}

/// The first `N` periods of a forecast.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Forecast<const N: usize> {
    /// When the NWS made it (`updated`, else `generatedAt`); 0 unknown.
    pub updated: u32,
    pub n: u8,
    pub periods: [Period; N],
}

impl<const N: usize> Default for Forecast<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Forecast<N> {
    pub const fn new() -> Self {
        Forecast {
            updated: 0,
            n: 0,
            periods: [Period {
                start: 0,
                end: 0,
                is_day: false,
                temp_c10: None,
                pop: None,
                wind_lo: None,
                wind_hi: None,
                wind_dir: None,
                name: Text::new(),
                short: Text::new(),
            }; N],
        }
    }

    pub fn periods(&self) -> &[Period] {
        self.periods.get(..usize::from(self.n)).unwrap_or(&[])
    }

    /// Read a `/forecast` or `/forecast/hourly` answer into `self`. On an
    /// error `self` is left as it was (the last good forecast stays).
    /// Periods that cannot be read are skipped; `Missing` if none can.
    pub fn parse_into(&mut self, body: &[u8]) -> Result<(), Error> {
        let p = props(body)?;
        let Some(Val::Arr(list)) = get(p, b"periods") else {
            return Err(Error::Missing);
        };
        // First pass: is the list whole, and does it hold a usable period?
        let mut it = Elems::new(list);
        let mut usable = 0usize;
        for v in it.by_ref() {
            if let Val::Obj(o) = v {
                usable += usize::from(parse_period(o).is_some());
            }
        }
        if it.failed {
            return Err(Error::NotJson);
        }
        if usable == 0 {
            return Err(Error::Missing);
        }
        self.updated = get_str(p, b"updated")
            .or_else(|| get_str(p, b"generatedAt"))
            .and_then(parse_iso)
            .unwrap_or(0);
        let mut n = 0usize;
        for o in Elems::new(list).filter_map(|v| if let Val::Obj(o) = v { Some(o) } else { None }) {
            let Some(per) = parse_period(o) else { continue };
            let Some(slot) = self.periods.get_mut(n) else {
                break;
            };
            *slot = per;
            n += 1;
        }
        self.n = u8::try_from(n).unwrap_or(u8::MAX);
        Ok(())
    }
}

/// The station to read current conditions from: the first one in a
/// `/gridpoints/.../stations` answer (nearest first, as the NWS lists
/// them). `Missing` if none.
pub fn parse_stations(body: &[u8]) -> Result<Text<8>, Error> {
    let mut m = Members::new(body);
    let mut found: Option<&[u8]> = None;
    let mut status = None;
    for (k, v) in m.by_ref() {
        match (k, v) {
            (b"features" | b"@graph", Val::Arr(a)) if found.is_none() => {
                for f in Elems::new(a) {
                    let Val::Obj(f) = f else { continue };
                    let p = get_obj(f, b"properties").unwrap_or(f);
                    if let Some(id) = get_str(p, b"stationIdentifier") {
                        found = Some(id);
                        break;
                    }
                }
            }
            (b"observationStations", Val::Arr(a)) if found.is_none() => {
                found = Elems::new(a).find_map(Val::str).map(last_segment);
            }
            (b"status", v) => status = v.scaled(0),
            _ => {}
        }
    }
    if m.failed {
        return Err(Error::NotJson);
    }
    match found {
        Some(id) if !id.is_empty() && id.len() <= 8 && id.iter().all(u8::is_ascii_alphanumeric) => {
            Ok(Text::from_plain(id))
        }
        _ => match status {
            Some(s) => Err(Error::Problem(u16::try_from(s).unwrap_or(0))),
            None => Err(Error::Missing),
        },
    }
}

/// Current conditions at a station (`/stations/{id}/observations/latest`).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Obs {
    pub time: u32,
    pub station: Text<8>,
    /// `Light Snow`.
    pub text: Text<32>,
    pub temp_c10: Option<i16>,
    pub dew_c10: Option<i16>,
    /// Wind chill or heat index when given (tenths of °C).
    pub feels_c10: Option<i16>,
    pub wind_dir: Option<u16>,
    pub wind_kmh10: Option<u16>,
    pub gust_kmh10: Option<u16>,
    /// Station pressure, else sea-level pressure; tenths of hPa.
    pub press_hpa10: Option<u16>,
    /// Relative humidity, percent.
    pub rh: Option<u8>,
    /// Visibility, metres.
    pub vis_m: Option<u32>,
}

fn qv_pressure(o: &[u8]) -> Option<u16> {
    let (u, v) = qv(o)?;
    let hpa10 = match strip_unit(u) {
        b"Pa" => div_round(v.scaled(2)?, 1000),
        b"hPa" => v.scaled(1)?,
        _ => return None,
    };
    u16::try_from(hpa10)
        .ok()
        .filter(|p| (5000..=12000).contains(p))
}

fn qv_metres(o: &[u8]) -> Option<u32> {
    let (u, v) = qv(o)?;
    let m = match strip_unit(u) {
        b"m" => v.scaled(0)?,
        b"km" => v.scaled(3)?,
        _ => return None,
    };
    u32::try_from(m).ok()
}

/// Read an observation answer. `Missing` if it has no time.
pub fn parse_obs(body: &[u8]) -> Result<Obs, Error> {
    let p = props(body)?;
    let time = get_str(p, b"timestamp")
        .and_then(parse_iso)
        .ok_or(Error::Missing)?;
    let o = |k: &[u8]| get_obj(p, k);
    let station = get_str(p, b"stationId")
        .or_else(|| get_str(p, b"station").map(last_segment))
        .filter(|s| s.len() <= 8 && s.iter().all(u8::is_ascii_alphanumeric));
    Ok(Obs {
        time,
        station: station.map(Text::from_plain).unwrap_or_default(),
        text: get_str(p, b"textDescription")
            .map(Text::from_json)
            .unwrap_or_default(),
        temp_c10: o(b"temperature").and_then(qv_temp),
        dew_c10: o(b"dewpoint").and_then(qv_temp),
        feels_c10: o(b"windChill")
            .and_then(qv_temp)
            .or_else(|| o(b"heatIndex").and_then(qv_temp)),
        wind_dir: o(b"windDirection")
            .and_then(qv)
            .and_then(|(_, v)| v.scaled(0))
            .and_then(|d| u16::try_from(d).ok())
            .filter(|d| *d <= 360),
        wind_kmh10: o(b"windSpeed").and_then(qv_speed),
        gust_kmh10: o(b"windGust").and_then(qv_speed),
        press_hpa10: o(b"barometricPressure")
            .and_then(qv_pressure)
            .or_else(|| o(b"seaLevelPressure").and_then(qv_pressure)),
        rh: o(b"relativeHumidity")
            .and_then(qv)
            .and_then(|(_, v)| v.scaled(0))
            .and_then(|v| u8::try_from(v).ok())
            .filter(|v| *v <= 100),
        vis_m: o(b"visibility").and_then(qv_metres),
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn compass() {
        assert_eq!(compass_deg(b"N"), Some(0));
        assert_eq!(compass_deg(b"NNE"), Some(23));
        assert_eq!(compass_deg(b"E"), Some(90));
        assert_eq!(compass_deg(b"NNW"), Some(338));
        assert_eq!(compass_deg(b"X"), None);
        for n in [&b"N"[..], b"ENE", b"SW", b"WNW", b"NNW"] {
            assert_eq!(compass_name(compass_deg(n).unwrap()).as_bytes(), n);
        }
        assert_eq!(compass_name(359), "N");
        assert_eq!(compass_name(360), "N");
    }

    #[test]
    fn wind_strings() {
        assert_eq!(wind_text(b"5 to 10 mph"), Some((80, 161)));
        assert_eq!(wind_text(b"10 mph"), Some((161, 161)));
        assert_eq!(wind_text(b"15 km/h"), Some((150, 150)));
        assert_eq!(wind_text(b"20 to 10 km/h"), Some((100, 200)));
        assert_eq!(wind_text(b"Calm"), Some((0, 0)));
        assert_eq!(wind_text(b"10 furlongs"), None);
        assert_eq!(wind_text(b"1 2 3 mph"), None);
        assert_eq!(wind_text(b"mph"), None);
        assert_eq!(wind_text(b""), None);
        assert_eq!(wind_text(b"99999999 mph"), None);
    }

    #[test]
    fn speeds_in_every_unit() {
        assert_eq!(speed_kmh10(b"wmoUnit:km_h-1", 18_360), Some(184));
        assert_eq!(speed_kmh10(b"wmoUnit:m_s-1", 10_000), Some(360));
        assert_eq!(speed_kmh10(b"mph", 10_000), Some(161));
        assert_eq!(speed_kmh10(b"kt", 10_000), Some(185));
        assert_eq!(speed_kmh10(b"kt", -1), None);
        assert_eq!(speed_kmh10(b"kt", i64::MAX), None);
    }

    #[test]
    fn urls_off_the_api_host_are_dropped() {
        let ok: Text<96> = api_url(Some(b"https://api.weather.gov/gridpoints/BOX/1,2/forecast"));
        assert!(!ok.is_empty());
        for bad in [
            &b"http://api.weather.gov/x"[..],
            b"https://api.weather.gov.evil.example/x",
            b"https://evil.example/",
            b"https://api.weather.gov/a b",
        ] {
            let t: Text<96> = api_url(Some(bad));
            assert!(t.is_empty(), "{:?}", core::str::from_utf8(bad));
        }
    }
}
