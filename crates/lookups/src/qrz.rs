//! QRZ.com's XML data service.
//!
//! Login with the operator's own QRZ user name and password gives a
//! session key; the key is reused for every lookup until QRZ drops it
//! (the answer then has no `<Key>`, or says "Session Timeout"), and only
//! then does the radio log in again (QRZ's spec: logins are slow, reuse
//! the key; a key is for one user and may end if the IP address changes).
//! Without an XML subscription QRZ gives only part of a record. The
//! spec asks programs to show `<Error>` and `<Message>` text to the user.
//!
//! Requests: `https://xmldata.qrz.com/xml/current/?username=..;password=..;agent=ShackBox`
//! then `?s=<key>;callsign=<call>`. Elements read: `Session` (`Key`,
//! `Count`, `SubExp`, `Message`, `Error`) and `Callsign` (`call`,
//! `fname`, `name`, `nickname`, `name_fmt`, `addr2`, `state`, `country`,
//! `land`, `grid`, `lat`, `lon`, `dxcc`, `cqzone`, `ituzone`). Nothing
//! else from the record is read.

use crate::record::{grid, position, small_number, CallRecord};
use crate::secret::{Login, SessionKey};
use crate::text::{call_sign, Text};
use crate::url::{BuildError, PathWriter};
use crate::xml::{element, field};
use crate::{Fail, PROGRAM};

const PATH: &str = "/xml/current/";

/// The login request's path (it holds the password: TLS only, never log).
pub fn login_path(login: &Login, buf: &mut [u8]) -> Result<usize, BuildError> {
    let mut w = PathWriter::new(buf);
    if !login.is_set() {
        w.fail(BuildError::BadArgument);
    }
    w.raw(PATH);
    w.raw("?username=");
    w.query_value(login.user.as_str());
    w.raw(";password=");
    w.query_value(login.pass.expose());
    w.raw(";agent=");
    w.raw(PROGRAM);
    w.finish()
}

/// One call's lookup (it holds the session key: TLS only, never log).
pub fn call_path(key: &SessionKey, call: &str, buf: &mut [u8]) -> Result<usize, BuildError> {
    let mut w = PathWriter::new(buf);
    let c = call_sign(call);
    if !key.is_set() || c.is_none() {
        w.fail(BuildError::BadArgument);
    }
    w.raw(PATH);
    w.raw("?s=");
    w.query_value(key.expose());
    w.raw(";callsign=");
    w.query_value(c.as_ref().map_or("", |t| t.as_str()));
    w.finish()
}

/// The `<Session>` part of any answer.
#[derive(Debug, Default)]
pub struct Session {
    /// Set when the session is good.
    pub key: SessionKey,
    /// Lookups by this user in the current 24 hours.
    pub count: Option<u32>,
    /// Subscription end, or "non-subscriber".
    pub sub_exp: Text<32>,
    /// For the operator (QRZ asks that it be shown).
    pub message: Text<96>,
    pub error: Text<96>,
}

impl Session {
    /// None when the session is good; otherwise why not.
    pub fn fail(&self) -> Option<Fail> {
        if self.key.is_set() {
            return None;
        }
        Some(classify(self.error.as_str()).unwrap_or(Fail::SessionExpired))
    }

    /// True if QRZ says this user has no XML subscription (partial data).
    pub fn non_subscriber(&self) -> bool {
        self.sub_exp.as_str().eq_ignore_ascii_case("non-subscriber")
    }
}

fn contains_ic(hay: &str, needle: &str) -> bool {
    let (h, n) = (hay.as_bytes(), needle.as_bytes());
    !n.is_empty() && h.windows(n.len()).any(|w| w.eq_ignore_ascii_case(n))
}

/// What an `<Error>` text means.
fn classify(error: &str) -> Option<Fail> {
    if error.is_empty() {
        None
    } else if contains_ic(error, "not found") {
        Some(Fail::NotFound)
    } else if contains_ic(error, "session timeout") || contains_ic(error, "invalid session key") {
        Some(Fail::SessionExpired)
    } else if contains_ic(error, "password") || contains_ic(error, "username") {
        Some(Fail::BadLogin)
    } else {
        Some(Fail::Service)
    }
}

/// Read the `<Session>` part (Err if the answer has none).
pub fn parse_session(body: &[u8]) -> Result<Session, Fail> {
    let root = element(body, "QRZDatabase").ok_or(Fail::Malformed)?;
    let s = element(root, "Session").ok_or(Fail::Malformed)?;
    let mut out = Session::default();
    if let Some(k) = field::<64>(s, "Key") {
        out.key = SessionKey::parse(k.as_str()).unwrap_or_default();
    }
    out.count = field::<16>(s, "Count").and_then(|t| small_number(t.as_bytes()));
    out.sub_exp = field(s, "SubExp").unwrap_or_default();
    out.message = field(s, "Message").unwrap_or_default();
    out.error = field(s, "Error").unwrap_or_default();
    Ok(out)
}

