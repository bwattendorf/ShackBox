//! The Field Day web page's JSON feed (docs/cloud/fd-web.md, web/fieldday.js):
//! the shared log's score board, built from the log this node holds.
//!
//! ```text
//! {"v":1,"utc":1797600000,"me":1,
//!  "club":{"power_mw":100000,"natural":false,"call":"N0CALL","class":"3A","section":"CT"},
//!  "score":{"contacts":5,"dupes":1,"voided":1,"points":9,"mult":2,"bonus":200,"total":218,
//!           "cw":3,"ph":1,"dg":1,"entries":8,"refused":0,"rate10":0,"rate60":4,
//!           "last_qso":1797599400},
//!  "stations":[{"node":1,"me":true,"entries":5,"contacts":2,"dupes":1,"voided":1,"points":3,
//!               "rate10":0,"rate60":1,"last_qso":1797598000},
//!              {"node":2,"entries":3,"contacts":3,"dupes":0,"voided":0,"points":6,
//!               "rate10":0,"rate60":3,"last_qso":1797599400,"heard":1797599990}, ...],
//!  "grid":[{"band":"40m","cw":2,"ph":1,"dg":0,"dupes":0}, ...],
//!  "bonus":[{"kind":1,"name":"Media publicity","count":0,"points":100}, ...],
//!  "worked":{"from":0,"calls":[["K1ABC","40m PH","20m CW"], ...],"next":7}}
//! ```
//!
//! (Whitespace added here; the feed has none. The whole example is
//! web/test/fieldday_feed.json, written by tests/feed.rs.)
//!
//! - `utc`: when the feed was made (the caller's clock, seconds since
//!   1970). `me`: this node.
//! - `club`: the Field Day setup; `call`, `class` and `section` are left
//!   out when empty or not valid (letters, digits and `/` only).
//! - `score`: over the whole shared log. `points` are contact points
//!   before the power multiplier `mult`; `bonus` the bonus points (caps
//!   and classes applied); `total` = points x mult + bonus. `cw`, `ph`,
//!   `dg`: counting contacts by mode. `entries`: entries held (contacts
//!   and voids); `refused`: entries lost to a full log. `rate10`,
//!   `rate60`: the rate meter, counting contacts made in the last 10 and 60
//!   minutes before `utc` (see [`rate_age`]). `last_qso`: the latest
//!   contact time in the log (left out when there is none).
//! - `stations`: each node in the log (in the order first heard), then
//!   nodes only heard from (no entries yet), at most `MAX_NODES` in all.
//!   `me` only on this node. `rate10`, `rate60`: its rate meter (they add
//!   up to the score's). `last_qso`: its latest contact; `heard`: when
//!   a message from it last arrived (from the caller); each left out when
//!   unknown.
//! - `grid`: bands with any contact entry, in frequency order; counting
//!   contacts by mode and the dupes on the band.
//! - `bonus`: each bonus kind claimed (`contest::fieldday::Bonus` numbers,
//!   the last claim of a kind), with what it is worth to the class (0: the
//!   class may not claim it).
//! - `worked`: the dupe sheet, a page at a time: each call with the band
//!   and mode slots it has been worked in (live contacts, struck-out ones
//!   not), modes `CW`, `PH`, `DG`. A call is listed at the entry where it
//!   first appears (arrival order, 0-based), from entry `from` on; `next`
//!   is the entry to ask from for the following page, left out on the last
//!   page. A page always ends on a whole call.
//!
//! Every part above `worked` always fits in [`HEAD_MAX`] bytes; the feed
//! is whole JSON or nothing (0). No escaping is needed: every string is
//! letters, digits, `/`, `.`, `-` or spaces. `no_std`, no allocation; one
//! pass over the log (about n^2 / 2 comparisons, as `Log::tally`), and the
//! dupe sheet about the same again.

use crate::{Log, Mode, What, MAX_NODES};
use contest::fieldday::{self, Bonus, Class, Source};
use core::fmt::{self, Write};

/// Feed format version.
pub const VERSION: u32 = 1;

/// Every part of the feed but the worked calls fits in this many bytes
/// (with every number at its widest; usually under 2 kB).
pub const HEAD_MAX: usize = 8192;

