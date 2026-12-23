//! aprs.fi's API (aprs.fi/page/api): an APRS station's last position
//! (`what=loc`) or weather (`what=wx`), with the operator's own API key.
//!
//! Terms kept here and in [`crate::policy`]: HTTPS only; the operator's
//! own key; a User-Agent with the program's name, version and home page
//! ([`crate::USER_AGENT`]); data asked for only when the operator needs it
//! (a station just heard), never preloaded or collected; answers cached;
//! a few seconds' time-out and exponential backoff after failures; aprs.fi
//! credited (with a link) wherever its data is shown ([`CREDIT`]).
//! aprs.fi takes up to 20 names a request; ShackBox asks for one: the
//! station heard.
//!
//! JSON read: `result`, `description`, `found`, `entries[0]` with `name`,
//! `time`, `lasttime`, `lat`, `lng`, `course`, `speed`, `altitude`,
//! `symbol`, `comment` (loc) or `temp`, `pressure`, `humidity`,
//! `wind_direction`, `wind_speed`, `wind_gust`, `rain_1h`, `rain_24h`,
//! `rain_mn`, `luminosity` (wx). aprs.fi sends values as strings.

use crate::jtext;
use crate::record::{position, AprsLoc, AprsWx, CallRecord};
use crate::secret::ApiKey;
use crate::text::{call_sign, Text};
use crate::url::{BuildError, PathWriter};
use crate::Fail;
use hamclock::jscan::{Elems, Members, Val};

/// Shown with aprs.fi's data, as its terms ask (with a link where the
/// screen can show one).
pub const CREDIT: &str = "Data: aprs.fi (https://aprs.fi/)";

/// What to ask for.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum What {
    Loc,
    Wx,
}

/// The request for one station (it holds the API key: TLS only, never log).
pub fn path(what: What, key: &ApiKey, call: &str, buf: &mut [u8]) -> Result<usize, BuildError> {
    let mut w = PathWriter::new(buf);
    let c = call_sign(call);
    if !key.is_set() || c.is_none() {
        w.fail(BuildError::BadArgument);
    }
    w.raw("/api/get?name=");
    w.query_value(c.as_ref().map_or("", |t| t.as_str()));
    w.raw(match what {
        What::Loc => "&what=loc",
        What::Wx => "&what=wx",
    });
    w.raw("&apikey=");
    w.query_value(key.expose());
    w.raw("&format=json");
    w.finish()
}

/// aprs.fi's own words when a request failed ("" otherwise).
pub fn description(body: &[u8]) -> Text<96> {
    jtext::text(Members::get(body, b"description"))
}

/// The first entry, after the result and count are checked.
fn first_entry(body: &[u8]) -> Result<&[u8], Fail> {
    let result: Text<8> = jtext::text(Members::get(body, b"result"));
    match result.as_str() {
        "ok" => {}
        "fail" => {
            let d = description(body);
            let lower = d.as_bytes();
            let has = |n: &[u8]| lower.windows(n.len()).any(|w| w.eq_ignore_ascii_case(n));
            return Err(
                if has(b"apikey") || has(b"api key") || has(b"authentication") {
                    Fail::BadLogin
                } else {
                    Fail::Service
                },
            );
        }
        _ => return Err(Fail::Malformed),
    }
    if jtext::unsigned(Members::get(body, b"found")).unwrap_or(0) == 0 {
        return Err(Fail::NotFound);
    }
    let Some(Val::Arr(entries)) = Members::get(body, b"entries") else {
        return Err(Fail::Malformed);
    };
    match Elems::new(entries).next() {
        Some(Val::Obj(o)) => Ok(o),
        _ => Err(Fail::Malformed),
    }
}

/// A `what=loc` answer.
pub fn parse_loc(body: &[u8]) -> Result<AprsLoc, Fail> {
    let e = first_entry(body)?;
    let get = |k: &[u8]| Members::get(e, k);
    let name: Text<16> = jtext::text(get(b"name"));
    let mut l = AprsLoc {
        name: call_sign(name.as_str()).ok_or(Fail::Malformed)?,
        ..AprsLoc::default()
    };
    let lat: Text<16> = jtext::text(get(b"lat"));
    let lng: Text<16> = jtext::text(get(b"lng"));
    l.pos = position(lat.as_bytes(), lng.as_bytes()).ok_or(Fail::Malformed)?;
    l.time = jtext::unsigned(get(b"time")).unwrap_or(0);
    l.lasttime = jtext::unsigned(get(b"lasttime")).unwrap_or(l.time);
    l.course = jtext::scaled(get(b"course"), 0)
        .and_then(|c| u16::try_from(c).ok())
        .filter(|&c| c <= 360);
    l.speed_kmh_x10 = jtext::scaled(get(b"speed"), 1).and_then(|s| u32::try_from(s).ok());
    l.alt_m = jtext::scaled(get(b"altitude"), 0);
    l.symbol = jtext::text(get(b"symbol"));
    l.comment = jtext::text(get(b"comment"));
    Ok(l)
}

