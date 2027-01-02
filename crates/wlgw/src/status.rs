//! Winlink's gateway list as its web API returns it (the `GatewayStatus`
//! answer, JSON): read in pieces of any size and handed out one
//! [`Channel`] at a time, so the whole list (some 2000 gateways, about
//! 5000 channels, megabytes of text) never has to be in memory.
//!
//! ```text
//! {"Gateways":[
//!   {"Callsign":"N0GATE-10","BaseCallsign":"N0GATE","Latitude":41.5,"Longitude":-73.0,
//!    "Timestamp":"\/Date(1796576100000)\/","LastStatus":"Sun, 06 Dec 2026 16:55:00 UTC",
//!    "HoursSinceStatus":1,"Comments":"","RequestedMode":"AnyAll",
//!    "GatewayChannels":[
//!      {"Frequency":145050000,"Mode":0,"SupportedModes":"Packet 1200","Gridsquare":"FN31pr",
//!       "OperatingHours":"00-23","Baud":"1200","RadioRange":"8","Antenna":"Omni",
//!       "ServiceCode":"PUBLIC","Timestamp":"\/Date(1796576100000)\/"}, ...]},
//!   ...],
//!  "ResponseStatus":{}}
//! ```
//!
//! Field names (any case) are those of Pat's `cmsapi` client (MIT) and
//! Winlink's API. Keys may come in any order: a gateway's channels are
//! held (up to [`CHANNELS_MAX`]) until the gateway's object closes, then
//! handed out with its call and position. Unknown fields are skipped.
//! A channel with no usable call or frequency is counted and dropped.
//!
//! The modem is the first word of `SupportedModes`; a `ServiceCode` that
//! names one of [`NAMED_HF`] goes before it, because a gateway running
//! such a modem in VARA's place may be listed as a VARA one.

use crate::grid;
use crate::json::{JsonError, Kind, Parser, Sink, DEPTH_MAX};
use crate::{
    modem, Channel, Family, Modem, CALL_LEN, FLAG_CENTRE, FLAG_FM, FLAG_NO_POS, FLAG_POS_FROM_GRID,
    FLAG_PUBLIC, MODEM_LEN, NAMED_HF,
};

/// Channels held for one gateway (the largest in a 2026 list had 39).
pub const CHANNELS_MAX: usize = 48;
/// Longest error message kept from the API's `ResponseStatus`.
pub const MSG_MAX: usize = 64;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Ctx {
    Root,
    GwList,
    Gateway,
    ChanList,
    Chan,
    Resp,
    Other,
}

#[derive(Clone, Copy)]
struct Gw {
    call: [u8; CALL_LEN],
    call_ok: bool,
    lat: Option<i32>,
    lon: Option<i32>,
    seen: u32,
}

const NO_GW: Gw = Gw {
    call: [0; CALL_LEN],
    call_ok: false,
    lat: None,
    lon: None,
    seen: 0,
};

/// Counts and the API's own error, if it sent one.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub gateways: u32,
    /// Channels handed out.
    pub channels: u32,
    /// Channels dropped: no call, no frequency, or more than
    /// [`CHANNELS_MAX`] on one gateway.
    pub dropped: u32,
}

struct Acc {
    ctx: [Ctx; DEPTH_MAX + 1],
    gw: Gw,
    chans: [Channel; CHANNELS_MAX],
    nch: usize,
    cur: Channel,
    cur_ok: bool,
    cur_svc: Modem,
    stats: Stats,
    saw_list: bool,
    err_code: [u8; 16],
    err_code_len: usize,
    msg: [u8; MSG_MAX],
    msg_len: usize,
}

pub struct StatusReader {
    json: Parser,
    acc: Acc,
}