/// The longest worked-call item (a call worked in every slot): a comma,
/// `["` + 12 + `"`, each slot as `,"1.25m DG"` at most, `]`.
pub const CALL_MAX: usize = 1 + 15 + 3 * BANDS.len() * 11 + 1;

/// Band names in frequency order, as the feed writes them (the bands of
/// `logbook::band`, lower case).
pub const BANDS: [&str; 18] = [
    "2190m", "630m", "160m", "80m", "60m", "40m", "30m", "20m", "17m", "15m", "12m", "10m", "6m",
    "2m", "1.25m", "70cm", "33cm", "23cm",
];

/// Mode keys in `Mode::code` order.
const MODES: [&str; 3] = ["CW", "PH", "DG"];

/// The bonus names, by `Bonus` kind number (`Bonus::from_kind`).
pub const BONUS_NAMES: [&str; 19] = [
    "100% emergency power",
    "Media publicity",
    "Public location",
    "Public information table",
    "Message to section manager",
    "Formal messages handled",
    "Satellite contact",
    "Alternate power",
    "W1AW bulletin",
    "Educational activity",
    "Elected official visit",
    "Served agency visit",
    "GOTA contacts",
    "GOTA coach",
    "Web submission",
    "Youth participation",
    "Social media",
    "Safety officer",
    "Site responsibilities",
];

/// The Field Day setup of the station serving the page.
#[derive(Clone, Copy, Debug)]
pub struct Setup<'a> {
    /// The station's call (left out if empty or not valid).
    pub call: &'a [u8],
    /// Transmitters, 1..=99 (the class is left out otherwise).
    pub transmitters: u8,
    pub class: Class,
    /// ARRL/RAC section or DX (left out if empty or not valid).
    pub section: &'a [u8],
    /// Highest output power used, milliwatts.
    pub max_mw: u32,
    pub source: Source,
}

/// A bonus claimed: `kind` as `Bonus::from_kind`, `count` where it counts.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Claim {
    pub kind: u8,
    pub count: u16,
}

/// When a message from `node` last arrived (seconds since 1970).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Heard {
    pub node: u8,
    pub utc: u32,
}

/// Everything the feed needs besides the log.
#[derive(Clone, Copy, Debug)]
pub struct Header<'a> {
    /// Now, seconds since 1970.
    pub utc: u32,
    pub setup: Setup<'a>,
    /// Bonus claims; the last claim of a kind counts, unknown kinds are
    /// left out.
    pub bonus: &'a [Claim],
    /// Last heard times; the last of a node counts, node 0 is left out.
    pub heard: &'a [Heard],
}

/// The rate meter's windows, seconds: the last 10 and the last 60 minutes.
pub const RATE_WINDOWS: [u32; 2] = [600, 3600];

/// A contact time up to this many seconds after "now" (another station's
/// clock a little ahead) counts as made now; further ahead it is not
/// counted in any window.
pub const RATE_SKEW: u32 = 60;

/// How long before `now` a contact at `t` was made, for the rate meter:
/// `None` when it is more than [`RATE_SKEW`] seconds in the future. Never
/// wraps: a time "ahead" is never read as long ago.
pub fn rate_age(now: u32, t: u32) -> Option<u32> {
    match now.checked_sub(t) {
        Some(a) => Some(a),
        None if t - now <= RATE_SKEW => Some(0),
        None => None,
    }
}

/// Which rate windows (10 min, 60 min) a contact at `t` falls in at `now`.
pub fn rate_in(now: u32, t: u32) -> [bool; 2] {
    match rate_age(now, t) {
        Some(a) => RATE_WINDOWS.map(|w| a < w),
        None => [false; 2],
    }
}

/// What one node's entries add up to.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct NodeSum {
    pub contacts: u32,
    pub dupes: u32,
    pub voided: u32,
    pub points: u32,
    pub last_qso: Option<u32>,
    /// Counting contacts in the last 10 and 60 minutes (`sums_at`).
    pub rate: [u32; 2],
}

