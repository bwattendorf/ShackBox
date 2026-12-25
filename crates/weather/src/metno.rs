//! A reader for MET Norway's Locationforecast 2.0 `compact` answer
//! (api.met.no), a second global source for weather outside the United
//! States (the NWS reader in [`crate::nws`] is US-only; Open-Meteo is in
//! [`crate::openmeteo`]). Format as published in MET Norway's "General
//! Forecast Format" documentation, read 2026-12-24; see
//! docs/cloud/weather-metno.md and docs/PROVENANCE.md.
//!
//! MET Norway gives an hourly timeseries, not a daily forecast, so this
//! reader takes the first entry as the current conditions and builds a
//! per-UTC-day summary (high, low, precipitation total, a representative
//! weather symbol) from the hourly entries in one pass. Values arrive in
//! °C, m/s, hPa and mm and are turned into the crate's fixed units
//! (tenths of °C, tenths of km/h, tenths of hPa, tenths of mm), the same
//! inside units as the other readers, so one page and the same
//! [`crate::units`] conversions serve every source.
//!
//! MET Norway's Terms require an identifying `User-Agent`; ShackBox's is
//! `"ShackBox"` ([`crate::request::USER_AGENT`]), which names the
//! application (its terms invite, but do not require, a contact). Its
//! Terms also require honouring the `Expires` header and
//! `If-Modified-Since`; that is the firmware's job, not this reader's.
//!
//! `no_std`, no allocation. The body is untrusted: bad, cut or huge input
//! gives an error, never a panic; out-of-range values and unreadable text
//! are left out (`None`/empty), not guessed.

use crate::text::Text;
use crate::time::parse_iso;
use crate::units::div_round;
use hamclock::jscan::{Elems, Members, Val};

/// Where every request goes; the only host this reader serves.
pub const HOST: &str = "api.met.no";

/// The `compact` product has the parameters the page uses.
pub const PATH_PREFIX: &str = "/weatherapi/locationforecast/2.0/compact";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Not a JSON object (or cut short).
    NotJson,
    /// JSON, but no usable timeseries entry.
    Missing,
}

fn obj<'a>(o: &'a [u8], key: &[u8]) -> Option<&'a [u8]> {
    match Members::get(o, key)? {
        Val::Obj(v) => Some(v),
        _ => None,
    }
}

/// A temperature in tenths of °C from a `°C` number, within a sane range.
fn temp_c10(v: Val) -> Option<i16> {
    let c10 = v.scaled(1)?;
    (-1000..=700).contains(&c10).then_some(())?;
    i16::try_from(c10).ok()
}

/// A wind speed in m/s turned into tenths of km/h (1 m/s = 3.6 km/h).
/// Nothing on the ground blows past 600 km/h.
fn wind_kmh10(v: Val) -> Option<u16> {
    let ms_milli = v.scaled(3)?; // m/s in thousandths
    if ms_milli < 0 {
        return None;
    }
    let kmh10 = div_round(ms_milli.checked_mul(36)?, 1000);
    u16::try_from(kmh10).ok().filter(|k| *k <= 6000)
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

/// A precipitation amount in mm turned into tenths of mm (non-negative,
/// capped well above any real hourly rainfall).
fn precip_mm10(v: Val) -> Option<u16> {
    let mm10 = v.scaled(1)?;
    u16::try_from(mm10).ok().filter(|m| *m <= 20_000)
}

/// Current conditions, from the first timeseries entry.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Current {
    /// When these are valid, seconds since 1970 UTC; 0 unknown.
    pub time: u32,
    pub temp_c10: Option<i16>,
    pub rh: Option<u8>,
    pub wind_kmh10: Option<u16>,
    pub wind_dir: Option<u16>,
    pub press_hpa10: Option<u16>,
    /// The next-hour weather symbol code (`partlycloudy_day`); empty if
    /// none. See [`symbol_text`].
    pub symbol: Text<24>,
    /// Rain/snow in the next hour, tenths of mm.
    pub precip_mm10: Option<u16>,
}