impl Default for StatusReader {
    fn default() -> Self {
        StatusReader::new()
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum StatusError {
    Json(JsonError),
    /// Valid JSON but no `Gateways` list in it.
    NoList,
    /// The API answered with an error (see [`StatusReader::api_error`]).
    Api,
}

impl StatusReader {
    pub const fn new() -> StatusReader {
        StatusReader {
            json: Parser::new(),
            acc: Acc {
                ctx: [Ctx::Other; DEPTH_MAX + 1],
                gw: NO_GW,
                chans: [Channel::EMPTY; CHANNELS_MAX],
                nch: 0,
                cur: Channel::EMPTY,
                cur_ok: false,
                cur_svc: [0; MODEM_LEN],
                stats: Stats {
                    gateways: 0,
                    channels: 0,
                    dropped: 0,
                },
                saw_list: false,
                err_code: [0; 16],
                err_code_len: 0,
                msg: [0; MSG_MAX],
                msg_len: 0,
            },
        }
    }

    /// More of the answer; `out` gets each channel as its gateway ends.
    pub fn feed<F: FnMut(&Channel)>(
        &mut self,
        data: &[u8],
        out: &mut F,
    ) -> Result<(), StatusError> {
        let mut b = Bridge {
            acc: &mut self.acc,
            out,
        };
        self.json.feed(data, &mut b).map_err(StatusError::Json)
    }

    /// The answer is complete.
    pub fn finish(&self) -> Result<Stats, StatusError> {
        self.json.finish().map_err(StatusError::Json)?;
        if self.acc.err_code_len > 0 || (self.acc.msg_len > 0 && !self.acc.saw_list) {
            return Err(StatusError::Api);
        }
        if !self.acc.saw_list {
            return Err(StatusError::NoList);
        }
        Ok(self.acc.stats)
    }

    pub fn stats(&self) -> Stats {
        self.acc.stats
    }

    /// The API's `ErrorCode` and `Message` (empty when none).
    pub fn api_error(&self) -> (&[u8], &[u8]) {
        (
            self.acc
                .err_code
                .get(..self.acc.err_code_len)
                .unwrap_or(&[]),
            self.acc.msg.get(..self.acc.msg_len).unwrap_or(&[]),
        )
    }
}

struct Bridge<'a, F> {
    acc: &'a mut Acc,
    out: &'a mut F,
}

fn is(k: &[u8], name: &[u8]) -> bool {
    k.eq_ignore_ascii_case(name)
}

impl<F: FnMut(&Channel)> Sink for Bridge<'_, F> {
    fn open(&mut self, depth: usize, key: &[u8], array: bool) {
        let a = &mut *self.acc;
        let parent = depth
            .checked_sub(1)
            .and_then(|p| a.ctx.get(p).copied())
            .unwrap_or(Ctx::Other);
        let c = match (depth, parent, array) {
            (1, _, false) => Ctx::Root,
            (_, Ctx::Root, true) if is(key, b"Gateways") => {
                a.saw_list = true;
                Ctx::GwList
            }
            (_, Ctx::Root, false) if is(key, b"ResponseStatus") => Ctx::Resp,
            (_, Ctx::GwList, false) => {
                a.gw = NO_GW;
                a.nch = 0;
                Ctx::Gateway
            }
            (_, Ctx::Gateway, true) if is(key, b"GatewayChannels") => Ctx::ChanList,
            (_, Ctx::ChanList, false) => {
                a.cur = Channel::EMPTY;
                a.cur_ok = true;
                a.cur_svc = [0; MODEM_LEN];
                Ctx::Chan
            }
            _ => Ctx::Other,
        };
        if let Some(s) = a.ctx.get_mut(depth) {
            *s = c;
        }
    }