/// The log added up for the feed.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Sums {
    pub tally: crate::Tally,
    /// By the index of `Log::nodes`.
    pub nodes: [NodeSum; MAX_NODES],
    /// Counting contacts by band (`BANDS` index) and mode (`Mode::code`).
    pub grid: [[u32; 3]; BANDS.len()],
    pub band_dupes: [u32; BANDS.len()],
    /// Contact entries (any state) by band: which bands to show.
    pub band_used: [u32; BANDS.len()],
    pub last_qso: Option<u32>,
    /// Counting contacts in the last 10 and 60 minutes (`sums_at`; zero
    /// from `sums`).
    pub rate: [u32; 2],
}

/// The `BANDS` index of a frequency, if it is on one.
pub fn band_index(khz: u32) -> Option<usize> {
    let n = logbook::band::name(khz.saturating_mul(1000));
    if n.is_empty() {
        return None;
    }
    BANDS.iter().position(|b| b.eq_ignore_ascii_case(n))
}

fn later(a: Option<u32>, t: u32) -> Option<u32> {
    Some(a.map_or(t, |a| a.max(t)))
}

/// Add up the log: the same numbers as `Log::tally`, and by node and band.
pub fn sums<const N: usize>(log: &Log<N>) -> Sums {
    sums_inner(log, None)
}

/// As [`sums`], and the rate meter at `now` (seconds since 1970): counting
/// contacts (not dupes, not struck out) made in the last 10 and 60 minutes,
/// overall and by node. Each contact is looked at once, so it is counted
/// at most once in each window.
pub fn sums_at<const N: usize>(log: &Log<N>, now: u32) -> Sums {
    sums_inner(log, Some(now))
}

fn sums_inner<const N: usize>(log: &Log<N>, now: Option<u32>) -> Sums {
    let mut s = Sums::default();
    for (e, &dead) in log.entries.iter().zip(log.dead.iter()).take(log.n) {
        let Some(e) = e else { continue };
        let What::Contact(c) = e.what else { continue };
        let state = if dead {
            None
        } else {
            Some(!log.earlier_same(e, &c))
        };
        let node = log
            .nodes()
            .iter()
            .position(|n| n.0 == e.node)
            .and_then(|i| s.nodes.get_mut(i));
        let mut dummy = NodeSum::default();
        let ns = node.unwrap_or(&mut dummy);
        let band = band_index(c.khz);
        if let Some(u) = band.and_then(|b| s.band_used.get_mut(b)) {
            *u += 1;
        }
        let m = usize::from(c.mode.code());
        match state {
            Some(true) => {
                s.tally.contacts += 1;
                s.tally.points += c.mode.points();
                if let Some(x) = s.tally.by_mode.get_mut(m) {
                    *x += 1;
                }
                ns.contacts += 1;
                ns.points += c.mode.points();
                if let Some(x) = band
                    .and_then(|b| s.grid.get_mut(b))
                    .and_then(|g| g.get_mut(m))
                {
                    *x += 1;
                }
                if let Some(now) = now {
                    for (k, inside) in rate_in(now, c.time).into_iter().enumerate() {
                        if inside {
                            if let (Some(a), Some(b)) = (s.rate.get_mut(k), ns.rate.get_mut(k)) {
                                *a += 1;
                                *b += 1;
                            }
                        }
                    }
                }
            }
            Some(false) => {
                s.tally.dupes += 1;
                ns.dupes += 1;
                if let Some(x) = band.and_then(|b| s.band_dupes.get_mut(b)) {
                    *x += 1;
                }
            }
            None => {
                s.tally.voided += 1;
                ns.voided += 1;
            }
        }
        if state.is_some() {
            ns.last_qso = later(ns.last_qso, c.time);
            s.last_qso = later(s.last_qso, c.time);
        }
    }
    s
}

/// A writer into a byte slice that stops (and says so) when full.
pub(crate) struct Out<'a> {
    pub(crate) b: &'a mut [u8],
    pub(crate) n: usize,
    pub(crate) full: bool,
}

