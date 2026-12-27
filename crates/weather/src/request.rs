//! What the firmware sends and what it reads back from the answer's
//! headers. The request carries only `Host`, [`USER_AGENT`], [`accept`]
//! and `Connection: close`: no call sign, no e-mail, no cookie, no other
//! header that names the operator. The radio's position does go to the
//! NWS, in the `/points` and `/alerts` URLs (rounded to 4 decimals, about
//! 11 m), as it must for a local forecast.

use crate::openmeteo;
use crate::plan::Res;
use crate::store::{Pos, Weather};
use core::fmt::Write;
use hamclock::SliceWriter;

/// Days of the daily forecast the world ([`Res::World`]) request asks for
/// (the page shows today and the next three days).
pub const WORLD_DAYS: u8 = 4;
/// Hours of the hour-by-hour forecast the world request asks for.
pub const WORLD_HOURS: u8 = 12;

/// The `User-Agent` of every weather request: the product's name only,
/// no version. The NWS requires a User-Agent that
/// identifies the application and invites (does not require) contact
/// details; ShackBox sends none, so nothing about the operator leaves the
/// radio.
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
    let t = if v >= 0 {
        (v + 50) / 100
    } else {
        (v - 50) / 100
    };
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
            let given = if r == Res::Forecast {
                p.forecast_url.as_bytes()
            } else {
                p.stations_url.as_bytes()
            };
            let mut wr = SliceWriter::new(buf);
            if given.is_empty() {
                if p.office.is_empty() {
                    return None;
                }
                wr.put(b"https://api.weather.gov/gridpoints/");
                wr.put(p.office.as_bytes());
                let _ = write!(wr, "/{},{}/", p.grid_x, p.grid_y);
                wr.put(if r == Res::Forecast {
                    b"forecast"
                } else {
                    b"stations"
                });
            } else {
                wr.put(given);
            }
            (!wr.full).then_some(wr.len)
        }
        Res::Obs => obs_url(w.station.as_bytes(), buf),
        Res::World => {
            let p = pos?;
            openmeteo::url(p.lat_e6, p.lon_e6, WORLD_DAYS, WORLD_HOURS, buf)
        }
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
        let Some(eq) = d.iter().position(|&c| c == b'=') else {
            continue;
        };
        let (k, val) = (d.get(..eq).unwrap_or(b""), d.get(eq + 1..).unwrap_or(b""));
        if k.trim_ascii().eq_ignore_ascii_case(b"max-age") {
            out = seconds(
                val.trim_ascii()
                    .strip_prefix(b"\"")
                    .and_then(|s| s.strip_suffix(b"\""))
                    .unwrap_or(val.trim_ascii()),
            );
        }
    }
    out
}

/// A `Retry-After` given in seconds (the HTTP-date form gives `None`: the
/// planner then backs off on its own).
pub fn retry_after(v: &[u8]) -> Option<u32> {
    seconds(v.trim_ascii())
}

/// An HTTP date in the IMF-fixdate form (`Wed, 21 Oct 2026 07:28:00 GMT`,
/// the only form a sender may use) as seconds since 1970 UTC; `None` for
/// anything else (the obsolete forms included).
pub fn http_date(v: &[u8]) -> Option<u32> {
    let v = v.trim_ascii();
    if v.len() != 29
        || v.get(3) != Some(&b',')
        || v.get(4) != Some(&b' ')
        || v.get(25..) != Some(b" GMT".as_slice())
    {
        return None;
    }
    const DAYS: [&[u8]; 7] = [b"Mon", b"Tue", b"Wed", b"Thu", b"Fri", b"Sat", b"Sun"];
    const MONTHS: [&[u8]; 12] = [
        b"Jan", b"Feb", b"Mar", b"Apr", b"May", b"Jun", b"Jul", b"Aug", b"Sep", b"Oct", b"Nov",
        b"Dec",
    ];
    let wd = v.get(..3)?;
    if !DAYS.contains(&wd) {
        return None;
    }
    let num = |a: usize, b: usize| seconds(v.get(a..b)?);
    let sep = |i: usize, c: u8| v.get(i) == Some(&c);
    if !(sep(7, b' ') && sep(11, b' ') && sep(16, b' ') && sep(19, b':') && sep(22, b':')) {
        return None;
    }
    let mon = MONTHS.iter().position(|m| Some(*m) == v.get(8..11))? as u32 + 1;
    let (d, y, h, mi, s) = (
        num(5, 7)?,
        num(12, 16)?,
        num(17, 19)?,
        num(20, 22)?,
        num(23, 25)?,
    );
    if !(1..=31).contains(&d) || h > 23 || mi > 59 || s > 60 {
        return None;
    }
    hamclock::time::unix(i32::try_from(y).ok()?, mon, d, h, mi, s.min(59))
}

