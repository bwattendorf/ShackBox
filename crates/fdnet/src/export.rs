//! The shared log for download: the web page's second endpoint
//! (`/fieldday/log.json`, docs/FIELDDAY_ENDPOINTS.md), a page of contacts
//! at a time, and the Cabrillo and ADIF files built from the same log.
//!
//! ```text
//! {"v":1,"utc":1797600000,"me":1,
//!  "club":{"power_mw":100000,"natural":false,"call":"N0CALL","class":"3A","section":"CT"},
//!  "total":218,"entries":8,"from":0,
//!  "qsos":[[1,1,1797596000,14030,"CW","K1ABC","2A","CT",1], ...],"next":5}
//! ```
//!
//! (Whitespace added here; the answer has none.)
//!
//! - `v`, `utc`, `me`, `club`: as the feed (`feed` module).
//! - `total`: the claimed score (QSO points x power multiplier + bonus),
//!   on the first page only (`from` 0): working it out takes a pass over
//!   the whole log.
//! - `entries`: entries held (contacts and voids); `from`: the entry this
//!   page starts at (arrival order, 0-based).
//! - `qsos`: each live contact (struck-out ones left out) from entry
//!   `from` on, in arrival order: node, entry number, time (seconds since
//!   1970), kHz, mode group (`CW`, `PH`, `DG`), call, their class, their
//!   section, and 1 if it counts or 0 if it is a dupe. Dupes are listed
//!   (contest logs are sent with their dupes; the log checker removes
//!   them).
//! - `next`: the entry to ask from for the following page, left out on
//!   the last page. A page always ends on a whole contact.
//!
//! Sizes: the parts before `qsos` fit in [`LOG_HEAD_MAX`] bytes, one
//! contact in [`QSO_MAX`]; a buffer of [`LOG_HEAD_MAX`] + [`QSO_MAX`]
//! always carries at least one contact. The answer is whole JSON or
//! nothing (0).
//!
//! [`write_cabrillo`] and [`write_adif`] write the whole log as files,
//! through `contest::cabrillo` and `logbook::adif`; web/fieldday.js builds
//! the same bytes in the browser from the pages above (tests/export.rs and
//! web/test/fieldday.test.js check both against one golden file each).

use crate::feed::{class_of, mult_bonus, start, upper, Header, Out};
use crate::{Contact, Log, Mode, What};
use contest::cabrillo;
use core::fmt::Write;

/// The parts of a log page before the contacts fit in this many bytes.
pub const LOG_HEAD_MAX: usize = 320;

/// One contact item at its widest:
/// `,[255,4294967295,4294967295,4294967295,"DG","<12>","<4>","<4>",1]`.
pub const QSO_MAX: usize =
    1 + 1 + 3 + 1 + 10 + 1 + 10 + 1 + 10 + 1 + 4 + 1 + 14 + 1 + 6 + 1 + 6 + 1 + 1 + 1;

/// The longest ending: `],"next":4294967295}`.
const LOG_TAIL_MAX: usize = 20;

/// A page of the log as JSON into `out`, contacts from entry `from` on.
/// Returns the length, or 0 if the head, one contact (if any is left) and
/// the ending do not fit.
pub fn log_json<const N: usize>(log: &Log<N>, h: &Header, from: usize, out: &mut [u8]) -> usize {
    let room = out.len().saturating_sub(LOG_TAIL_MAX);
    let Some(body) = out.get_mut(..room) else {
        return 0;
    };
    let mut w = Out {
        b: body,
        n: 0,
        full: false,
    };
    start(&mut w, log, h);
    let from = from.min(log.n);
    if from == 0 {
        let _ = write!(w, ",\"total\":{}", claimed_score(log, h));
    }
    let _ = write!(w, ",\"entries\":{},\"from\":{from},\"qsos\":[", log.len());
    if w.full {
        return 0;
    }
    let mut next = None;
    let mut first = true;
    for i in from..log.n {
        let Some((e, c, counts)) = live_at(log, i) else {
            continue;
        };
        let mark = w.n;
        let _ = write!(
            w,
            "{}[{},{},{},{},\"{}\",\"{}\",\"{}\",\"{}\",{}]",
            if first { "" } else { "," },
            e.0,
            e.1,
            c.time,
            c.khz,
            crate::feed::mode_key(c.mode),
            text(c.call.as_bytes()),
            text(c.class.as_bytes()),
            text(c.section.as_bytes()),
            u8::from(counts),
        );
        if w.full {
            w.n = mark;
            w.full = false;
            if first {
                // Not even one contact fits: nothing rather than a page
                // that makes no progress.
                return 0;
            }
            next = Some(i);
            break;
        }
        first = false;
    }
    let n = w.n;
    let mut t = Out {
        b: out,
        n,
        full: false,
    };
    let _ = match next {
        Some(i) => write!(t, "],\"next\":{i}}}"),
        None => t.write_str("]}"),
    };
    if t.full {
        0
    } else {
        t.n
    }
}