impl Write for Out<'_> {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        let end = self.n.checked_add(s.len()).ok_or(fmt::Error)?;
        match self.b.get_mut(self.n..end) {
            Some(d) if !self.full => {
                d.copy_from_slice(s.as_bytes());
                self.n = end;
                Ok(())
            }
            _ => {
                self.full = true;
                Err(fmt::Error)
            }
        }
    }
}

/// Letters, digits and '/', 1..=12 of them.
fn valid_text(t: &[u8]) -> Option<&str> {
    if t.is_empty() || t.len() > 12 || !t.iter().all(|c| c.is_ascii_alphanumeric() || *c == b'/') {
        return None;
    }
    core::str::from_utf8(t).ok()
}

/// Upper-cased copy of valid text.
pub(crate) fn upper(t: &[u8], buf: &mut [u8; 12]) -> Option<usize> {
    valid_text(t)?;
    for (d, c) in buf.iter_mut().zip(t) {
        *d = c.to_ascii_uppercase();
    }
    Some(t.len())
}

fn put_text(w: &mut Out, key: &str, t: &[u8]) {
    let mut b = [0u8; 12];
    if let Some(n) = upper(t, &mut b) {
        if let Some(s) = b.get(..n).and_then(|s| core::str::from_utf8(s).ok()) {
            let _ = write!(w, ",\"{key}\":\"{s}\"");
        }
    }
}

/// The bonus claims, one per kind (the last), in kind order.
fn claims(h: &Header) -> ([Option<Claim>; 19], [Bonus; 19], usize) {
    let mut by_kind = [None; 19];
    for c in h.bonus {
        if let Some(s) = by_kind.get_mut(usize::from(c.kind)) {
            *s = Some(*c);
        }
    }
    let mut list = [Bonus::Media; 19];
    let mut n = 0;
    for c in by_kind.iter().flatten() {
        if let (Some(b), Some(d)) = (Bonus::from_kind(c.kind, c.count), list.get_mut(n)) {
            *d = b;
            n += 1;
        }
    }
    (by_kind, list, n)
}

fn heard_of(h: &Header, node: u8) -> Option<u32> {
    h.heard
        .iter()
        .rev()
        .find(|x| x.node == node && node != 0)
        .map(|x| x.utc)
}

/// The class text ("3A") of the setup, if its transmitters are 1..=99.
pub(crate) fn class_of(su: &Setup, buf: &mut [u8; 3]) -> Option<usize> {
    fieldday::class_text(su.transmitters, su.class, buf)
}

/// `{"v":1,"utc":..,"me":..,"club":{...}` (the feed's and the log's start).
pub(crate) fn start<const N: usize>(w: &mut Out, log: &Log<N>, h: &Header) {
    let su = &h.setup;
    let _ = write!(w, "{{\"v\":{VERSION},\"utc\":{},\"me\":{}", h.utc, log.me());
    let _ = w.write_str(",\"club\":{");
    let _ = write!(
        w,
        "\"power_mw\":{},\"natural\":{}",
        su.max_mw,
        su.source == Source::Natural
    );
    put_text(w, "call", su.call);
    let mut cb = [0u8; 3];
    if let Some(cs) = class_of(su, &mut cb)
        .and_then(|n| cb.get(..n))
        .and_then(|c| core::str::from_utf8(c).ok())
    {
        let _ = write!(w, ",\"class\":\"{cs}\"");
    }
    put_text(w, "section", su.section);
    let _ = w.write_str("}");
}

/// The power multiplier and the bonus points of the header.
pub(crate) fn mult_bonus(h: &Header) -> (u32, u32) {
    let su = &h.setup;
    let (_, list, nb) = claims(h);
    let bonus = fieldday::bonus_points(su.class, list.get(..nb).unwrap_or(&[]));
    (fieldday::power_multiplier(su.max_mw, su.source), bonus)
}