/// The host of a weather URL the planner asks for.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Host {
    Nws,
    Swpc,
    /// Open-Meteo (the world forecast source, [`openmeteo::HOST`]).
    World,
}

impl Host {
    pub fn name(self) -> &'static str {
        match self {
            Host::Nws => NWS_HOST,
            Host::Swpc => SWPC_HOST,
            Host::World => openmeteo::HOST,
        }
    }

    fn of(h: &[u8]) -> Option<Host> {
        if h.eq_ignore_ascii_case(NWS_HOST.as_bytes()) {
            Some(Host::Nws)
        } else if h.eq_ignore_ascii_case(SWPC_HOST.as_bytes()) {
            Some(Host::Swpc)
        } else if h.eq_ignore_ascii_case(openmeteo::HOST.as_bytes()) {
            Some(Host::World)
        } else {
            None
        }
    }
}

/// A path (with any query) safe to put in a request line: starts with
/// `/`, printable ASCII without spaces, quotes, angle brackets, a
/// backslash or a fragment, and no `.` or `..` segments.
pub fn safe_path(p: &[u8]) -> bool {
    if !p.starts_with(b"/")
        || !p.iter().all(|c| {
            c.is_ascii_graphic()
                && !matches!(
                    c,
                    b'"' | b'<' | b'>' | b'\\' | b'#' | b'`' | b'{' | b'}' | b'|' | b'^'
                )
        })
    {
        return false;
    }
    let path = p.split(|&c| c == b'?').next().unwrap_or(p);
    !path
        .split(|&c| c == b'/')
        .any(|seg| seg == b"." || seg == b"..")
}

/// Split `https://host[:443]/path` into the host (one of the two weather
/// hosts) and the path. `None` for any other scheme, host, port, user
/// info or an unsafe path.
pub fn split_url(u: &[u8]) -> Option<(Host, &[u8])> {
    let rest = u
        .get(..8)
        .filter(|s| s.eq_ignore_ascii_case(b"https://"))
        .and(u.get(8..))?;
    let slash = rest.iter().position(|&c| c == b'/')?;
    let (auth, path) = (rest.get(..slash)?, rest.get(slash..)?);
    let host = match auth.iter().position(|&c| c == b':') {
        Some(i) => {
            if auth.get(i + 1..) != Some(b"443".as_slice()) {
                return None;
            }
            auth.get(..i)?
        }
        None => auth,
    };
    let h = Host::of(host)?;
    safe_path(path).then_some((h, path))
}