    fn close(&mut self, depth: usize, _array: bool) {
        let a = &mut *self.acc;
        match a.ctx.get(depth).copied() {
            Some(Ctx::Chan) => {
                name_modem(&mut a.cur, &a.cur_svc);
                if a.cur_ok && a.cur.freq_hz > 0 && a.nch < CHANNELS_MAX {
                    if let Some(s) = a.chans.get_mut(a.nch) {
                        *s = a.cur;
                        a.nch += 1;
                    }
                } else {
                    a.stats.dropped = a.stats.dropped.saturating_add(1);
                }
            }
            Some(Ctx::Gateway) => {
                a.stats.gateways = a.stats.gateways.saturating_add(1);
                let gw = a.gw;
                for ch in a.chans.iter().take(a.nch) {
                    if !gw.call_ok {
                        a.stats.dropped = a.stats.dropped.saturating_add(1);
                        continue;
                    }
                    let mut c = *ch;
                    c.call = gw.call;
                    if c.last_seen == 0 {
                        c.last_seen = gw.seen;
                    }
                    match (gw.lat, gw.lon) {
                        (Some(la), Some(lo)) if (la, lo) != (0, 0) => {
                            c.lat_e7 = la;
                            c.lon_e7 = lo;
                        }
                        _ => match grid::center_e7(c.grid()) {
                            Some((la, lo)) => {
                                c.lat_e7 = la;
                                c.lon_e7 = lo;
                                c.flags |= FLAG_POS_FROM_GRID;
                            }
                            None => c.flags |= FLAG_NO_POS,
                        },
                    }
                    a.stats.channels = a.stats.channels.saturating_add(1);
                    (self.out)(&c);
                }
                a.nch = 0;
            }
            _ => {}
        }
    }

    fn scalar(&mut self, depth: usize, key: &[u8], kind: Kind, v: &[u8], cut: bool) {
        let a = &mut *self.acc;
        match a.ctx.get(depth).copied() {
            Some(Ctx::Gateway) => {
                if is(key, b"Callsign") && kind == Kind::Str {
                    a.gw.call_ok = !cut && copy_call(&mut a.gw.call, v);
                } else if is(key, b"Latitude") && kind == Kind::Num {
                    a.gw.lat = fixed_e7(v).filter(|x| x.unsigned_abs() <= 900_000_000);
                } else if is(key, b"Longitude") && kind == Kind::Num {
                    a.gw.lon = fixed_e7(v).filter(|x| x.unsigned_abs() <= 1_800_000_000);
                } else if is(key, b"Timestamp") && kind == Kind::Str {
                    a.gw.seen = dotnet_date_s(v).unwrap_or(0);
                }
            }
            Some(Ctx::Chan) => chan_field(a, key, kind, v, cut),
            Some(Ctx::Resp) => {
                if is(key, b"ErrorCode") && !v.is_empty() && v != b"0" && kind != Kind::Null {
                    a.err_code_len = copy_text(&mut a.err_code, v);
                } else if is(key, b"Message") && kind == Kind::Str {
                    a.msg_len = copy_text(&mut a.msg, v);
                }
            }
            Some(Ctx::Root) if is(key, b"ErrorCode") && kind == Kind::Num && v != b"0" => {
                a.err_code_len = copy_text(&mut a.err_code, v);
            }
            _ => {}
        }
    }
}

