//! RadioID.net: DMR ID to call and call to DMR ID, and its bulk user
//! list's rows.
//!
//! **Unverified.** RadioID.net's own API page refused automated reading
//! (a browser check) on 2026-12-18 and again on 2026-12-20, so the request
//! and answer here are the shape widely used by other programs:
//! `GET /api/dmr/user/?id=<id>` or `?callsign=<call>`, answering
//! `{"count":N,"results":[{"id":..,"callsign":"..","fname":"..",
//! "surname":"..","city":"..","state":"..","country":".."}]}`. The bulk
//! list's CSV header `RADIO_ID,CALLSIGN,FIRST_NAME,LAST_NAME,CITY,STATE,
//! COUNTRY` is also only community-documented; the reader finds columns
//! by name, so a reordered file still reads. A 2026 notice (BrandMeister
//! news, 2026-06-15) says RadioID verifies IDs yearly; whether the API now
//! wants a key could not be read. Check radioid.net/api before turning
//! this on. No secret is sent; HTTPS anyway.
//!
//! The firmware already keeps an on-card ID table (`IDS.BIN`, OpenDMR's
//! format, made on the PC from RadioID's list); this crate does not add a
//! second one: [`CsvColumns`] is for a PC tool or the radio reading a
//! small user-made file.

use crate::jtext;
use crate::record::{CallRecord, DmrUser};
use crate::text::{call_sign, Text};
use crate::url::{BuildError, PathWriter};
use crate::Fail;
use hamclock::jscan::{Elems, Members, Val};

/// The largest DMR ID (24 bits, the top of the range less the reserved
/// all-call block), and the smallest.
pub const ID_MAX: u32 = 16_776_415;
pub const ID_MIN: u32 = 1;

const PATH: &str = "/api/dmr/user/";

/// The lookup of one DMR ID.
pub fn id_path(id: u32, buf: &mut [u8]) -> Result<usize, BuildError> {
    let mut w = PathWriter::new(buf);
    if !(ID_MIN..=ID_MAX).contains(&id) {
        w.fail(BuildError::BadArgument);
    }
    w.raw(PATH);
    w.raw("?id=");
    w.number(id);
    w.finish()
}

/// The lookup of one call's DMR IDs.
pub fn call_path(call: &str, buf: &mut [u8]) -> Result<usize, BuildError> {
    let mut w = PathWriter::new(buf);
    let c = call_sign(call);
    if c.is_none() {
        w.fail(BuildError::BadArgument);
    }
    w.raw(PATH);
    w.raw("?callsign=");
    w.query_value(c.as_ref().map_or("", |t| t.as_str()));
    w.finish()
}

fn join_name(first: &str, last: &str) -> Text<40> {
    let mut n = Text::from_str_lossy(first.trim());
    let last = last.trim();
    if !n.is_empty() && !last.is_empty() {
        n.push(' ');
    }
    n.push_str(last);
    n
}

fn user_from_json(obj: &[u8]) -> Option<DmrUser> {
    let get = |k: &[u8]| Members::get(obj, k);
    let call: Text<16> = jtext::text(get(b"callsign"));
    let mut u = CallRecord {
        call: call_sign(call.as_str())?,
        ..CallRecord::default()
    };
    u.dmr_id = jtext::unsigned(get(b"id")).or_else(|| jtext::unsigned(get(b"radio_id")))?;
    if !(ID_MIN..=ID_MAX).contains(&u.dmr_id) {
        return None;
    }
    let first: Text<40> = jtext::text(get(b"fname"));
    let last: Text<40> = jtext::text(get(b"surname"));
    u.name = join_name(first.as_str(), last.as_str());
    if u.name.is_empty() {
        u.name = jtext::text(get(b"name"));
    }
    u.qth = jtext::text(get(b"city"));
    u.state = jtext::text(get(b"state"));
    u.country = jtext::text(get(b"country"));
    Some(u)
}

/// Read an answer's users into `out`: how many were stored (the answer
/// may hold more than `out` takes; the first ones are kept), or why none.
/// A result with a bad call or ID is skipped.
pub fn parse_users(body: &[u8], out: &mut [DmrUser]) -> Result<usize, Fail> {
    let count = jtext::unsigned(Members::get(body, b"count")).ok_or(Fail::Malformed)?;
    let Some(Val::Arr(results)) = Members::get(body, b"results") else {
        return if count == 0 {
            Err(Fail::NotFound)
        } else {
            Err(Fail::Malformed)
        };
    };
    let mut n = 0;
    let mut walk = Elems::new(results);
    for v in walk.by_ref() {
        let Val::Obj(o) = v else { continue };
        if let (Some(u), Some(slot)) = (user_from_json(o), out.get_mut(n)) {
            *slot = u;
            n += 1;
        }
    }
    if walk.failed {
        return Err(Fail::Malformed);
    }
    if n == 0 {
        return Err(Fail::NotFound);
    }
    Ok(n)
}