/// One UTC day, built from the hourly entries that fall in it.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Day {
    /// The day's start, seconds since 1970 UTC.
    pub date: u32,
    pub hi_c10: Option<i16>,
    pub lo_c10: Option<i16>,
    /// Total rain/snow over the day's hourly entries, tenths of mm.
    pub precip_mm10: Option<u16>,
    /// A representative weather symbol (from the entry nearest midday).
    pub symbol: Text<24>,
    /// How far (hours) the chosen symbol's entry is from 12:00 UTC; used
    /// only while building, to keep the nearest-midday one.
    sym_dist: u8,
}

/// The first `N` days.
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
        const EMPTY: Day = Day {
            date: 0,
            hi_c10: None,
            lo_c10: None,
            precip_mm10: None,
            symbol: Text::new(),
            sym_dist: u8::MAX,
        };
        Daily {
            n: 0,
            days: [EMPTY; N],
        }
    }

    pub fn days(&self) -> &[Day] {
        self.days.get(..usize::from(self.n)).unwrap_or(&[])
    }
}

/// A whole forecast answer.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Forecast<const N: usize> {
    /// The point MET Norway answered for, microdegrees.
    pub lat_e6: i32,
    pub lon_e6: i32,
    /// Altitude, metres; `None` if the answer had none.
    pub alt_m: Option<i32>,
    pub current: Option<Current>,
    pub daily: Daily<N>,
}

impl<const N: usize> Default for Forecast<N> {
    fn default() -> Self {
        Self::new()
    }
}

/// One hourly entry's parsed instant fields, its next-hour symbol and
/// precipitation, and its time.
struct Entry<'a> {
    time: u32,
    temp_c10: Option<i16>,
    rh: Option<u8>,
    wind_kmh10: Option<u16>,
    wind_dir: Option<u16>,
    press_hpa10: Option<u16>,
    symbol: &'a [u8],
    precip_mm10: Option<u16>,
}

/// The `symbol_code` of a `next_X_hours` block's `summary`, if any.
fn symbol_of(block: Option<&[u8]>) -> Option<&[u8]> {
    obj(block?, b"summary")
        .and_then(|s| Members::get(s, b"symbol_code"))
        .and_then(Val::str)
}

/// Parse one timeseries element; `None` if it has no readable time.
fn entry(o: &[u8]) -> Option<Entry<'_>> {
    let time = Members::get(o, b"time")
        .and_then(Val::str)
        .and_then(parse_iso)?;
    let data = obj(o, b"data")?;
    let inst = obj(data, b"instant").and_then(|i| obj(i, b"details"));
    let g = |k: &[u8]| inst.and_then(|d| Members::get(d, k));
    // The next-hour block gives the symbol and precipitation; fall back to
    // the 6-hour block for the symbol if there is no 1-hour block.
    let n1 = obj(data, b"next_1_hours");
    let n6 = obj(data, b"next_6_hours");
    let symbol = symbol_of(n1).or_else(|| symbol_of(n6)).unwrap_or(b"");
    let precip = n1
        .and_then(|b| obj(b, b"details"))
        .and_then(|d| Members::get(d, b"precipitation_amount"))
        .and_then(precip_mm10);
    Some(Entry {
        time,
        temp_c10: g(b"air_temperature").and_then(temp_c10),
        rh: g(b"relative_humidity").and_then(pct),
        wind_kmh10: g(b"wind_speed").and_then(wind_kmh10),
        wind_dir: g(b"wind_from_direction").and_then(deg),
        press_hpa10: g(b"air_pressure_at_sea_level").and_then(hpa10),
        symbol,
        precip_mm10: precip,
    })
}

/// The start of the UTC day a timestamp falls in, and the hour within it.
fn day_and_hour(t: u32) -> (u32, u8) {
    let day = t - t % 86_400;
    let hour = ((t % 86_400) / 3600) as u8;
    (day, hour)
}

impl<const N: usize> Forecast<N> {
    pub const fn new() -> Self {
        Forecast {
            lat_e6: 0,
            lon_e6: 0,
            alt_m: None,
            current: None,
            daily: Daily::new(),
        }
    }