fn chan_field(a: &mut Acc, key: &[u8], kind: Kind, v: &[u8], cut: bool) {
    let c = &mut a.cur;
    if is(key, b"Frequency") && kind == Kind::Num {
        match fixed(v, 0).and_then(|f| u32::try_from(f).ok()) {
            Some(f) if f > 0 => c.freq_hz = f,
            _ => a.cur_ok = false,
        }
    } else if is(key, b"Mode") && kind == Kind::Num {
        c.mode_code = fixed(v, 0)
            .and_then(|m| u16::try_from(m).ok())
            .unwrap_or(0xFFFF);
    } else if is(key, b"SupportedModes") && kind == Kind::Str && !cut {
        let (f, p, fm) = classify(v);
        c.family = f;
        c.param = p;
        c.modem = modem(if f == Family::Other {
            words(v).next().unwrap_or(&[])
        } else {
            f.name()
        });
        if fm {
            c.flags |= FLAG_FM;
        }
    } else if is(key, b"Gridsquare") && kind == Kind::Str {
        c.grid = [0; 6];
        if grid::center_e7(v).is_some() {
            let n = v.len().min(6);
            if let (Some(d), Some(s)) = (c.grid.get_mut(..n), v.get(..n)) {
                d.copy_from_slice(s);
            }
        }
    } else if is(key, b"OperatingHours") && kind == Kind::Str {
        c.hours = hours(v).unwrap_or([0xFF; 2]);
    } else if is(key, b"ServiceCode") && kind == Kind::Str {
        let (open, name) = service_codes(v);
        if open {
            c.flags |= FLAG_PUBLIC;
        } else {
            c.flags &= !FLAG_PUBLIC;
        }
        a.cur_svc = name;
    } else if is(key, b"Timestamp") && kind == Kind::Str {
        c.last_seen = dotnet_date_s(v).unwrap_or(0);
    }
}

fn words(t: &[u8]) -> impl Iterator<Item = &[u8]> {
    t.split(|&c| matches!(c, b' ' | b',' | b';'))
        .filter(|w| !w.is_empty())
}

fn named_hf(m: &Modem) -> bool {
    NAMED_HF.iter().any(|n| modem(n) == *m)
}

/// The codes of a `ServiceCode` text: open to everybody? (PUBLIC among
/// them, or nothing but modem names), and the modem of [`NAMED_HF`] named
/// (zero: none). Any other code is a group's own.
fn service_codes(v: &[u8]) -> (bool, Modem) {
    let (mut public, mut group, mut name) = (false, false, [0; MODEM_LEN]);
    for w in words(v) {
        if w.eq_ignore_ascii_case(b"PUBLIC") {
            public = true;
        } else if NAMED_HF.iter().any(|n| w.eq_ignore_ascii_case(n)) {
            name = modem(w);
        } else {
            group = true;
        }
    }
    (public || (!group && name != [0; MODEM_LEN]), name)
}

/// The channel is whole: the modem its service code names, if any, and
/// where a named modem's frequency is.
fn name_modem(c: &mut Channel, svc: &Modem) {
    if *svc != [0; MODEM_LEN] {
        if matches!(c.family, Family::VaraFm | Family::Packet) {
            c.flags |= FLAG_FM;
        }
        if !matches!(c.family, Family::VaraHf | Family::Other) {
            c.param = 0;
        }
        c.family = Family::Other;
        c.modem = *svc;
    }
    if c.family == Family::Other && named_hf(&c.modem) && c.flags & FLAG_FM == 0 {
        c.flags |= FLAG_CENTRE;
    }
}

/// Family, parameter and "FM" from the `SupportedModes` text.
pub fn classify(t: &[u8]) -> (Family, u16, bool) {
    let first = words(t).next().unwrap_or(&[]);
    let rest = || words(t).skip(1);
    let number = || rest().find_map(|w| fixed(w, 0).and_then(|n| u16::try_from(n).ok()));
    let has = |s: &[u8]| rest().any(|w| w.eq_ignore_ascii_case(s));
    let fm = has(b"FM");
    if first.eq_ignore_ascii_case(b"Packet") {
        (Family::Packet, number().unwrap_or(0), false)
    } else if first.eq_ignore_ascii_case(b"Robust") {
        (Family::RobustPacket, 0, false)
    } else if first.eq_ignore_ascii_case(b"Pactor") {
        let top = rest()
            .filter_map(|w| fixed(w, 0).and_then(|n| u16::try_from(n).ok()))
            .max()
            .unwrap_or(0);
        (Family::Pactor, top, false)
    } else if first.eq_ignore_ascii_case(b"ARDOP") {
        (Family::Ardop, number().unwrap_or(0), fm)
    } else if first.eq_ignore_ascii_case(b"VARA") {
        if fm {
            (Family::VaraFm, u16::from(has(b"WIDE")), false)
        } else {
            (Family::VaraHf, number().unwrap_or(2300), false)
        }
    } else if first.eq_ignore_ascii_case(b"WINMOR") {
        (Family::Winmor, number().unwrap_or(0), fm)
    } else {
        (Family::Other, number().unwrap_or(0), fm)
    }
}