/// Read a lookup's answer: the record, or why there is none.
pub fn parse_call(body: &[u8]) -> Result<CallRecord, Fail> {
    let root = element(body, "QRZDatabase").ok_or(Fail::Malformed)?;
    let Some(c) = element(root, "Callsign") else {
        let s = parse_session(body)?;
        return Err(classify(s.error.as_str())
            .or(s.fail())
            .unwrap_or(Fail::Malformed));
    };
    let call = field::<16>(c, "call")
        .and_then(|t| call_sign(t.as_str()))
        .ok_or(Fail::Malformed)?;
    let mut r = CallRecord {
        call,
        ..CallRecord::default()
    };
    r.name = name(c);
    r.qth = field(c, "addr2").unwrap_or_default();
    r.state = field(c, "state").unwrap_or_default();
    r.country = field(c, "land")
        .filter(|t: &Text<32>| !t.is_empty())
        .or_else(|| field(c, "country"))
        .unwrap_or_default();
    r.grid = field::<16>(c, "grid")
        .and_then(|g| grid(g.as_str()))
        .unwrap_or_default();
    r.pos = match (element(c, "lat"), element(c, "lon")) {
        (Some(a), Some(b)) => position(a.trim_ascii(), b.trim_ascii()),
        _ => None,
    };
    r.dxcc = element(c, "dxcc")
        .and_then(|t| small_number(t.trim_ascii()))
        .unwrap_or(0);
    r.cq = element(c, "cqzone")
        .and_then(|t| small_number(t.trim_ascii()))
        .unwrap_or(0);
    r.itu = element(c, "ituzone")
        .and_then(|t| small_number(t.trim_ascii()))
        .unwrap_or(0);
    Ok(r)
}

/// QRZ's own formatted name if given, else nickname or first name, then
/// the last name.
fn name(c: &[u8]) -> Text<40> {
    if let Some(n) = field::<40>(c, "name_fmt").filter(|t| !t.is_empty()) {
        return n;
    }
    let first: Text<40> = field::<40>(c, "nickname")
        .filter(|t| !t.is_empty())
        .or_else(|| field(c, "fname"))
        .unwrap_or_default();
    let last: Text<40> = field(c, "name").unwrap_or_default();
    let mut n = first;
    if !n.is_empty() && !last.is_empty() {
        n.push(' ');
    }
    n.push_str(last.as_str());
    n
}

#[cfg(test)]
mod tests {
    use super::*;

    // Hand-written in the shape of QRZ's published spec (made-up station).
    const LOGIN_OK: &[u8] = b"<?xml version=\"1.0\" ?>\n\
<QRZDatabase version=\"1.34\" xmlns=\"http://xmldata.qrz.com\">\n\
  <Session>\n    <Key>0a1b2c3d4e5f60718293a4b5c6d7e8f9</Key>\n    <Count>12</Count>\n\
    <SubExp>non-subscriber</SubExp>\n    <Message>A subscription is required to access the complete record.</Message>\n\
    <GMTime>Sun Dec 20 12:00:00 2026</GMTime>\n  </Session>\n</QRZDatabase>\n";

    const LOGIN_BAD: &[u8] = b"<?xml version=\"1.0\" ?>\n<QRZDatabase version=\"1.34\">\n\
  <Session>\n    <Error>Username/password incorrect </Error>\n    <GMTime>x</GMTime>\n  </Session>\n</QRZDatabase>\n";

    const RECORD: &[u8] = b"<?xml version=\"1.0\" ?>\n<QRZDatabase version=\"1.34\" xmlns=\"http://xmldata.qrz.com\">\n\
<Callsign>\n<call>K1ABC</call>\n<fname>Pat</fname>\n<name>Example</name>\n\
<addr1>1 Made Up Lane</addr1>\n<addr2>Testville</addr2>\n<state>CT</state>\n<zip>00000</zip>\n\
<country>United States</country>\n<lat>41.500000</lat>\n<lon>-72.500000</lon>\n<grid>FN31ml</grid>\n\
<land>United States</land>\n<email>nobody@example.invalid</email>\n<born>1950</born>\n\
<dxcc>291</dxcc>\n<cqzone>5</cqzone>\n<ituzone>8</ituzone>\n</Callsign>\n\
<Session>\n<Key>0a1b2c3d4e5f60718293a4b5c6d7e8f9</Key>\n<Count>13</Count>\n</Session>\n</QRZDatabase>\n";

    fn path_of(r: Result<usize, BuildError>, b: &[u8]) -> &str {
        core::str::from_utf8(&b[..r.expect("built")]).expect("ascii")
    }