    /// Read an answer into `self`. On any error `self` is left as it was.
    /// `Missing` if there is no usable timeseries entry.
    pub fn parse_into(&mut self, body: &[u8]) -> Result<(), Error> {
        // Find geometry and the timeseries, and refuse a broken document.
        let mut m = Members::new(body);
        let mut coords: Option<&[u8]> = None;
        let mut series: Option<&[u8]> = None;
        for (k, v) in m.by_ref() {
            match (k, v) {
                (b"geometry", Val::Obj(g)) => {
                    if let Some(Val::Arr(c)) = Members::get(g, b"coordinates") {
                        coords = Some(c);
                    }
                }
                (b"properties", Val::Obj(p)) => {
                    if let Some(Val::Arr(ts)) = Members::get(p, b"timeseries") {
                        series = Some(ts);
                    }
                }
                _ => {}
            }
        }
        if m.failed {
            return Err(Error::NotJson);
        }
        let Some(series) = series else {
            return Err(Error::Missing);
        };

        // coordinates are [lon, lat, altitude].
        let (mut lon_e6, mut lat_e6, mut alt_m) = (0i32, 0i32, None);
        if let Some(c) = coords {
            let mut it = Elems::new(c);
            lon_e6 = it
                .next()
                .and_then(|v| v.scaled(6))
                .and_then(|v| i32::try_from(v).ok())
                .unwrap_or(0);
            lat_e6 = it
                .next()
                .and_then(|v| v.scaled(6))
                .and_then(|v| i32::try_from(v).ok())
                .unwrap_or(0);
            alt_m = it
                .next()
                .and_then(|v| v.scaled(0))
                .and_then(|v| i32::try_from(v).ok());
        }

        let mut current: Option<Current> = None;
        let mut daily = Daily::<N>::new();
        let mut it = Elems::new(series);
        let mut overflow = false; // seen a day past the N we keep
        for v in it.by_ref() {
            let Val::Obj(o) = v else { continue };
            let Some(e) = entry(o) else { continue };
            if current.is_none() {
                current = Some(Current {
                    time: e.time,
                    temp_c10: e.temp_c10,
                    rh: e.rh,
                    wind_kmh10: e.wind_kmh10,
                    wind_dir: e.wind_dir,
                    press_hpa10: e.press_hpa10,
                    symbol: Text::from_json(e.symbol),
                    precip_mm10: e.precip_mm10,
                });
            }
            if !overflow {
                add_to_day(&mut daily, &e, &mut overflow);
            }
        }
        if it.failed {
            return Err(Error::NotJson);
        }
        if current.is_none() && daily.n == 0 {
            return Err(Error::Missing);
        }
        self.lat_e6 = lat_e6;
        self.lon_e6 = lon_e6;
        self.alt_m = alt_m;
        self.current = current;
        self.daily = daily;
        Ok(())
    }
}

/// Fold one hourly entry into its UTC day's running summary. Sets
/// `overflow` once an entry falls beyond the `N` days kept.
fn add_to_day<const N: usize>(daily: &mut Daily<N>, e: &Entry, overflow: &mut bool) {
    let (day, hour) = day_and_hour(e.time);
    let n = usize::from(daily.n);
    // Find or open the slot for this day. Entries are time-ordered, so the
    // day is either the last open one or a new one after it.
    let idx = match daily.days.get(n.wrapping_sub(1)) {
        Some(last) if n > 0 && last.date == day => n - 1,
        _ => {
            if n >= N {
                *overflow = true;
                return;
            }
            let Some(slot) = daily.days.get_mut(n) else {
                *overflow = true;
                return;
            };
            slot.date = day;
            daily.n = u8::try_from(n + 1).unwrap_or(u8::MAX);
            n
        }
    };
    let Some(d) = daily.days.get_mut(idx) else {
        return;
    };
    if let Some(t) = e.temp_c10 {
        d.hi_c10 = Some(d.hi_c10.map_or(t, |h| h.max(t)));
        d.lo_c10 = Some(d.lo_c10.map_or(t, |l| l.min(t)));
    }
    if let Some(p) = e.precip_mm10 {
        d.precip_mm10 = Some(d.precip_mm10.unwrap_or(0).saturating_add(p));
    }
    // Keep the symbol from the entry nearest 12:00 UTC.
    let dist = hour.abs_diff(12);
    if !e.symbol.is_empty() && dist <= d.sym_dist {
        d.symbol = Text::from_json(e.symbol);
        d.sym_dist = dist;
    }
}

