//! HamQTH's XML callbook (hamqth.com/developers.php, API v1).
//!
//! Login with the operator's own HamQTH user name and password gives a
//! session id that is good for one hour ([`SESSION_S`]); the radio logs in
//! again a little before that, or when an answer says the session is gone.
//! `prg` names the program, without spaces. HTTPS is used (HamQTH keeps
//! plain HTTP only for old programs).
//!
//! Requests: `https://www.hamqth.com/xml.php?u=..&p=..`, then
//! `?id=<session>&callsign=<call>&prg=ShackBox`. Elements read:
//! `session` (`session_id`, `error`) and `search` (`callsign`, `nick`,
//! `adr_name`, `qth`, `us_state`, `country`, `adif`, `grid`, `cq`, `itu`,
//! `latitude`, `longitude`). Nothing else is read.

use crate::record::{grid, position, small_number, CallRecord};
use crate::secret::{Login, SessionKey};
use crate::text::{call_sign, Text};
use crate::url::{BuildError, PathWriter};
use crate::xml::{element, field};
use crate::{Fail, PROGRAM};

/// How long a session id is good for (HamQTH: one hour).
pub const SESSION_S: u32 = 3600;
/// Log in again this long before the hour is up.
pub const RENEW_EARLY_S: u32 = 300;

const PATH: &str = "/xml.php";

/// The login request's path (it holds the password: TLS only, never log).
pub fn login_path(login: &Login, buf: &mut [u8]) -> Result<usize, BuildError> {
    let mut w = PathWriter::new(buf);
    if !login.is_set() {
        w.fail(BuildError::BadArgument);
    }
    w.raw(PATH);
    w.raw("?u=");
    w.query_value(login.user.as_str());
    w.raw("&p=");
    w.query_value(login.pass.expose());
    w.finish()
}

/// One call's lookup (it holds the session id: TLS only, never log).
pub fn call_path(session: &SessionKey, call: &str, buf: &mut [u8]) -> Result<usize, BuildError> {
    let mut w = PathWriter::new(buf);
    let c = call_sign(call);
    if !session.is_set() || c.is_none() {
        w.fail(BuildError::BadArgument);
    }
    w.raw(PATH);
    w.raw("?id=");
    w.query_value(session.expose());
    w.raw("&callsign=");
    w.query_value(c.as_ref().map_or("", |t| t.as_str()));
    w.raw("&prg=");
    w.raw(PROGRAM);
    w.finish()
}

fn classify(error: &str) -> Fail {
    let e = error.as_bytes();
    let has = |n: &[u8]| e.windows(n.len()).any(|w| w.eq_ignore_ascii_case(n));
    if has(b"not found") {
        Fail::NotFound
    } else if has(b"session") {
        Fail::SessionExpired
    } else if has(b"password") || has(b"user name") {
        Fail::BadLogin
    } else {
        Fail::Service
    }
}

/// A login's answer: the session id, or why not (with HamQTH's words).
pub fn parse_session(body: &[u8]) -> Result<SessionKey, (Fail, Text<96>)> {
    let root = element(body, "HamQTH").ok_or((Fail::Malformed, Text::new()))?;
    let s = element(root, "session").ok_or((Fail::Malformed, Text::new()))?;
    if let Some(k) = field::<64>(s, "session_id").and_then(|t| SessionKey::parse(t.as_str())) {
        return Ok(k);
    }
    let e: Text<96> = field(s, "error").unwrap_or_default();
    Err((
        if e.is_empty() {
            Fail::Malformed
        } else {
            classify(e.as_str())
        },
        e,
    ))
}

/// A search's answer: the record, or why there is none.
pub fn parse_call(body: &[u8]) -> Result<CallRecord, Fail> {
    let root = element(body, "HamQTH").ok_or(Fail::Malformed)?;
    let Some(s) = element(root, "search") else {
        let e: Text<96> = element(root, "session")
            .and_then(|s| field(s, "error"))
            .unwrap_or_default();
        return Err(if e.is_empty() {
            Fail::Malformed
        } else {
            classify(e.as_str())
        });
    };
    let call = field::<16>(s, "callsign")
        .and_then(|t| call_sign(t.as_str()))
        .ok_or(Fail::Malformed)?;
    let mut r = CallRecord {
        call,
        ..CallRecord::default()
    };
    r.name = field::<40>(s, "nick")
        .filter(|t| !t.is_empty())
        .or_else(|| field(s, "adr_name"))
        .unwrap_or_default();
    r.qth = field(s, "qth").unwrap_or_default();
    r.state = field(s, "us_state").unwrap_or_default();
    r.country = field(s, "country").unwrap_or_default();
    r.grid = field::<16>(s, "grid")
        .and_then(|g| grid(g.as_str()))
        .unwrap_or_default();
    r.pos = match (element(s, "latitude"), element(s, "longitude")) {
        (Some(a), Some(b)) => position(a.trim_ascii(), b.trim_ascii()),
        _ => None,
    };
    r.dxcc = element(s, "adif")
        .and_then(|t| small_number(t.trim_ascii()))
        .unwrap_or(0);
    r.cq = element(s, "cq")
        .and_then(|t| small_number(t.trim_ascii()))
        .unwrap_or(0);
    r.itu = element(s, "itu")
        .and_then(|t| small_number(t.trim_ascii()))
        .unwrap_or(0);
    Ok(r)
}

