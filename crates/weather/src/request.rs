//! What the firmware sends and what it reads back from the answer's
//! headers. The request carries only [`USER_AGENT`] and [`accept`]: no
//! call sign, no e-mail, no other header that names the operator.

use crate::plan::Res;
use crate::store::{Pos, Weather};
use core::fmt::Write;
use hamclock::SliceWriter;

/// The `User-Agent` of every weather request: the product's name only.
/// The NWS requires a User-Agent that identifies the application and
/// invites (does not require) contact details; ShackBox sends none, so
/// nothing about the operator leaves the radio.
pub const USER_AGENT: &str = "ShackBox";

/// The NWS API's host and the SWPC services host.
pub const NWS_HOST: &str = "api.weather.gov";
pub const SWPC_HOST: &str = "services.swpc.noaa.gov";

pub const SWPC_KP: &str = "https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json";
pub const SWPC_F107: &str = "https://services.swpc.noaa.gov/json/f107_cm_flux.json";
pub const SWPC_GEOMAG: &str = "https://services.swpc.noaa.gov/text/daily-geomagnetic-indices.txt";
pub const SWPC_SCALES: &str = "https://services.swpc.noaa.gov/products/noaa-scales.json";

/// The `Accept` header for a resource: GeoJSON for the NWS (its default),
/// anything for SWPC.
pub fn accept(r: Res) -> &'static str {
    if r.is_nws() {
        "application/geo+json"
    } else {
        "*/*"
    }
}

/// Microdegrees as the NWS wants them: at most 4 decimals (it refuses
/// more), no trailing zeros (it redirects `41.5000` to `41.5`).
fn coord(w: &mut SliceWriter, e6: i32) {
    // Round to 1e-4 degree (100 microdegrees), halves away from zero.
    let v = i64::from(e6);
    let t = if v >= 0 { (v + 50) / 100 } else { (v - 50) / 100 };
    let neg = t < 0;
    let a = t.unsigned_abs();
    let (int, mut frac) = (a / 10_000, a % 10_000);
    let _ = write!(w, "{}{}", if neg && a != 0 { "-" } else { "" }, int);
    if frac != 0 {
        let mut digits = 4;
        while frac % 10 == 0 {
            frac /= 10;
            digits -= 1;
        }
        let _ = write!(w, ".{:0width$}", frac, width = digits);
    }
}

fn lat_lon(w: &mut SliceWriter, p: &Pos) {
    coord(w, p.lat_e6);
    w.put(b",");
    coord(w, p.lon_e6);
}

/// `https://api.weather.gov/points/{lat},{lon}` into `buf`; its length,
/// or `None` if it does not fit.
pub fn points_url(p: &Pos, buf: &mut [u8]) -> Option<usize> {
    let mut w = SliceWriter::new(buf);
    w.put(b"https://api.weather.gov/points/");
    lat_lon(&mut w, p);
    (!w.full).then_some(w.len)
}

/// `https://api.weather.gov/alerts/active?point={lat},{lon}`.
pub fn alerts_url(p: &Pos, buf: &mut [u8]) -> Option<usize> {
    let mut w = SliceWriter::new(buf);
    w.put(b"https://api.weather.gov/alerts/active?point=");
    lat_lon(&mut w, p);
    (!w.full).then_some(w.len)
}

/// `{stations_url without /stations}/../stations/{id}/observations/latest`:
/// `https://api.weather.gov/stations/{id}/observations/latest`.
pub fn obs_url(station: &[u8], buf: &mut [u8]) -> Option<usize> {
    if station.is_empty() || !station.iter().all(u8::is_ascii_alphanumeric) {
        return None;
    }
    let mut w = SliceWriter::new(buf);
    w.put(b"https://api.weather.gov/stations/");
    w.put(station);
    w.put(b"/observations/latest");
    (!w.full).then_some(w.len)
}

/// The URL for `r` into `buf`, from what `w` knows and where the radio is;
/// its length, or `None` when it cannot be made yet (no position, no grid,
/// no station) or does not fit. NWS URLs handed over by `/points` are
/// used when there are any (they were checked to be on the API's host);
/// otherwise they are built from the office and grid.
pub fn url_for(r: Res, w: &Weather, pos: Option<&Pos>, buf: &mut [u8]) -> Option<usize> {
    let fixed = |s: &str, buf: &mut [u8]| {
        let mut wr = SliceWriter::new(buf);
        wr.put(s.as_bytes());
        (!wr.full).then_some(wr.len)
    };
    match r {
        Res::Points => points_url(pos?, buf),
        Res::Alerts => alerts_url(pos?, buf),
        Res::Forecast | Res::Stations => {
            let p = w.point.as_ref()?;
            let given = if r == Res::Forecast { p.forecast_url.as_bytes() } else { p.stations_url.as_bytes() };
            let mut wr = SliceWriter::new(buf);
            if given.is_empty() {
                if p.office.is_empty() {
                    return None;
                }
                wr.put(b"https://api.weather.gov/gridpoints/");
                wr.put(p.office.as_bytes());
                let _ = write!(wr, "/{},{}/", p.grid_x, p.grid_y);
                wr.put(if r == Res::Forecast { b"forecast" } else { b"stations" });
            } else {
                wr.put(given);
            }
            (!wr.full).then_some(wr.len)
        }
        Res::Obs => obs_url(w.station.as_bytes(), buf),
        Res::Scales => fixed(SWPC_SCALES, buf),
        Res::Kp => fixed(SWPC_KP, buf),
        Res::F107 => fixed(SWPC_F107, buf),
        Res::Geomag => fixed(SWPC_GEOMAG, buf),
    }
}