/// A short, plain-English name for a MET Norway weather symbol code's base
/// (the `_day`/`_night`/`_polartwilight` suffix removed); our own wording,
/// nothing copied. `None` for a code not in the table, so the caller can
/// show the raw symbol. The symbol codes themselves are functional
/// identifiers (clearsky, cloudy, rain).
pub fn symbol_text(code: &[u8]) -> Option<&'static str> {
    let base = [&b"_day"[..], &b"_night"[..], &b"_polartwilight"[..]]
        .iter()
        .find_map(|s| code.strip_suffix(*s))
        .unwrap_or(code);
    Some(match base {
        b"clearsky" => "Clear",
        b"fair" => "Fair",
        b"partlycloudy" => "Partly cloudy",
        b"cloudy" => "Cloudy",
        b"fog" => "Fog",
        b"lightrain" => "Light rain",
        b"rain" => "Rain",
        b"heavyrain" => "Heavy rain",
        b"lightrainshowers" => "Light showers",
        b"rainshowers" => "Showers",
        b"heavyrainshowers" => "Heavy showers",
        b"lightsleet" => "Light sleet",
        b"sleet" => "Sleet",
        b"heavysleet" => "Heavy sleet",
        b"lightsleetshowers" => "Light sleet showers",
        b"sleetshowers" => "Sleet showers",
        b"heavysleetshowers" => "Heavy sleet showers",
        b"lightsnow" => "Light snow",
        b"snow" => "Snow",
        b"heavysnow" => "Heavy snow",
        b"lightsnowshowers" => "Light snow showers",
        b"snowshowers" => "Snow showers",
        b"heavysnowshowers" => "Heavy snow showers",
        b"rainandthunder" | b"rainshowersandthunder" => "Thunderstorm",
        b"heavyrainandthunder" | b"heavyrainshowersandthunder" => "Severe thunderstorm",
        _ => return None,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn wind_and_ranges() {
        // 2.5 m/s = 9.0 km/h = 90 tenths.
        assert_eq!(wind_kmh10(Val::Num(b"2.5")), Some(90));
        assert_eq!(wind_kmh10(Val::Num(b"10")), Some(360));
        assert_eq!(wind_kmh10(Val::Num(b"-1")), None);
        assert_eq!(temp_c10(Val::Num(b"20.7")), Some(207));
        assert_eq!(hpa10(Val::Num(b"1020.5")), Some(10205));
        assert_eq!(deg(Val::Num(b"151.8")), Some(152)); // rounds to nearest
        assert_eq!(deg(Val::Num(b"320")), Some(320));
        assert_eq!(pct(Val::Num(b"48.6")), Some(49)); // rounds to nearest
        assert_eq!(precip_mm10(Val::Num(b"0.0")), Some(0));
        assert_eq!(precip_mm10(Val::Num(b"1.2")), Some(12));
        assert_eq!(precip_mm10(Val::Num(b"-0.1")), None);
    }

    #[test]
    fn symbols() {
        assert_eq!(symbol_text(b"partlycloudy_day"), Some("Partly cloudy"));
        assert_eq!(symbol_text(b"clearsky_night"), Some("Clear"));
        assert_eq!(symbol_text(b"heavysnow"), Some("Heavy snow"));
        assert_eq!(symbol_text(b"rainandthunder_day"), Some("Thunderstorm"));
        assert_eq!(symbol_text(b"somethingnew_day"), None);
        assert_eq!(symbol_text(b""), None);
    }

    #[test]
    fn day_and_hour_splits() {
        // 1970-01-02 00:00 UTC.
        assert_eq!(day_and_hour(86_400), (86_400, 0));
        assert_eq!(day_and_hour(86_400 + 12 * 3600), (86_400, 12));
        assert_eq!(day_and_hour(86_400 + 23 * 3600 + 59 * 60), (86_400, 23));
    }
}