/// A `what=wx` answer.
pub fn parse_wx(body: &[u8]) -> Result<AprsWx, Fail> {
    let e = first_entry(body)?;
    let get = |k: &[u8]| Members::get(e, k);
    let name: Text<16> = jtext::text(get(b"name"));
    Ok(AprsWx {
        name: call_sign(name.as_str()).ok_or(Fail::Malformed)?,
        time: jtext::unsigned(get(b"time")).unwrap_or(0),
        temp_c_x10: jtext::scaled(get(b"temp"), 1),
        pressure_mbar_x10: jtext::scaled(get(b"pressure"), 1),
        humidity_pct: jtext::scaled(get(b"humidity"), 0),
        wind_dir_deg: jtext::scaled(get(b"wind_direction"), 0),
        wind_ms_x10: jtext::scaled(get(b"wind_speed"), 1),
        gust_ms_x10: jtext::scaled(get(b"wind_gust"), 1),
        rain_1h_mm_x10: jtext::scaled(get(b"rain_1h"), 1),
        rain_24h_mm_x10: jtext::scaled(get(b"rain_24h"), 1),
        rain_midnight_mm_x10: jtext::scaled(get(b"rain_mn"), 1),
        luminosity_wm2: jtext::scaled(get(b"luminosity"), 0),
    })
}

impl AprsLoc {
    /// The position as a record for the card cache and the map.
    pub fn to_record(&self) -> CallRecord {
        CallRecord {
            call: self.name,
            pos: Some(self.pos),
            ..CallRecord::default()
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    // Hand-written in the shape of aprs.fi/page/api (made-up station).
    const LOC: &[u8] = br#"{"command":"get","result":"ok","what":"loc","found":1,"entries":[
{"class":"a","name":"N0CALL-9","type":"l","time":"1798000000","lasttime":"1798000060",
"lat":"41.25000","lng":"-72.75000","course":"270","speed":"55.6","altitude":"12",
"symbol":"\/>","srccall":"N0CALL-9","dstcall":"APZ001","comment":"Made-up test \u00e9 mobile",
"path":"WIDE1*,qAR,K1ABC-10"}]}"#;

    const WX: &[u8] = br#"{"command":"get","result":"ok","found":1,"what":"wx","entries":[
{"name":"K1ABC-13","time":"1798000100","temp":"-2.5","pressure":"1013.2","humidity":"81",
"wind_direction":"225","wind_speed":"3.6","wind_gust":"7.2","rain_1h":"0.0","rain_mn":"1.4"}]}"#;

    #[test]
    fn paths() {
        let k = ApiKey::parse("12345.abcDEF").expect("key");
        let mut b = [0u8; 128];
        let n = path(What::Loc, &k, "n0call-9", &mut b).expect("built");
        assert_eq!(
            &b[..n],
            b"/api/get?name=N0CALL-9&what=loc&apikey=12345.abcDEF&format=json"
        );
        let n = path(What::Wx, &k, "K1ABC-13", &mut b).expect("built");
        assert_eq!(
            &b[..n],
            b"/api/get?name=K1ABC-13&what=wx&apikey=12345.abcDEF&format=json"
        );
        assert_eq!(
            path(What::Loc, &k, "K1ABC,N0CALL", &mut b),
            Err(BuildError::BadArgument),
            "one station only"
        );
        assert_eq!(
            path(What::Loc, &ApiKey::new(), "K1ABC", &mut b),
            Err(BuildError::BadArgument)
        );
    }

    #[test]
    fn location() {
        let l = parse_loc(LOC).expect("loc");
        assert_eq!(l.name.as_str(), "N0CALL-9");
        assert_eq!((l.pos.lat_e6, l.pos.lon_e6), (41_250_000, -72_750_000));
        assert_eq!((l.time, l.lasttime), (1_798_000_000, 1_798_000_060));
        assert_eq!(
            (l.course, l.speed_kmh_x10, l.alt_m),
            (Some(270), Some(556), Some(12))
        );
        assert_eq!(l.symbol.as_str(), "/>");
        assert_eq!(l.comment.as_str(), "Made-up test \u{e9} mobile");
        let r = l.to_record();
        assert_eq!(r.call.as_str(), "N0CALL-9");
        assert_eq!(r.pos, Some(l.pos));
    }

    #[test]
    fn weather() {
        let w = parse_wx(WX).expect("wx");
        assert_eq!(w.name.as_str(), "K1ABC-13");
        assert_eq!(w.temp_c_x10, Some(-25));
        assert_eq!(w.pressure_mbar_x10, Some(10132));
        assert_eq!(w.humidity_pct, Some(81));
        assert_eq!(
            (w.wind_dir_deg, w.wind_ms_x10, w.gust_ms_x10),
            (Some(225), Some(36), Some(72))
        );
        assert_eq!(
            (w.rain_1h_mm_x10, w.rain_24h_mm_x10, w.rain_midnight_mm_x10),
            (Some(0), None, Some(14))
        );
        assert_eq!(w.luminosity_wm2, None);
    }

    #[test]
    fn failures() {
        let bad = br#"{"command":"get","result":"fail","description":"authentication failed: wrong API key"}"#;
        assert_eq!(parse_loc(bad), Err(Fail::BadLogin));
        assert_eq!(
            description(bad).as_str(),
            "authentication failed: wrong API key"
        );
        let other = br#"{"result":"fail","description":"rate limit exceeded"}"#;
        assert_eq!(parse_wx(other), Err(Fail::Service));
        let none = br#"{"command":"get","result":"ok","found":0,"entries":[]}"#;
        assert_eq!(parse_loc(none), Err(Fail::NotFound));
        assert_eq!(parse_loc(b"not json"), Err(Fail::Malformed));
        let nopos = br#"{"result":"ok","found":1,"entries":[{"name":"K1ABC"}]}"#;
        assert_eq!(parse_loc(nopos), Err(Fail::Malformed));
        for n in 0..LOC.len() {
            let _ = parse_loc(&LOC[..n]);
        }
        for n in 0..WX.len() {
            let _ = parse_wx(&WX[..n]);
        }
    }
}