fn head<const N: usize>(w: &mut Out, log: &Log<N>, h: &Header, s: &Sums) {
    let su = &h.setup;
    start(w, log, h);
    let (by_kind, _, _) = claims(h);
    let (mult, bonus) = mult_bonus(h);
    let t = &s.tally;
    let _ = write!(
        w,
        ",\"score\":{{\"contacts\":{},\"dupes\":{},\"voided\":{},\"points\":{},\"mult\":{mult},\"bonus\":{bonus},\"total\":{},\"cw\":{},\"ph\":{},\"dg\":{},\"entries\":{},\"refused\":{},\"rate10\":{},\"rate60\":{}",
        t.contacts,
        t.dupes,
        t.voided,
        t.points,
        fieldday::score(t.points, mult, bonus),
        t.by_mode[0],
        t.by_mode[1],
        t.by_mode[2],
        log.len(),
        log.refused,
        s.rate[0],
        s.rate[1],
    );
    if let Some(q) = s.last_qso {
        let _ = write!(w, ",\"last_qso\":{q}");
    }
    let _ = w.write_str("}");

    let _ = w.write_str(",\"stations\":[");
    let mut shown = 0usize;
    for (i, &(node, have)) in log.nodes().iter().enumerate() {
        let ns = s.nodes.get(i).copied().unwrap_or_default();
        station(
            w,
            shown,
            node,
            node == log.me(),
            have,
            &ns,
            heard_of(h, node),
        );
        shown += 1;
    }
    for (k, x) in h.heard.iter().enumerate() {
        if shown >= MAX_NODES {
            break;
        }
        let first = !h.heard.iter().take(k).any(|y| y.node == x.node);
        if x.node == 0 || !first || log.nodes().iter().any(|n| n.0 == x.node) {
            continue;
        }
        station(
            w,
            shown,
            x.node,
            x.node == log.me(),
            0,
            &NodeSum::default(),
            heard_of(h, x.node),
        );
        shown += 1;
    }
    let _ = w.write_str("]");

    let _ = w.write_str(",\"grid\":[");
    let mut sep = "";
    for (b, name) in BANDS.iter().enumerate() {
        if s.band_used.get(b).copied().unwrap_or(0) == 0 {
            continue;
        }
        let g = s.grid.get(b).copied().unwrap_or_default();
        let d = s.band_dupes.get(b).copied().unwrap_or(0);
        let _ = write!(
            w,
            "{sep}{{\"band\":\"{name}\",\"cw\":{},\"ph\":{},\"dg\":{},\"dupes\":{d}}}",
            g[0], g[1], g[2]
        );
        sep = ",";
    }
    let _ = w.write_str("]");

    let _ = w.write_str(",\"bonus\":[");
    let mut sep = "";
    for c in by_kind.iter().flatten() {
        let (Some(b), Some(name)) = (
            Bonus::from_kind(c.kind, c.count),
            BONUS_NAMES.get(usize::from(c.kind)),
        ) else {
            continue;
        };
        let _ = write!(
            w,
            "{sep}{{\"kind\":{},\"name\":\"{name}\",\"count\":{},\"points\":{}}}",
            c.kind,
            c.count,
            b.points(su.class)
        );
        sep = ",";
    }
    let _ = w.write_str("]");
}

fn station(
    w: &mut Out,
    shown: usize,
    node: u8,
    me: bool,
    have: u32,
    ns: &NodeSum,
    heard: Option<u32>,
) {
    let sep = if shown == 0 { "" } else { "," };
    let _ = write!(w, "{sep}{{\"node\":{node}");
    if me {
        let _ = w.write_str(",\"me\":true");
    }
    let _ = write!(w, ",\"entries\":{have},\"contacts\":{},\"dupes\":{},\"voided\":{},\"points\":{},\"rate10\":{},\"rate60\":{}", ns.contacts, ns.dupes, ns.voided, ns.points, ns.rate[0], ns.rate[1]);
    if let Some(q) = ns.last_qso {
        let _ = write!(w, ",\"last_qso\":{q}");
    }
    if let Some(t) = heard {
        let _ = write!(w, ",\"heard\":{t}");
    }
    let _ = w.write_str("}");
}

/// The slots (band x 3 + mode) a call has live contacts in, from entry
/// `i`, which is its first live one, on.
fn slots<const N: usize>(log: &Log<N>, i: usize, call: &[u8]) -> u64 {
    let mut mask = 0u64;
    for (e, &dead) in log.entries.iter().zip(log.dead.iter()).take(log.n).skip(i) {
        if dead {
            continue;
        }
        let Some(crate::Entry {
            what: What::Contact(c),
            ..
        }) = e
        else {
            continue;
        };
        if c.call.as_bytes() == call {
            if let Some(b) = band_index(c.khz) {
                mask |= 1u64 << (b * 3 + usize::from(c.mode.code()));
            }
        }
    }
    mask
}