/// `00-23` to [first, last] hour.
fn hours(v: &[u8]) -> Option<[u8; 2]> {
    let mut it = v.split(|&c| c == b'-');
    let a = fixed(it.next()?, 0)?;
    let b = fixed(it.next()?, 0)?;
    if it.next().is_some() || !(0..24).contains(&a) || !(0..24).contains(&b) {
        return None;
    }
    Some([a as u8, b as u8])
}

/// `/Date(1796576100000)/` (milliseconds, maybe with `+0000` after) to
/// Unix seconds.
pub fn dotnet_date_s(v: &[u8]) -> Option<u32> {
    let start = v.iter().position(|&c| c == b'(')? + 1;
    let digits = v.get(start..)?;
    let n = digits.iter().take_while(|c| c.is_ascii_digit()).count();
    if n == 0 || n > 15 {
        return None;
    }
    let mut ms: u64 = 0;
    for &d in digits.get(..n)? {
        ms = ms * 10 + u64::from(d - b'0');
    }
    u32::try_from(ms / 1000).ok()
}

/// Upper-case call of letters, digits, `-` and `/`; false if unusable.
fn copy_call(dst: &mut [u8; CALL_LEN], v: &[u8]) -> bool {
    *dst = [0; CALL_LEN];
    if v.is_empty() || v.len() > CALL_LEN {
        return false;
    }
    for (d, &c) in dst.iter_mut().zip(v) {
        if !(c.is_ascii_alphanumeric() || c == b'-' || c == b'/') {
            return false;
        }
        *d = c.to_ascii_uppercase();
    }
    true
}

fn copy_text(dst: &mut [u8], v: &[u8]) -> usize {
    let n = v.len().min(dst.len());
    for (d, &c) in dst.iter_mut().zip(v.iter()) {
        *d = if (0x20..0x7F).contains(&c) { c } else { b'?' };
    }
    n
}

/// A decimal number in degrees to 1e-7 degrees.
fn fixed_e7(v: &[u8]) -> Option<i32> {
    fixed(v, 7).and_then(|x| i32::try_from(x).ok())
}