/// Where each wanted column is in the bulk list (found from its header).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct CsvColumns {
    id: usize,
    call: usize,
    first: Option<usize>,
    last: Option<usize>,
    city: Option<usize>,
    state: Option<usize>,
    country: Option<usize>,
}

/// The fields of one CSV line (RFC 4180 quoting), each as raw bytes with
/// doubled quotes left for [`unquote`].
fn fields(line: &[u8]) -> impl Iterator<Item = &[u8]> {
    let line = line.strip_suffix(b"\r").unwrap_or(line);
    let mut i = 0;
    let mut done = false;
    core::iter::from_fn(move || {
        if done {
            return None;
        }
        let rest = line.get(i..).unwrap_or(&[]);
        let mut j = 0;
        let mut quoted = false;
        while let Some(&c) = rest.get(j) {
            if c == b'"' {
                quoted = !quoted;
            } else if c == b',' && !quoted {
                break;
            }
            j += 1;
        }
        let f = rest.get(..j).unwrap_or(&[]);
        if j >= rest.len() {
            done = true;
        }
        i += j + 1;
        Some(f)
    })
}

/// A field's text: outer quotes removed, `""` made `"`, cut to fit.
fn unquote<const N: usize>(f: &[u8]) -> Text<N> {
    let f = f.trim_ascii();
    let inner = f
        .strip_prefix(b"\"")
        .and_then(|x| x.strip_suffix(b"\""))
        .unwrap_or(f);
    let s = core::str::from_utf8(inner).unwrap_or("");
    let mut t = Text::new();
    let mut prev_quote = false;
    for c in s.chars() {
        if c == '"' && prev_quote {
            prev_quote = false;
            continue;
        }
        prev_quote = c == '"';
        if !c.is_control() {
            t.push(c);
        }
    }
    t.trim();
    t
}

impl CsvColumns {
    /// From the header line; None without RADIO_ID and CALLSIGN columns.
    pub fn from_header(line: &[u8]) -> Option<CsvColumns> {
        let mut c = CsvColumns {
            id: usize::MAX,
            call: usize::MAX,
            first: None,
            last: None,
            city: None,
            state: None,
            country: None,
        };
        for (i, f) in fields(line).enumerate() {
            let name: Text<24> = unquote(f);
            let is = |k: &str| name.as_str().eq_ignore_ascii_case(k);
            if is("RADIO_ID") || is("ID") {
                c.id = i;
            } else if is("CALLSIGN") {
                c.call = i;
            } else if is("FIRST_NAME") || is("FNAME") {
                c.first = Some(i);
            } else if is("LAST_NAME") || is("SURNAME") {
                c.last = Some(i);
            } else if is("CITY") {
                c.city = Some(i);
            } else if is("STATE") {
                c.state = Some(i);
            } else if is("COUNTRY") {
                c.country = Some(i);
            }
        }
        (c.id != usize::MAX && c.call != usize::MAX).then_some(c)
    }