    #[test]
    fn login_and_call_paths() {
        let l = Login::new("N0CALL", "pa;ss&w=rd").expect("login");
        let mut b = [0u8; 128];
        let r = login_path(&l, &mut b);
        assert_eq!(
            path_of(r, &b),
            "/xml/current/?username=N0CALL;password=pa%3Bss%26w%3Drd;agent=ShackBox"
        );
        let k = SessionKey::parse("0a1b2c").expect("key");
        let r = call_path(&k, "k1abc", &mut b);
        assert_eq!(path_of(r, &b), "/xml/current/?s=0a1b2c;callsign=K1ABC");
        assert_eq!(
            call_path(&k, "K1ABC;x=1", &mut b),
            Err(BuildError::BadArgument)
        );
        assert_eq!(
            call_path(&SessionKey::new(), "K1ABC", &mut b),
            Err(BuildError::BadArgument)
        );
        assert_eq!(
            login_path(&Login::default(), &mut b),
            Err(BuildError::BadArgument)
        );
        let mut small = [0u8; 20];
        assert_eq!(login_path(&l, &mut small), Err(BuildError::TooLong));
    }

    #[test]
    fn session_good_and_bad() {
        let s = parse_session(LOGIN_OK).expect("session");
        assert!(s.key.same_as("0a1b2c3d4e5f60718293a4b5c6d7e8f9"));
        assert_eq!(s.count, Some(12));
        assert!(s.non_subscriber());
        assert!(s.message.as_str().starts_with("A subscription"));
        assert_eq!(s.fail(), None);

        let s = parse_session(LOGIN_BAD).expect("session");
        assert!(!s.key.is_set());
        assert_eq!(s.error.as_str(), "Username/password incorrect");
        assert_eq!(s.fail(), Some(Fail::BadLogin));
        assert_eq!(
            parse_session(b"<html>nope</html>").err(),
            Some(Fail::Malformed)
        );
    }

    #[test]
    fn a_record_keeps_only_the_wanted_fields() {
        let r = parse_call(RECORD).expect("record");
        assert_eq!(r.call.as_str(), "K1ABC");
        assert_eq!(r.name.as_str(), "Pat Example");
        assert_eq!(r.qth.as_str(), "Testville");
        assert_eq!(r.state.as_str(), "CT");
        assert_eq!(r.country.as_str(), "United States");
        assert_eq!(r.grid.as_str(), "FN31ml");
        assert_eq!(
            r.pos.map(|p| (p.lat_e6, p.lon_e6)),
            Some((41_500_000, -72_500_000))
        );
        assert_eq!((r.dxcc, r.cq, r.itu), (291, 5, 8));
        // the record type has no place for street, e-mail or birth year
        let dbg = std::format!("{r:?}");
        assert!(
            !dbg.contains("Made Up Lane")
                && !dbg.contains("example.invalid")
                && !dbg.contains("1950")
        );
    }

    #[test]
    fn name_fmt_and_nickname_win() {
        let b = b"<QRZDatabase><Callsign><call>K1ABC</call><fname>Patricia</fname><nickname>Pat</nickname>\
<name>Example</name></Callsign></QRZDatabase>";
        assert_eq!(parse_call(b).expect("rec").name.as_str(), "Pat Example");
        let b = b"<QRZDatabase><Callsign><call>K1ABC</call><name_fmt>PAT &quot;P&quot; EXAMPLE</name_fmt>\
<name>Example</name></Callsign></QRZDatabase>";
        assert_eq!(
            parse_call(b).expect("rec").name.as_str(),
            "PAT \"P\" EXAMPLE"
        );
    }

    #[test]
    fn errors_in_a_lookup_answer() {
        let nf = b"<QRZDatabase><Session><Error>Not found: K1ABC</Error><Key>abc</Key></Session></QRZDatabase>";
        assert_eq!(parse_call(nf), Err(Fail::NotFound));
        let to = b"<QRZDatabase><Session><Error>Session Timeout</Error></Session></QRZDatabase>";
        assert_eq!(parse_call(to), Err(Fail::SessionExpired));
        let inv =
            b"<QRZDatabase><Session><Error>Invalid session key</Error></Session></QRZDatabase>";
        assert_eq!(parse_call(inv), Err(Fail::SessionExpired));
        let nokey = b"<QRZDatabase><Session><GMTime>x</GMTime></Session></QRZDatabase>";
        assert_eq!(parse_call(nokey), Err(Fail::SessionExpired));
        let other =
            b"<QRZDatabase><Session><Error>Connection refused</Error></Session></QRZDatabase>";
        assert_eq!(parse_call(other), Err(Fail::Service));
        let badcall = b"<QRZDatabase><Callsign><call>not a call</call></Callsign></QRZDatabase>";
        assert_eq!(parse_call(badcall), Err(Fail::Malformed));
    }

    #[test]
    fn bad_position_and_grid_are_dropped_not_fatal() {
        let b = b"<QRZDatabase><Callsign><call>K1ABC</call><lat>91.0</lat><lon>10</lon><grid>ZZ99</grid></Callsign></QRZDatabase>";
        let r = parse_call(b).expect("rec");
        assert!(r.pos.is_none() && r.grid.is_empty());
    }

    #[test]
    fn every_prefix_of_an_answer_is_safe() {
        for n in 0..RECORD.len() {
            let _ = parse_call(&RECORD[..n]);
            let _ = parse_session(&RECORD[..n]);
        }
    }
}