/// The `max-age` of a `Cache-Control` header's value, in seconds:
/// `no-cache`/`no-store` give 0, no `max-age` gives `None`. `s-maxage`
/// (for shared caches) is not ours and is ignored.
pub fn cache_control_max_age(v: &[u8]) -> Option<u32> {
    let mut out = None;
    for d in v.split(|&c| c == b',') {
        let d = d.trim_ascii();
        if d.eq_ignore_ascii_case(b"no-cache") || d.eq_ignore_ascii_case(b"no-store") {
            return Some(0);
        }
        let Some(eq) = d.iter().position(|&c| c == b'=') else { continue };
        let (k, val) = (d.get(..eq).unwrap_or(b""), d.get(eq + 1..).unwrap_or(b""));
        if k.trim_ascii().eq_ignore_ascii_case(b"max-age") {
            out = seconds(val.trim_ascii().strip_prefix(b"\"").and_then(|s| s.strip_suffix(b"\"")).unwrap_or(val.trim_ascii()));
        }
    }
    out
}

/// A `Retry-After` given in seconds (the HTTP-date form gives `None`: the
/// planner then backs off on its own).
pub fn retry_after(v: &[u8]) -> Option<u32> {
    seconds(v.trim_ascii())
}

fn seconds(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 10 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let v = s.iter().fold(0u64, |a, &c| a * 10 + u64::from(c - b'0'));
    Some(u32::try_from(v).unwrap_or(u32::MAX))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::store::PosSrc;

    fn url(f: fn(&Pos, &mut [u8]) -> Option<usize>, lat: i32, lon: i32) -> String {
        let mut b = [0u8; 96];
        let n = f(&Pos { lat_e6: lat, lon_e6: lon, src: PosSrc::Gps }, &mut b).unwrap();
        String::from_utf8(b[..n].to_vec()).unwrap()
    }

    #[test]
    fn coordinates_four_decimals_no_trailing_zeros() {
        assert_eq!(url(points_url, 40_500_000, -75_500_000), "https://api.weather.gov/points/40.5,-75.5");
        assert_eq!(url(points_url, 40_123_456, -75_000_049), "https://api.weather.gov/points/40.1235,-75");
        assert_eq!(url(points_url, 40_000_000, -75_000_050), "https://api.weather.gov/points/40,-75.0001");
        assert_eq!(url(points_url, -49, 49), "https://api.weather.gov/points/0,0");
        assert_eq!(url(points_url, -500, 1_000), "https://api.weather.gov/points/-0.0005,0.001");
        assert_eq!(url(alerts_url, 40_500_000, -75_500_000), "https://api.weather.gov/alerts/active?point=40.5,-75.5");
        let mut small = [0u8; 20];
        assert_eq!(points_url(&Pos { lat_e6: 1, lon_e6: 1, src: PosSrc::Gps }, &mut small), None);
        let mut b = [0u8; 80];
        let n = obs_url(b"KXYZ", &mut b).unwrap();
        assert_eq!(&b[..n], b"https://api.weather.gov/stations/KXYZ/observations/latest");
        assert_eq!(obs_url(b"K/../x", &mut b), None);
    }

    #[test]
    fn headers() {
        assert_eq!(cache_control_max_age(b"public, max-age=3600, s-maxage=7200"), Some(3600));
        assert_eq!(cache_control_max_age(b"s-maxage=7200"), None);
        assert_eq!(cache_control_max_age(b"no-cache"), Some(0));
        assert_eq!(cache_control_max_age(b"public, Max-Age = \"120\""), Some(120));
        assert_eq!(cache_control_max_age(b"max-age=abc"), None);
        assert_eq!(cache_control_max_age(b"max-age=99999999999"), None);
        assert_eq!(retry_after(b" 5 "), Some(5));
        assert_eq!(retry_after(b"Wed, 21 Oct 2026 07:28:00 GMT"), None);
        assert_eq!(USER_AGENT, "ShackBox");
    }

    #[test]
    fn urls_for_each_resource() {
        let pos = Pos { lat_e6: 40_500_000, lon_e6: -75_500_000, src: PosSrc::Gps };
        let mut w = Weather::new();
        let mut b = [0u8; 128];
        let mut u = |r, w: &Weather, p: Option<&Pos>| url_for(r, w, p, &mut b).map(|n| String::from_utf8(b[..n].to_vec()).unwrap());
        assert_eq!(u(Res::Points, &w, None), None);
        assert_eq!(u(Res::Forecast, &w, Some(&pos)), None);
        assert_eq!(u(Res::Obs, &w, Some(&pos)), None);
        assert_eq!(u(Res::Kp, &w, None).as_deref(), Some(SWPC_KP));
        let mut pt = crate::nws::Point { office: crate::text::Text::from_plain(b"XYZ"), grid_x: 12, grid_y: 34, ..Default::default() };
        w.point = Some(pt);
        assert_eq!(u(Res::Forecast, &w, None).as_deref(), Some("https://api.weather.gov/gridpoints/XYZ/12,34/forecast"));
        assert_eq!(u(Res::Stations, &w, None).as_deref(), Some("https://api.weather.gov/gridpoints/XYZ/12,34/stations"));
        pt.forecast_url = crate::text::Text::from_plain(b"https://api.weather.gov/gridpoints/XYZ/12,34/forecast?x=1");
        w.point = Some(pt);
        assert_eq!(u(Res::Forecast, &w, None).as_deref(), Some("https://api.weather.gov/gridpoints/XYZ/12,34/forecast?x=1"));
    }
}