fn text(b: &[u8]) -> &str {
    core::str::from_utf8(b).unwrap_or("")
}

/// The live contact at entry `i`: (node, number), the contact, whether it
/// counts (false: a dupe).
fn live_at<const N: usize>(log: &Log<N>, i: usize) -> Option<((u8, u32), Contact, bool)> {
    if log.dead.get(i).copied().unwrap_or(true) {
        return None;
    }
    let e = log.entries.get(i).copied().flatten()?;
    let What::Contact(c) = e.what else {
        return None;
    };
    Some(((e.node, e.seq), c, !log.earlier_same(&e, &c)))
}

/// The claimed score: QSO points x power multiplier + bonus.
pub fn claimed_score<const N: usize>(log: &Log<N>, h: &Header) -> u32 {
    let (mult, bonus) = mult_bonus(h);
    contest::fieldday::score(log.tally().points, mult, bonus)
}

/// UTC date (YYYYMMDD) and time (HHMMSS) of seconds since 1970.
pub fn date_time(t: u32) -> (u32, u32) {
    let days = t / 86_400;
    let secs = t % 86_400;
    // Days to a civil date (the proleptic Gregorian calendar), with the
    // year starting in March so the leap day comes last.
    let z = days + 719_468;
    let era = z / 146_097;
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + u32::from(m <= 2);
    (
        y * 10_000 + m * 100 + d,
        secs / 3600 * 10_000 + secs / 60 % 60 * 100 + secs % 60,
    )
}

/// The mode written for a mode group: the log holds only the group, so
/// phone is written as SSB and digital as DATA (Cabrillo PH and DG).
pub fn mode_text(m: Mode) -> &'static str {
    match m {
        Mode::Cw => "CW",
        Mode::Phone => "SSB",
        Mode::Digital => "DATA",
    }
}

/// Cabrillo CATEGORY-POWER from the highest power used: QRP up to 5 W,
/// LOW up to 100 W, HIGH above.
pub fn category_power(max_mw: u32) -> &'static str {
    if max_mw <= 5_000 {
        "QRP"
    } else if max_mw <= 100_000 {
        "LOW"
    } else {
        "HIGH"
    }
}

/// A writer that appends pieces to a buffer and remembers running out.
struct Cat<'a> {
    out: &'a mut [u8],
    n: usize,
    ok: bool,
}

impl Cat<'_> {
    fn put(&mut self, f: impl FnOnce(&mut [u8]) -> Option<usize>) {
        if !self.ok {
            return;
        }
        match self.out.get_mut(self.n..).and_then(f) {
            Some(k) => self.n += k,
            None => self.ok = false,
        }
    }
    fn done(self) -> Option<usize> {
        self.ok.then_some(self.n)
    }
}