/// Whether a session made at `made_s` should be renewed at `now_s`.
pub fn session_due(made_s: u32, now_s: u32) -> bool {
    now_s.wrapping_sub(made_s) >= SESSION_S - RENEW_EARLY_S
}

#[cfg(test)]
mod tests {
    use super::*;

    // Hand-written in the shape of hamqth.com/developers.php (made up).
    const LOGIN_OK: &[u8] = b"<?xml version=\"1.0\"?>\n<HamQTH version=\"2.8\" xmlns=\"https://www.hamqth.com\">\n\
<session>\n<session_id>5f4e3d2c1b0a99887766554433221100aabbccdd</session_id>\n</session>\n</HamQTH>\n";
    const LOGIN_BAD: &[u8] =
        b"<?xml version=\"1.0\"?>\n<HamQTH version=\"2.8\" xmlns=\"https://www.hamqth.com\">\n\
<session>\n<error>Wrong user name or password</error>\n</session>\n</HamQTH>\n";
    const RECORD: &[u8] = b"<?xml version=\"1.0\"?>\n<HamQTH version=\"2.8\" xmlns=\"https://www.hamqth.com\">\n<search>\n\
<callsign>n0call</callsign>\n<nick>Sam</nick>\n<qth>Madeup Springs</qth>\n<country>United States</country>\n\
<adif>291</adif>\n<itu>7</itu>\n<cq>4</cq>\n<grid>en10ab</grid>\n<adr_name>Sam Sample</adr_name>\n\
<adr_street1>2 Nowhere Rd</adr_street1>\n<us_state>NE</us_state>\n<email>none@example.invalid</email>\n\
<latitude>40.5</latitude>\n<longitude>-99.5</longitude>\n<birth_year>1960</birth_year>\n</search>\n</HamQTH>\n";

    #[test]
    fn paths() {
        let l = Login::new("N0CALL", "made&up").expect("login");
        let mut b = [0u8; 128];
        let n = login_path(&l, &mut b).expect("built");
        assert_eq!(&b[..n], b"/xml.php?u=N0CALL&p=made%26up");
        let k = SessionKey::parse("5f4e3d").expect("key");
        let n = call_path(&k, "n0call", &mut b).expect("built");
        assert_eq!(&b[..n], b"/xml.php?id=5f4e3d&callsign=N0CALL&prg=ShackBox");
        assert_eq!(call_path(&k, "", &mut b), Err(BuildError::BadArgument));
    }

    #[test]
    fn sessions() {
        let k = parse_session(LOGIN_OK).expect("session");
        assert!(k.same_as("5f4e3d2c1b0a99887766554433221100aabbccdd"));
        let (f, e) = parse_session(LOGIN_BAD).expect_err("refused");
        assert_eq!(f, Fail::BadLogin);
        assert_eq!(e.as_str(), "Wrong user name or password");
        assert_eq!(
            parse_session(b"<x/>").err().map(|e| e.0),
            Some(Fail::Malformed)
        );
    }

    #[test]
    fn record() {
        let r = parse_call(RECORD).expect("record");
        assert_eq!(r.call.as_str(), "N0CALL");
        assert_eq!(r.name.as_str(), "Sam");
        assert_eq!(r.qth.as_str(), "Madeup Springs");
        assert_eq!(r.state.as_str(), "NE");
        assert_eq!(r.grid.as_str(), "EN10ab");
        assert_eq!(
            r.pos.map(|p| (p.lat_e6, p.lon_e6)),
            Some((40_500_000, -99_500_000))
        );
        assert_eq!((r.dxcc, r.cq, r.itu), (291, 4, 7));
        let dbg = std::format!("{r:?}");
        assert!(
            !dbg.contains("Nowhere") && !dbg.contains("example.invalid") && !dbg.contains("1960")
        );
    }

    #[test]
    fn search_errors() {
        let nf = b"<HamQTH version=\"2.8\"><session><error>Callsign not found</error></session></HamQTH>";
        assert_eq!(parse_call(nf), Err(Fail::NotFound));
        let ex = b"<HamQTH version=\"2.8\"><session><error>Session does not exist or expired</error></session></HamQTH>";
        assert_eq!(parse_call(ex), Err(Fail::SessionExpired));
        assert_eq!(parse_call(b"<HamQTH></HamQTH>"), Err(Fail::Malformed));
        for n in 0..RECORD.len() {
            let _ = parse_call(&RECORD[..n]);
        }
    }

    #[test]
    fn renewal_before_the_hour() {
        assert!(!session_due(1000, 1000));
        assert!(!session_due(1000, 1000 + 3299));
        assert!(session_due(1000, 1000 + 3300));
        assert!(session_due(u32::MAX - 10, 3400), "clock wrap");
    }
}