/// The live contact at entry `i`, if it is its call's first live one.
fn first_live<const N: usize>(log: &Log<N>, i: usize) -> Option<&[u8]> {
    if log.dead.get(i).copied().unwrap_or(true) {
        return None;
    }
    let Some(crate::Entry {
        what: What::Contact(c),
        ..
    }) = log.entries.get(i)?
    else {
        return None;
    };
    let call = c.call.as_bytes();
    let earlier = log.entries.iter().zip(log.dead.iter()).take(i).any(|(o, &d)| {
        !d && matches!(o, Some(crate::Entry { what: What::Contact(oc), .. }) if oc.call.as_bytes() == call)
    });
    (!earlier).then_some(call)
}

fn worked_item(w: &mut Out, first: bool, call: &[u8], mask: u64) {
    let call = core::str::from_utf8(call).unwrap_or("");
    let _ = write!(w, "{}[\"{call}\"", if first { "" } else { "," });
    for (b, name) in BANDS.iter().enumerate() {
        for (m, key) in MODES.iter().enumerate() {
            if mask & (1u64 << (b * 3 + m)) != 0 {
                let _ = write!(w, ",\"{name} {key}\"");
            }
        }
    }
    let _ = w.write_str("]");
}

/// Write the feed into `out`, the worked calls from entry `from` on (0 for
/// the first page; then each page's `next`). Returns the length, or 0 if
/// the parts above the worked calls (at most [`HEAD_MAX`] bytes) and the
/// list's ends do not fit.
pub fn feed_json<const N: usize>(log: &Log<N>, h: &Header, from: usize, out: &mut [u8]) -> usize {
    // The longest ending: `],"next":4294967295}}`.
    const TAIL_MAX: usize = 22;
    let room = out.len().saturating_sub(TAIL_MAX);
    let Some(body) = out.get_mut(..room) else {
        return 0;
    };
    let mut w = Out {
        b: body,
        n: 0,
        full: false,
    };
    let s = sums_at(log, h.utc);
    head(&mut w, log, h, &s);
    let from = from.min(log.n);
    let _ = write!(w, ",\"worked\":{{\"from\":{from},\"calls\":[");
    if w.full {
        return 0;
    }
    let mut next = None;
    let mut first = true;
    for i in from..log.n {
        let Some(call) = first_live(log, i) else {
            continue;
        };
        let mark = w.n;
        worked_item(&mut w, first, call, slots(log, i, call));
        if w.full {
            w.n = mark;
            w.full = false;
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
        Some(i) => write!(t, "],\"next\":{i}}}}}"),
        None => t.write_str("]}}"),
    };
    if t.full {
        0
    } else {
        t.n
    }
}

/// The modes as the feed names them, by `Mode`.
pub fn mode_key(m: Mode) -> &'static str {
    MODES.get(usize::from(m.code())).copied().unwrap_or("")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_logbook_band_has_a_feed_name_in_frequency_order() {
        // One frequency inside each band of logbook's table, low to high.
        let inside = [
            136, 475, 1_850, 3_600, 5_300, 7_100, 10_120, 14_100, 18_100, 21_100, 24_900, 28_500,
            50_500, 146_000, 223_000, 432_000, 915_000, 1_296_000,
        ];
        for (k, &khz) in inside.iter().enumerate() {
            assert_eq!(band_index(khz), Some(k), "{khz} kHz");
        }
        assert_eq!(band_index(9_000), None);
        assert_eq!(BONUS_NAMES.len(), 19);
        for (k, _) in BONUS_NAMES.iter().enumerate() {
            assert!(Bonus::from_kind(k as u8, 1).is_some());
        }
        assert!(Bonus::from_kind(19, 1).is_none());
        assert_eq!(mode_key(Mode::Phone), "PH");
    }
}