/// Our exchange ("3A CT"), from the setup (each part left out if not valid).
fn sent_exchange(h: &Header, buf: &mut [u8; 20]) -> usize {
    let mut n = 0;
    let mut cb = [0u8; 3];
    if let Some(cs) = class_of(&h.setup, &mut cb).and_then(|k| cb.get(..k)) {
        for (d, s) in buf.iter_mut().zip(cs) {
            *d = *s;
            n += 1;
        }
    }
    let mut sb = [0u8; 12];
    if let Some(sec) = upper(h.setup.section, &mut sb).and_then(|k| sb.get(..k)) {
        if n > 0 {
            if let Some(d) = buf.get_mut(n) {
                *d = b' ';
                n += 1;
            }
        }
        for s in sec {
            if let Some(d) = buf.get_mut(n) {
                *d = *s;
                n += 1;
            }
        }
    }
    n
}

/// The whole log as a Cabrillo 3.0 file (ARRL-FD; CR LF lines) into
/// `out`. Header: CONTEST, CALLSIGN, LOCATION (our section),
/// CATEGORY-POWER, CLAIMED-SCORE, CREATED-BY; then one `QSO:` line per
/// live contact in arrival order (dupes included); `END-OF-LOG:`.
/// `None` if it does not fit.
pub fn write_cabrillo<const N: usize>(log: &Log<N>, h: &Header, out: &mut [u8]) -> Option<usize> {
    let mut cb = [0u8; 12];
    let call = upper(h.setup.call, &mut cb)
        .and_then(|k| cb.get(..k))
        .map_or("", text);
    let mut sb = [0u8; 12];
    let section = upper(h.setup.section, &mut sb)
        .and_then(|k| sb.get(..k))
        .map_or("", text);
    let hd = cabrillo::Header {
        contest: "ARRL-FD",
        callsign: call,
        location: section,
        category_power: category_power(h.setup.max_mw),
        claimed_score: Some(claimed_score(log, h)),
        created_by: "ShackBox",
        ..cabrillo::Header::default()
    };
    let mut eb = [0u8; 20];
    let en = sent_exchange(h, &mut eb);
    let sent = eb.get(..en).map_or("", text);
    let mut o = Cat {
        out,
        n: 0,
        ok: true,
    };
    o.put(|b| cabrillo::write_header(&hd, b));
    for i in 0..log.n {
        let Some((_, c, _)) = live_at(log, i) else {
            continue;
        };
        let (date, time) = date_time(c.time);
        let mut rcvd = [0u8; 9];
        let rl = {
            let cl = c.class.as_bytes();
            let sl = c.section.as_bytes();
            let mut k = 0;
            for &b in cl.iter().chain(b" ".iter()).chain(sl) {
                if let Some(d) = rcvd.get_mut(k) {
                    *d = b;
                    k += 1;
                }
            }
            k
        };
        let e = contest::Entry::new(
            text(c.call.as_bytes()),
            date,
            time,
            c.khz.saturating_mul(1000),
            mode_text(c.mode),
        )
        .exchange(sent, rcvd.get(..rl).map_or("", text));
        o.put(|b| cabrillo::write_qso(&e, call, false, b));
    }
    o.put(cabrillo::write_end);
    o.done()
}

/// The whole log as an ADIF file (`logbook::adif`'s header and records,
/// STATION_CALLSIGN our call) into `out`: each live contact in arrival
/// order, dupes included. `None` if it does not fit.
pub fn write_adif<const N: usize>(log: &Log<N>, h: &Header, out: &mut [u8]) -> Option<usize> {
    let mut cb = [0u8; 12];
    let call = upper(h.setup.call, &mut cb)
        .and_then(|k| cb.get(..k))
        .unwrap_or(&[]);
    let mut o = Cat {
        out,
        n: 0,
        ok: true,
    };
    o.put(logbook::adif::write_header);
    for i in 0..log.n {
        let Some((_, c, _)) = live_at(log, i) else {
            continue;
        };
        let mut q = logbook::Qso::new();
        q.call.set(c.call.as_bytes());
        let (date, time) = date_time(c.time);
        q.date = date;
        q.time = time;
        q.set_freq(c.khz.saturating_mul(1000));
        q.mode.set(mode_text(c.mode).as_bytes());
        o.put(|b| logbook::adif::write_record(&q, call, b));
    }
    o.done()
}