/// A decimal number (`-71.123456`, `145050000`, `1.4505E8`) as an
/// integer with `places` decimals, digits past them dropped; `None` if it
/// is not a number or too big.
pub fn fixed(s: &[u8], places: u32) -> Option<i64> {
    let (neg, s) = match s.split_first() {
        Some((b'-', r)) => (true, r),
        Some((b'+', r)) => (false, r),
        _ => (false, s),
    };
    let (mant, exp) = match s.iter().position(|&c| c == b'e' || c == b'E') {
        Some(i) => {
            let e = s.get(i + 1..)?;
            let (eneg, e) = match e.split_first() {
                Some((b'-', r)) => (true, r),
                Some((b'+', r)) => (false, r),
                _ => (false, e),
            };
            if e.is_empty() || e.len() > 3 || !e.iter().all(u8::is_ascii_digit) {
                return None;
            }
            let mut n: i32 = 0;
            for &d in e {
                n = n * 10 + i32::from(d - b'0');
            }
            (s.get(..i)?, if eneg { -n } else { n })
        }
        None => (s, 0),
    };
    let dot = mant.iter().position(|&c| c == b'.');
    let (int, frac) = match dot {
        Some(i) => (mant.get(..i)?, mant.get(i + 1..)?),
        None => (mant, &[][..]),
    };
    if (int.is_empty() && frac.is_empty()) || !int.iter().chain(frac).all(u8::is_ascii_digit) {
        return None;
    }
    // digits as one integer, then shift the decimal point
    let shift = i32::try_from(places).ok()? + exp - i32::try_from(frac.len()).ok()?;
    let mut v: i64 = 0;
    for &d in int.iter().chain(frac) {
        v = v.checked_mul(10)?.checked_add(i64::from(d - b'0'))?;
    }
    if shift >= 0 {
        for _ in 0..shift {
            v = v.checked_mul(10)?;
        }
    } else {
        for _ in 0..(-shift).min(40) {
            v /= 10;
        }
    }
    if v > i64::from(i32::MAX) * 1000 {
        return None;
    }
    Some(if neg { -v } else { v })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn numbers() {
        assert_eq!(fixed(b"145050000", 0), Some(145_050_000));
        assert_eq!(fixed(b"145050000.0", 0), Some(145_050_000));
        assert_eq!(fixed(b"1.4505E8", 0), Some(145_050_000));
        assert_eq!(fixed(b"-71.1234567", 7), Some(-711_234_567));
        assert_eq!(fixed(b"-71.123456789", 7), Some(-711_234_567));
        assert_eq!(fixed(b"41.5", 7), Some(415_000_000));
        assert_eq!(fixed(b"12", 7), Some(120_000_000));
        assert_eq!(fixed(b"4.15e1", 7), Some(415_000_000));
        assert_eq!(fixed(b"1e-3", 7), Some(10_000));
        for bad in [
            &b""[..],
            b"-",
            b".",
            b"1.2.3",
            b"abc",
            b"1e",
            b"1e1234",
            b"99999999999999999999",
        ] {
            assert_eq!(fixed(bad, 7), None, "{:?}", core::str::from_utf8(bad));
        }
    }

    #[test]
    fn mode_texts() {
        assert_eq!(classify(b"Packet 1200"), (Family::Packet, 1200, false));
        assert_eq!(classify(b"Packet 9600"), (Family::Packet, 9600, false));
        assert_eq!(classify(b"Robust Packet"), (Family::RobustPacket, 0, false));
        assert_eq!(classify(b"Pactor 1,2,3,4"), (Family::Pactor, 4, false));
        assert_eq!(classify(b"Pactor 2"), (Family::Pactor, 2, false));
        assert_eq!(classify(b"ARDOP 2000"), (Family::Ardop, 2000, false));
        assert_eq!(classify(b"ARDOP 2000 FM"), (Family::Ardop, 2000, true));
        assert_eq!(classify(b"VARA"), (Family::VaraHf, 2300, false));
        assert_eq!(classify(b"VARA 500"), (Family::VaraHf, 500, false));
        assert_eq!(classify(b"VARA 2750"), (Family::VaraHf, 2750, false));
        assert_eq!(classify(b"VARA FM"), (Family::VaraFm, 0, false));
        assert_eq!(classify(b"VARA FM WIDE"), (Family::VaraFm, 1, false));
        assert_eq!(classify(b"WINMOR 1600"), (Family::Winmor, 1600, false));
        assert_eq!(classify(b"Unknown"), (Family::Other, 0, false));
        assert_eq!(classify(b""), (Family::Other, 0, false));
    }

    #[test]
    fn dates_and_hours() {
        assert_eq!(dotnet_date_s(b"/Date(1796576100000)/"), Some(1_796_576_100));
        assert_eq!(
            dotnet_date_s(b"/Date(1796576100999+0000)/"),
            Some(1_796_576_100)
        );
        assert_eq!(dotnet_date_s(b"/Date()/"), None);
        assert_eq!(dotnet_date_s(b"yesterday"), None);
        assert_eq!(hours(b"00-23"), Some([0, 23]));
        assert_eq!(hours(b"22-06"), Some([22, 6]));
        assert_eq!(hours(b"00-24"), None);
        assert_eq!(hours(b"all day"), None);
    }
}