/// The request for `path` on `host` into `out`; its length, or `None` if
/// it does not fit or the path is not safe. Nothing but `Host`,
/// `User-Agent`, `Accept` and `Connection: close`.
pub fn build_request(host: Host, path: &[u8], accept: &str, out: &mut [u8]) -> Option<usize> {
    if !safe_path(path) {
        return None;
    }
    let mut w = SliceWriter::new(out);
    w.put(b"GET ");
    w.put(path);
    w.put(b" HTTP/1.1\r\nHost: ");
    w.put(host.name().as_bytes());
    w.put(b"\r\nUser-Agent: ");
    w.put(USER_AGENT.as_bytes());
    w.put(b"\r\nAccept: ");
    w.put(accept.as_bytes());
    w.put(b"\r\nConnection: close\r\n\r\n");
    (!w.full).then_some(w.len)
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
        let n = f(
            &Pos {
                lat_e6: lat,
                lon_e6: lon,
                src: PosSrc::Gps,
            },
            &mut b,
        )
        .unwrap();
        String::from_utf8(b[..n].to_vec()).unwrap()
    }

    #[test]
    fn coordinates_four_decimals_no_trailing_zeros() {
        assert_eq!(
            url(points_url, 40_500_000, -75_500_000),
            "https://api.weather.gov/points/40.5,-75.5"
        );
        assert_eq!(
            url(points_url, 40_123_456, -75_000_049),
            "https://api.weather.gov/points/40.1235,-75"
        );
        assert_eq!(
            url(points_url, 40_000_000, -75_000_050),
            "https://api.weather.gov/points/40,-75.0001"
        );
        assert_eq!(
            url(points_url, -49, 49),
            "https://api.weather.gov/points/0,0"
        );
        assert_eq!(
            url(points_url, -500, 1_000),
            "https://api.weather.gov/points/-0.0005,0.001"
        );
        assert_eq!(
            url(alerts_url, 40_500_000, -75_500_000),
            "https://api.weather.gov/alerts/active?point=40.5,-75.5"
        );
        let mut small = [0u8; 20];
        assert_eq!(
            points_url(
                &Pos {
                    lat_e6: 1,
                    lon_e6: 1,
                    src: PosSrc::Gps
                },
                &mut small
            ),
            None
        );
        let mut b = [0u8; 80];
        let n = obs_url(b"KXYZ", &mut b).unwrap();
        assert_eq!(
            &b[..n],
            b"https://api.weather.gov/stations/KXYZ/observations/latest"
        );
        assert_eq!(obs_url(b"K/../x", &mut b), None);
    }

    #[test]
    fn headers() {
        assert_eq!(
            cache_control_max_age(b"public, max-age=3600, s-maxage=7200"),
            Some(3600)
        );
        assert_eq!(cache_control_max_age(b"s-maxage=7200"), None);
        assert_eq!(cache_control_max_age(b"no-cache"), Some(0));
        assert_eq!(
            cache_control_max_age(b"public, Max-Age = \"120\""),
            Some(120)
        );
        assert_eq!(cache_control_max_age(b"max-age=abc"), None);
        assert_eq!(cache_control_max_age(b"max-age=99999999999"), None);
        assert_eq!(retry_after(b" 5 "), Some(5));
        assert_eq!(retry_after(b"Wed, 21 Oct 2026 07:28:00 GMT"), None);
        assert_eq!(USER_AGENT, "ShackBox");
    }

    #[test]
    fn http_dates() {
        assert_eq!(
            http_date(b"Wed, 21 Oct 2026 07:28:00 GMT"),
            Some(1_792_567_680)
        );
        assert_eq!(
            http_date(b"Sun, 06 Nov 1994 08:49:37 GMT"),
            Some(784_111_777)
        );
        for bad in [
            &b"Wednesday, 21-Oct-26 07:28:00 GMT"[..],
            b"Wed Oct 21 07:28:00 2026",
            b"Wed, 21 Oct 2026 07:28:00 UTC",
            b"Xyz, 21 Oct 2026 07:28:00 GMT",
            b"Wed, 21 Foo 2026 07:28:00 GMT",
            b"Wed, 32 Oct 2026 07:28:00 GMT",
            b"Wed, 21 Oct 2026 24:28:00 GMT",
            b"",
        ] {
            assert_eq!(http_date(bad), None, "{}", String::from_utf8_lossy(bad));
        }
    }

    #[test]
    fn requests_carry_nothing_about_the_operator() {
        let mut b = [0u8; 256];
        let n = build_request(
            Host::Nws,
            b"/points/40.5,-75.5",
            "application/geo+json",
            &mut b,
        )
        .unwrap();
        let req = core::str::from_utf8(&b[..n]).unwrap();
        assert_eq!(req, format!("GET /points/40.5,-75.5 HTTP/1.1\r\nHost: api.weather.gov\r\nUser-Agent: {USER_AGENT}\r\nAccept: application/geo+json\r\nConnection: close\r\n\r\n"));
        let names: Vec<_> = req
            .lines()
            .skip(1)
            .filter(|l| !l.is_empty())
            .map(|l| l.split(':').next().unwrap())
            .collect();
        assert_eq!(names, ["Host", "User-Agent", "Accept", "Connection"]);
        assert_eq!(build_request(Host::Nws, b"/a b", "*/*", &mut b), None);
        assert_eq!(build_request(Host::Nws, b"/a\r\nX: y", "*/*", &mut b), None);
        assert_eq!(build_request(Host::Nws, b"/x", "*/*", &mut [0u8; 20]), None);
    }

    #[test]
    fn url_splitting() {
        assert_eq!(
            split_url(b"https://api.weather.gov/points/1,2"),
            Some((Host::Nws, b"/points/1,2".as_slice()))
        );
        assert_eq!(
            split_url(b"HTTPS://API.weather.gov:443/x?y=1"),
            Some((Host::Nws, b"/x?y=1".as_slice()))
        );
        assert_eq!(split_url(SWPC_KP.as_bytes()).map(|s| s.0), Some(Host::Swpc));
        for bad in [
            &b"http://api.weather.gov/x"[..],
            b"https://api.weather.gov:8443/x",
            b"https://evil.example/x",
            b"https://user@api.weather.gov/x",
            b"https://api.weather.gov.evil/x",
            b"https://api.weather.gov",
            b"https://api.weather.gov/a/../b",
            b"https://api.weather.gov/a/./b",
            b"https://api.weather.gov/a#f",
            b"https://api.weather.gov/a b",
        ] {
            assert_eq!(split_url(bad), None, "{}", String::from_utf8_lossy(bad));
        }
    }

    #[test]
    fn the_world_url_and_request_fit_the_buffers() {
        // The longest URL the planner makes is the Open-Meteo forecast at
        // an extreme position. It must fit the firmware's URL buffer, its
        // path must fit the Fetch path cap, and its request must fit the
        // firmware's request buffer.
        let w = Weather::new();
        let pos = Pos {
            lat_e6: -89_999_900,
            lon_e6: -179_999_900,
            src: PosSrc::Gps,
        };
        let mut url = [0u8; 560];
        let n = url_for(Res::World, &w, Some(&pos), &mut url).expect("world URL fits 560");
        let (host, path) = split_url(&url[..n]).expect("world URL splits");
        assert_eq!(host, Host::World);
        assert!(
            path.len() <= crate::fetch::PATH_CAP,
            "path {} > PATH_CAP {}",
            path.len(),
            crate::fetch::PATH_CAP
        );
        // The firmware's request buffer is 640 bytes.
        let mut req = [0u8; 640];
        let rn = build_request(host, path, accept(Res::World), &mut req)
            .expect("world request fits 640");
        let req = core::str::from_utf8(&req[..rn]).unwrap();
        assert!(req.starts_with("GET /v1/forecast?"));
        assert!(req.contains("Host: api.open-meteo.com\r\n"));
        // World needs a position, like the NWS point lookup.
        assert_eq!(url_for(Res::World, &w, None, &mut url), None);
    }

    #[test]
    fn urls_for_each_resource() {
        let pos = Pos {
            lat_e6: 40_500_000,
            lon_e6: -75_500_000,
            src: PosSrc::Gps,
        };
        let mut w = Weather::new();
        let mut b = [0u8; 128];
        let mut u = |r, w: &Weather, p: Option<&Pos>| {
            url_for(r, w, p, &mut b).map(|n| String::from_utf8(b[..n].to_vec()).unwrap())
        };
        assert_eq!(u(Res::Points, &w, None), None);
        assert_eq!(u(Res::Forecast, &w, Some(&pos)), None);
        assert_eq!(u(Res::Obs, &w, Some(&pos)), None);
        assert_eq!(u(Res::Kp, &w, None).as_deref(), Some(SWPC_KP));
        let mut pt = crate::nws::Point {
            office: crate::text::Text::from_plain(b"XYZ"),
            grid_x: 12,
            grid_y: 34,
            ..Default::default()
        };
        w.point = Some(pt);
        assert_eq!(
            u(Res::Forecast, &w, None).as_deref(),
            Some("https://api.weather.gov/gridpoints/XYZ/12,34/forecast")
        );
        assert_eq!(
            u(Res::Stations, &w, None).as_deref(),
            Some("https://api.weather.gov/gridpoints/XYZ/12,34/stations")
        );
        pt.forecast_url = crate::text::Text::from_plain(
            b"https://api.weather.gov/gridpoints/XYZ/12,34/forecast?x=1",
        );
        w.point = Some(pt);
        assert_eq!(
            u(Res::Forecast, &w, None).as_deref(),
            Some("https://api.weather.gov/gridpoints/XYZ/12,34/forecast?x=1")
        );
    }
}