    /// One data line as a user; None for a blank or bad line.
    pub fn row(&self, line: &[u8]) -> Option<DmrUser> {
        let mut cols: [&[u8]; 16] = [&[]; 16];
        for (slot, f) in cols.iter_mut().zip(fields(line)) {
            *slot = f;
        }
        let at =
            |i: Option<usize>| -> &[u8] { i.and_then(|i| cols.get(i)).copied().unwrap_or(&[]) };
        let id_t: Text<12> = unquote(at(Some(self.id)));
        let call_t: Text<16> = unquote(at(Some(self.call)));
        let id = crate::record::small_number::<u32>(id_t.as_bytes())?;
        if !(ID_MIN..=ID_MAX).contains(&id) {
            return None;
        }
        let first: Text<40> = unquote(at(self.first));
        let last: Text<40> = unquote(at(self.last));
        Some(CallRecord {
            call: call_sign(call_t.as_str())?,
            dmr_id: id,
            name: join_name(first.as_str(), last.as_str()),
            qth: unquote(at(self.city)),
            state: unquote(at(self.state)),
            country: unquote(at(self.country)),
            ..CallRecord::default()
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn paths() {
        let mut b = [0u8; 64];
        let n = id_path(3_100_001, &mut b).expect("built");
        assert_eq!(&b[..n], b"/api/dmr/user/?id=3100001");
        assert_eq!(id_path(0, &mut b), Err(BuildError::BadArgument));
        assert_eq!(id_path(ID_MAX + 1, &mut b), Err(BuildError::BadArgument));
        assert!(id_path(ID_MAX, &mut b).is_ok());
        let n = call_path("k1abc", &mut b).expect("built");
        assert_eq!(&b[..n], b"/api/dmr/user/?callsign=K1ABC");
    }

    // Made up, in the shape other programs document.
    const TWO: &[u8] = br#"{"count":2,"results":[
 {"callsign":"K1ABC","city":"Testville","country":"United States","fname":"Pat","id":3100001,"remarks":"","state":"Connecticut","surname":"Example"},
 {"callsign":"K1ABC","city":"Testville","country":"United States","fname":"Pat","id":3100002,"remarks":"","state":"Connecticut","surname":""}]}"#;

    #[test]
    fn users_from_json() {
        let mut out = [DmrUser::default(); 4];
        assert_eq!(parse_users(TWO, &mut out), Ok(2));
        assert_eq!(out[0].call.as_str(), "K1ABC");
        assert_eq!(out[0].dmr_id, 3_100_001);
        assert_eq!(out[0].name.as_str(), "Pat Example");
        assert_eq!(out[0].qth.as_str(), "Testville");
        assert_eq!(out[1].name.as_str(), "Pat");
        let mut one = [DmrUser::default(); 1];
        assert_eq!(parse_users(TWO, &mut one), Ok(1));
        assert_eq!(
            parse_users(br#"{"count":0,"results":[]}"#, &mut out),
            Err(Fail::NotFound)
        );
        assert_eq!(
            parse_users(br#"{"count":0}"#, &mut out),
            Err(Fail::NotFound)
        );
        assert_eq!(
            parse_users(br#"{"results":[]}"#, &mut out),
            Err(Fail::Malformed)
        );
        assert_eq!(
            parse_users(
                br#"{"count":1,"results":[{"callsign":"bad call","id":5}]}"#,
                &mut out
            ),
            Err(Fail::NotFound)
        );
        assert_eq!(
            parse_users(b"<html>checking your browser</html>", &mut out),
            Err(Fail::Malformed)
        );
        for n in 0..TWO.len() {
            let _ = parse_users(&TWO[..n], &mut out);
        }
    }

    #[test]
    fn csv_by_column_name() {
        let c =
            CsvColumns::from_header(b"RADIO_ID,CALLSIGN,FIRST_NAME,LAST_NAME,CITY,STATE,COUNTRY\r")
                .expect("header");
        let u = c
            .row(b"3100001,K1ABC,Pat,Example,Testville,Connecticut,United States\r")
            .expect("row");
        assert_eq!(
            (u.dmr_id, u.call.as_str(), u.name.as_str()),
            (3_100_001, "K1ABC", "Pat Example")
        );
        assert_eq!(
            (u.qth.as_str(), u.state.as_str(), u.country.as_str()),
            ("Testville", "Connecticut", "United States")
        );
        let u = c
            .row(b"3100002,n0call,\"Sam, Jr\",\"\"\"Q\"\" Sample\",,,")
            .expect("quoted");
        assert_eq!(u.call.as_str(), "N0CALL");
        assert_eq!(u.name.as_str(), "Sam, Jr \"Q\" Sample");
        assert!(u.qth.is_empty());

        let r = CsvColumns::from_header(b"callsign,country,radio_id").expect("reordered");
        let u = r.row(b"K1ABC,United States,3100003").expect("row");
        assert_eq!(
            (u.dmr_id, u.country.as_str(), u.name.as_str()),
            (3_100_003, "United States", "")
        );

        assert!(CsvColumns::from_header(b"CALLSIGN,NAME").is_none());
        assert!(c.row(b"").is_none());
        assert!(c.row(b"0,K1ABC").is_none());
        assert!(c.row(b"abc,K1ABC").is_none());
        assert!(c.row(b"3100001,not a call").is_none());
        assert!(c.row(b"99999999,K1ABC").is_none());
    }
}
