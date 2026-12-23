//! Contest logging for ShackBox, on top of the `logbook` crate.
//!
//! - [`Rules`]: a contest's exchange (a list of [`Kind`]s), its dupe rule
//!   (once, per band, or per band and kind of mode), points by kind of mode,
//!   and an optional multiplier (one field of the received exchange, counted
//!   once, per band, or per band and mode).
//! - [`ContestLog`]: a fixed-size log that checks each contact as it is
//!   added (dupe, exchange format, points, new multiplier), keeps the score,
//!   and gives the rate over the last 10 or 60 contacts.
//! - [`ContestLog::merge`]: contacts from other stations of a group (Field
//!   Day networked logging) folded in, put in time order, exact repeats
//!   dropped, one dupe list for all. The network itself is not here.
//! - [`fieldday`]: ARRL Field Day classes, power multiplier and bonus points.
//! - [`wfd`]: Winter Field Day classes and the objective multiplier.
//! - [`sweepstakes`]: ARRL November Sweepstakes (serial/precedence/call/
//!   check/section, section multipliers).
//! - [`cqww`]: CQ World Wide DX points by geography and zone/country
//!   multipliers.
//! - [`arrldx`]: ARRL International DX, both the W/VE and the DX side.
//! - [`stateqso`]: the common state-QSO-party format (in-state vs
//!   out-of-state exchange, county/state multipliers).
//! - [`cabrillo`]: Cabrillo 3.0 text, header and QSO lines, into a caller's
//!   buffer.
//!
//! The generic [`ContestLog`] scores a contact from fixed points by kind of
//! mode and at most one multiplier field. Sweepstakes, Winter Field Day and
//! the ARRL DX side a station works both fit that. CQ WW points depend on
//! where each station is (its country and continent), and its multipliers
//! and the W/VE side of ARRL DX need the worked station's DXCC entity, which
//! a call sign alone does not give and ShackBox ships no table for: those
//! modules give the scoring maths and multiplier counting for data the
//! caller supplies, and are documented as such.
//!
//! Whole numbers only (dates YYYYMMDD, times HHMMSS, frequencies in Hz,
//! power in milliwatts). `no_std`, no allocation.
#![cfg_attr(not(test), no_std)]

use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;

pub mod arrldx;
pub mod cabrillo;
pub mod cqww;
pub mod fieldday;
pub mod stateqso;
pub mod sweepstakes;
pub mod wfd;

pub use logbook::{mode_group, Field, ModeGroup};

/// What one field of an exchange holds; used to check what was received.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    /// Signal report: 2 digits (phone, 1-5 then 1-9) or 3 (CW and data).
    Rst,
    /// A contact number, 1 to 99999.
    Serial,
    /// ARRL Field Day class: 1 to 99 transmitters and a letter A to F.
    Class,
    /// ARRL or RAC section, or DX: 2 to 4 letters (not checked against the
    /// section list).
    Section,
    /// Two letters.
    State,
    /// A zone number, 1 to 90.
    Zone,
    /// A four-character Maidenhead square (FN42).
    Grid,
    /// Letters only.
    Name,
    /// Power: digits, or letters such as KW.
    Power,
    /// ARRL Sweepstakes precedence: one letter Q, A, B, U, M or S.
    Precedence,
    /// ARRL Sweepstakes check: exactly two digits (year first licensed).
    Check,
    /// A call sign (3 to 13 of letters, digits and `/`, with at least one
    /// letter and one digit), as the logbook checks it.
    Call,
    /// Winter Field Day class: 1 to 99 transmitters and a letter H, I, O
    /// or M.
    WfdClass,
    /// An ARRL International DX "state or province" the W/VE station sends:
    /// one of the 48 contiguous US states, DC, or a Canadian province or
    /// territory (see [`is_wve_loc`]). Alaska and Hawaii are DXCC entities
    /// in ARRL DX, not state multipliers, so they are not accepted.
    WveLoc,
    /// Anything not empty.
    Any,
}

impl Kind {
    /// Does `t` (one token, upper case) look like this kind?
    pub fn accepts(self, t: &[u8]) -> bool {
        let digits = !t.is_empty() && t.iter().all(u8::is_ascii_digit);
        let letters = !t.is_empty() && t.iter().all(u8::is_ascii_uppercase);
        let num = || {
            t.iter().fold(0u32, |n, d| {
                n.saturating_mul(10).saturating_add(u32::from(d - b'0'))
            })
        };
        match self {
            Kind::Rst => {
                digits
                    && (2..=3).contains(&t.len())
                    && (b'1'..=b'5').contains(&t[0])
                    && t[1..].iter().all(|d| (b'1'..=b'9').contains(d))
            }
            Kind::Serial => digits && t.len() <= 5 && num() >= 1,
            Kind::Class => match t.split_last() {
                Some((l, n)) => {
                    (b'A'..=b'F').contains(l)
                        && (1..=2).contains(&n.len())
                        && n.iter().all(u8::is_ascii_digit)
                        && n[0] != b'0'
                }
                None => false,
            },
            Kind::Section => letters && (2..=4).contains(&t.len()),
            Kind::State => letters && t.len() == 2,
            Kind::Zone => digits && t.len() <= 2 && (1..=90).contains(&num()),
            Kind::Grid => {
                t.len() == 4
                    && (b'A'..=b'R').contains(&t[0])
                    && (b'A'..=b'R').contains(&t[1])
                    && t[2].is_ascii_digit()
                    && t[3].is_ascii_digit()
            }
            Kind::Name => letters,
            Kind::Power => digits || letters,
            Kind::Precedence => t.len() == 1 && b"QABUMS".contains(&t[0]),
            Kind::Check => digits && t.len() == 2,
            Kind::Call => {
                (3..=13).contains(&t.len())
                    && t.iter().all(|b| b.is_ascii_alphanumeric() || *b == b'/')
                    && t.iter().any(u8::is_ascii_digit)
                    && t.iter().any(u8::is_ascii_alphabetic)
            }
            Kind::WfdClass => match t.split_last() {
                Some((l, n)) => {
                    b"HIOM".contains(l)
                        && (1..=2).contains(&n.len())
                        && n.iter().all(u8::is_ascii_digit)
                        && n[0] != b'0'
                }
                None => false,
            },
            Kind::WveLoc => is_wve_loc(t),
            Kind::Any => !t.is_empty(),
        }
    }
}

/// The ARRL International DX "state or province" abbreviations a W/VE
/// station sends: the 48 contiguous US states, DC, and the Canadian
/// provinces and territories. Alaska (KL7) and Hawaii (KH6) are separate
/// DXCC entities in ARRL DX, not state multipliers, so they are left out.
/// `tok` must be upper case.
///
/// The US set is the two-letter postal abbreviations (public facts). The
/// Canadian set (AB BC MB NB NL NS NT NU ON PE QC SK YT) is a plain reading
/// of the ARRL contest multipliers list; ARRL splits Newfoundland (VO1) and
/// Labrador (VO2) by the worked call, which the sent abbreviation does not
/// carry, so that split is not made here (see docs/cloud/contest-more.md).
pub fn is_wve_loc(tok: &[u8]) -> bool {
    const US48_DC: &[&[u8]] = &[
        b"AL", b"AZ", b"AR", b"CA", b"CO", b"CT", b"DE", b"FL", b"GA", b"ID", b"IL", b"IN", b"IA",
        b"KS", b"KY", b"LA", b"ME", b"MD", b"MA", b"MI", b"MN", b"MS", b"MO", b"MT", b"NE", b"NV",
        b"NH", b"NJ", b"NM", b"NY", b"NC", b"ND", b"OH", b"OK", b"OR", b"PA", b"RI", b"SC", b"SD",
        b"TN", b"TX", b"UT", b"VT", b"VA", b"WA", b"WV", b"WI", b"WY", b"DC",
    ];
    const VE: &[&[u8]] = &[
        b"AB", b"BC", b"MB", b"NB", b"NL", b"NS", b"NT", b"NU", b"ON", b"PE", b"QC", b"SK", b"YT",
    ];
    US48_DC.contains(&tok) || VE.contains(&tok)
}

/// Count the distinct non-empty values in `keys` (a multiplier counted once
/// over the whole contest). `O(n^2)`, no allocation.
pub fn count_distinct(keys: &[&[u8]]) -> u32 {
    let mut n = 0;
    for (i, k) in keys.iter().enumerate() {
        if !k.is_empty() && !keys[..i].contains(k) {
            n += 1;
        }
    }
    n
}

/// Count the distinct `(band, key)` pairs in `items` (a multiplier counted
/// once per band), skipping any with an empty key. `O(n^2)`, no allocation.
pub fn count_distinct_per_band(items: &[(&[u8], &[u8])]) -> u32 {
    let mut n = 0;
    for (i, &(band, key)) in items.iter().enumerate() {
        if !key.is_empty() && !items[..i].contains(&(band, key)) {
            n += 1;
        }
    }
    n
}

/// How far apart two contacts with one station must be to both count.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Scope {
    /// Once in the whole contest.
    Once,
    /// Once per band.
    PerBand,
    /// Once per band and kind of mode (CW, phone, data).
    PerBandMode,
}

/// Points for a contact, by kind of mode.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Points {
    pub cw: u8,
    pub phone: u8,
    pub data: u8,
}

impl Points {
    pub fn of(self, g: ModeGroup) -> u8 {
        match g {
            ModeGroup::Cw => self.cw,
            ModeGroup::Phone => self.phone,
            ModeGroup::Data => self.data,
        }
    }
}

/// Most fields an exchange may have.
pub const MAX_FIELDS: usize = 6;

/// A contest's rules.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Rules {
    /// The Cabrillo CONTEST name ("ARRL-FD").
    pub contest: Field<24>,
    exchange: [Kind; MAX_FIELDS],
    fields: u8,
    pub dupe: Scope,
    pub points: Points,
    /// The multiplier: which received field (by index) and how often a new
    /// value counts. `None`: no multipliers, the score is the points.
    pub mult: Option<(u8, Scope)>,
}

impl Rules {
    /// Rules with the received exchange `exchange` (at most [`MAX_FIELDS`]
    /// fields; `None` if longer or if the multiplier field is not in it).
    pub fn new(
        contest: &str,
        exchange: &[Kind],
        dupe: Scope,
        points: Points,
        mult: Option<(u8, Scope)>,
    ) -> Option<Rules> {
        if exchange.len() > MAX_FIELDS
            || mult.is_some_and(|(i, _)| usize::from(i) >= exchange.len())
        {
            return None;
        }
        let mut ex = [Kind::Any; MAX_FIELDS];
        ex[..exchange.len()].copy_from_slice(exchange);
        let mut name = Field::new();
        name.set_upper(contest.as_bytes());
        Some(Rules {
            contest: name,
            exchange: ex,
            fields: exchange.len() as u8,
            dupe,
            points,
            mult,
        })
    }

    /// Build rules from an exchange known at compile time to fit (at most
    /// [`MAX_FIELDS`] fields). For the in-crate contest definitions, so they
    /// need no panic path: a longer slice is clamped rather than refused
    /// (it never is in practice). Prefer [`Rules::new`] for caller input.
    pub(crate) fn fixed(
        contest: &str,
        exchange: &[Kind],
        dupe: Scope,
        points: Points,
        mult: Option<(u8, Scope)>,
    ) -> Rules {
        let n = exchange.len().min(MAX_FIELDS);
        let mut ex = [Kind::Any; MAX_FIELDS];
        ex[..n].copy_from_slice(&exchange[..n]);
        let mut name = Field::new();
        name.set_upper(contest.as_bytes());
        Rules {
            contest: name,
            exchange: ex,
            fields: n as u8,
            dupe,
            points,
            mult,
        }
    }

    /// The fields of the exchange each station receives.
    pub fn exchange(&self) -> &[Kind] {
        &self.exchange[..usize::from(self.fields)]
    }

    /// Is a received exchange (fields separated by spaces) well formed?
    pub fn exchange_ok(&self, rcvd: &[u8]) -> bool {
        let mut n = 0;
        for t in tokens(rcvd) {
            match self.exchange().get(n) {
                Some(k) if k.accepts(t) => n += 1,
                _ => return false,
            }
        }
        n == self.exchange().len()
    }
}

/// The space-separated tokens of an exchange.
pub fn tokens(s: &[u8]) -> impl Iterator<Item = &[u8]> {
    s.split(|b| *b == b' ').filter(|t| !t.is_empty())
}

/// One contest contact.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Entry {
    /// The other station's call.
    pub call: Field<13>,
    /// UTC date YYYYMMDD and time HHMMSS.
    pub date: u32,
    pub time: u32,
    /// Frequency in Hz.
    pub freq_hz: u32,
    /// ADIF band name, from the frequency.
    pub band: Field<5>,
    /// Mode as logged ("CW", "SSB", "FT8", "RTTY" ...).
    pub mode: Field<8>,
    /// Exchange sent and received, fields separated by single spaces.
    pub sent: Field<24>,
    pub rcvd: Field<24>,
    /// Which station of a group logged it (networked logging; 0 alone).
    pub station: u8,
    /// Cabrillo transmitter number.
    pub tx: u8,
}

/// Why a contact was refused (it is not in the log).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Reject {
    BadCall,
    BadDate,
    BadTime,
    NoMode,
    Full,
}

impl Entry {
    /// A contact from its parts (text cleaned to printable ASCII, upper
    /// case); add the exchange with [`Entry::exchange`].
    pub fn new(call: &str, date: u32, time: u32, freq_hz: u32, mode: &str) -> Entry {
        let mut e = Entry {
            date,
            time,
            freq_hz,
            ..Entry::default()
        };
        e.call.set_upper(call.as_bytes());
        e.band.set(logbook::band::name(freq_hz).as_bytes());
        e.mode.set_upper(mode.as_bytes());
        e
    }

    /// Set the exchange sent and received; fields are joined with single
    /// spaces.
    pub fn exchange(mut self, sent: &str, rcvd: &str) -> Entry {
        set_exchange(&mut self.sent, sent.as_bytes());
        set_exchange(&mut self.rcvd, rcvd.as_bytes());
        self
    }

    /// Set which station of a group logged it.
    pub fn station(mut self, station: u8) -> Entry {
        self.station = station;
        self
    }

    /// The contest view of a logbook record.
    pub fn from_qso(q: &logbook::Qso, sent: &str, rcvd: &str) -> Entry {
        let mut e = Entry::new("", q.date, q.time, q.freq_hz, "").exchange(sent, rcvd);
        e.call = q.call;
        e.mode = q.mode;
        if !q.band.is_empty() {
            e.band = q.band;
        }
        e
    }

    pub fn group(&self) -> ModeGroup {
        mode_group(self.mode.as_bytes())
    }

    /// Seconds since 2000-01-01 00:00 UTC.
    pub fn seconds(&self) -> u32 {
        seconds(self.date, self.time)
    }

    /// The same checks as the logbook makes, plus no band means no contact.
    pub fn validate(&self) -> Result<(), Reject> {
        let mut q = logbook::Qso::new();
        q.call = self.call;
        q.date = self.date;
        q.time = self.time;
        q.mode = self.mode;
        match q.validate() {
            Ok(()) => Ok(()),
            Err(logbook::Reject::BadCall) => Err(Reject::BadCall),
            Err(logbook::Reject::BadDate) => Err(Reject::BadDate),
            Err(logbook::Reject::BadTime) => Err(Reject::BadTime),
            Err(logbook::Reject::NoMode) => Err(Reject::NoMode),
            Err(logbook::Reject::Full) => Err(Reject::Full),
        }
    }

    /// Do these two count as the same contact under `scope`?
    pub fn same(&self, other: &Entry, scope: Scope) -> bool {
        self.call == other.call
            && match scope {
                Scope::Once => true,
                Scope::PerBand => self.band == other.band,
                Scope::PerBandMode => self.band == other.band && self.group() == other.group(),
            }
    }
}

fn set_exchange<const N: usize>(f: &mut Field<N>, s: &[u8]) {
    let mut buf = [0u8; N];
    let mut n = 0;
    for t in tokens(s) {
        let need = t.len() + usize::from(n > 0);
        if n + need > N {
            break;
        }
        if n > 0 {
            buf[n] = b' ';
            n += 1;
        }
        buf[n..n + t.len()].copy_from_slice(t);
        n += t.len();
    }
    f.set_upper(&buf[..n]);
}

/// Seconds since 2000-01-01 00:00 UTC of a date YYYYMMDD and time HHMMSS
/// (0 before 2000).
pub fn seconds(date: u32, time: u32) -> u32 {
    let (y, m, d) = (date / 10_000, date / 100 % 100, date % 100);
    if y < 2000 || !(1..=12).contains(&m) || d == 0 {
        return 0;
    }
    // Days from 2000-03-01, counting the year from March (so the leap day
    // is last); 2000-01-01 is 60 days before.
    let (yy, mm) = if m <= 2 { (y - 1, m + 9) } else { (y, m - 3) };
    let era_days = |yy: u32| 365 * yy + yy / 4 - yy / 100 + yy / 400;
    let days = era_days(yy) + (153 * mm + 2) / 5 + d - 1;
    let base = era_days(1999) + (153 * 10 + 2) / 5; // 2000-01-01
    let day_s = (time / 10_000) * 3600 + (time / 100 % 100) * 60 + time % 100;
    days.saturating_sub(base)
        .saturating_mul(86_400)
        .saturating_add(day_s)
}

/// What adding a contact found.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Outcome {
    /// Already worked under the dupe rule: kept, but scores nothing.
    pub dupe: bool,
    /// The received exchange does not fit the rules: kept, scores nothing.
    pub bad_exchange: bool,
    /// Points it scores.
    pub points: u8,
    /// It brings a new multiplier.
    pub new_mult: bool,
}

impl Outcome {
    /// Neither a dupe nor a bad exchange: it is the contact that counts.
    pub fn counts(&self) -> bool {
        !self.dupe && !self.bad_exchange
    }
}

/// What a merge did.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct MergeReport {
    /// Contacts added to the log.
    pub added: u32,
    /// Exact copies of contacts already in the log (same station, time,
    /// call, band, mode, exchange): dropped.
    pub repeated: u32,
    /// Refused as records (bad call, date, time or mode), or no room.
    pub refused: u32,
}

/// A fixed-size contest log.
pub struct ContestLog<const N: usize> {
    rules: Rules,
    items: [Entry; N],
    outcome: [Outcome; N],
    len: usize,
    points: u32,
    mults: u32,
}

impl<const N: usize> ContestLog<N> {
    pub fn new(rules: Rules) -> Self {
        ContestLog {
            rules,
            items: [Entry::default(); N],
            outcome: [Outcome::default(); N],
            len: 0,
            points: 0,
            mults: 0,
        }
    }

    /// Make the same log as `new` in `slot`, in place: `new` builds the
    /// log on the stack first, and 500 contacts are about 60 kB, more than
    /// a small task's whole stack. For a log in a static or in memory a
    /// caller lends.
    pub fn init_in(slot: &mut MaybeUninit<Self>, rules: Rules) -> &mut Self {
        let p = slot.as_mut_ptr();
        // SAFETY: p points at the slot's memory, aligned for Self; every
        // field (each array element one by one) is written exactly once
        // through raw pointers, so the whole value is initialised before
        // assume_init_mut.
        unsafe {
            addr_of_mut!((*p).rules).write(rules);
            let items = addr_of_mut!((*p).items).cast::<Entry>();
            let outcome = addr_of_mut!((*p).outcome).cast::<Outcome>();
            for i in 0..N {
                items.add(i).write(Entry::default());
                outcome.add(i).write(Outcome::default());
            }
            addr_of_mut!((*p).len).write(0);
            addr_of_mut!((*p).points).write(0);
            addr_of_mut!((*p).mults).write(0);
            slot.assume_init_mut()
        }
    }

    /// Start again with new rules (the log is emptied).
    pub fn reset(&mut self, rules: Rules) {
        self.rules = rules;
        self.clear();
    }

    pub fn clear(&mut self) {
        self.len = 0;
        self.points = 0;
        self.mults = 0;
    }

    pub fn rules(&self) -> &Rules {
        &self.rules
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn get(&self, i: usize) -> Option<(&Entry, &Outcome)> {
        Some((
            self.items[..self.len].get(i)?,
            self.outcome[..self.len].get(i)?,
        ))
    }

    pub fn iter(&self) -> impl Iterator<Item = (&Entry, &Outcome)> {
        self.items[..self.len]
            .iter()
            .zip(self.outcome[..self.len].iter())
    }

    /// Would this contact be a dupe (the live check while typing a call)?
    /// Only contacts that counted are checked against: a contact with a bad
    /// exchange may be logged again with the right one.
    pub fn is_dupe(&self, e: &Entry) -> bool {
        self.iter()
            .any(|(x, o)| o.counts() && x.same(e, self.rules.dupe))
    }

    /// Would a contact with this exchange bring a new multiplier?
    pub fn is_new_mult(&self, e: &Entry) -> bool {
        self.mult_of(e)
            .is_some_and(|m| !self.mult_seen(e, m, self.len))
    }

    fn mult_of<'a>(&self, e: &'a Entry) -> Option<&'a [u8]> {
        let (i, _) = self.rules.mult?;
        tokens(e.rcvd.as_bytes()).nth(usize::from(i))
    }

    /// Has a scoring contact among the first `upto` brought `m` already?
    fn mult_seen(&self, e: &Entry, m: &[u8], upto: usize) -> bool {
        let Some((_, scope)) = self.rules.mult else {
            return false;
        };
        self.items[..upto]
            .iter()
            .zip(self.outcome[..upto].iter())
            .any(|(x, o)| {
                o.counts()
                    && self.mult_of(x) == Some(m)
                    && match scope {
                        Scope::Once => true,
                        Scope::PerBand => x.band == e.band,
                        Scope::PerBandMode => x.band == e.band && x.group() == e.group(),
                    }
            })
    }

    /// Work out what the contact at `i` scores given those before it.
    fn judge(&self, i: usize) -> Outcome {
        let e = &self.items[i];
        let dupe = self.items[..i]
            .iter()
            .zip(self.outcome[..i].iter())
            .any(|(x, o)| o.counts() && x.same(e, self.rules.dupe));
        let bad_exchange = !self.rules.exchange_ok(e.rcvd.as_bytes());
        let scores = !dupe && !bad_exchange;
        let points = if scores {
            self.rules.points.of(e.group())
        } else {
            0
        };
        let new_mult = scores && self.mult_of(e).is_some_and(|m| !self.mult_seen(e, m, i));
        Outcome {
            dupe,
            bad_exchange,
            points,
            new_mult,
        }
    }

    /// Log a contact. A dupe or a bad exchange is kept (it happened) but
    /// scores nothing; the outcome says which.
    pub fn add(&mut self, e: Entry) -> Result<Outcome, Reject> {
        e.validate()?;
        if self.len == N {
            return Err(Reject::Full);
        }
        let i = self.len;
        self.items[i] = e;
        self.len += 1;
        let o = self.judge(i);
        self.outcome[i] = o;
        self.points += u32::from(o.points);
        self.mults += u32::from(o.new_mult);
        Ok(o)
    }

    /// Remove contact `i` (a wrong entry); everything after it is judged
    /// again.
    pub fn remove(&mut self, i: usize) -> bool {
        if i >= self.len {
            return false;
        }
        self.items.copy_within(i + 1..self.len, i);
        self.len -= 1;
        self.rejudge();
        true
    }

    fn rejudge(&mut self) {
        self.points = 0;
        self.mults = 0;
        for i in 0..self.len {
            let o = self.judge(i);
            self.outcome[i] = o;
            self.points += u32::from(o.points);
            self.mults += u32::from(o.new_mult);
        }
    }

    /// Fold in contacts logged by other stations of the group. They join
    /// this log's contacts in time order (ties: station, then call); exact
    /// repeats are dropped, so the same batch may arrive twice; then every
    /// contact is judged again with one dupe list and one set of
    /// multipliers for the whole group.
    pub fn merge(&mut self, others: &[Entry]) -> MergeReport {
        let mut r = MergeReport::default();
        for e in others {
            if e.validate().is_err() {
                r.refused += 1;
            } else if self.items[..self.len].contains(e) {
                r.repeated += 1;
            } else if self.len == N {
                r.refused += 1;
            } else {
                self.items[self.len] = *e;
                self.len += 1;
                r.added += 1;
            }
        }
        self.items[..self.len].sort_unstable_by(|a, b| {
            (
                a.seconds(),
                a.station,
                a.call.as_bytes(),
                a.freq_hz,
                a.mode.as_bytes(),
                a.rcvd.as_bytes(),
            )
                .cmp(&(
                    b.seconds(),
                    b.station,
                    b.call.as_bytes(),
                    b.freq_hz,
                    b.mode.as_bytes(),
                    b.rcvd.as_bytes(),
                ))
        });
        self.rejudge();
        r
    }

    /// Points from contacts, before multipliers.
    pub fn qso_points(&self) -> u32 {
        self.points
    }

    /// Multipliers worked (0 when the rules have none).
    pub fn mults(&self) -> u32 {
        self.mults
    }

    /// Contacts that count (not dupes, good exchange).
    pub fn counted(&self) -> u32 {
        self.iter().filter(|(_, o)| o.counts()).count() as u32
    }

    /// The claimed score: points times multipliers, or the points alone if
    /// the rules have no multiplier. (Field Day multiplies by power and adds
    /// bonus points: see [`fieldday::score`].)
    pub fn score(&self) -> u32 {
        if self.rules.mult.is_some() {
            self.points.saturating_mul(self.mults)
        } else {
            self.points
        }
    }

    /// Contacts an hour at the pace of the last `n` contacts: `n` divided by
    /// the time from the `n`th last contact to `now` (seconds since 2000,
    /// see [`seconds`]), at least a minute. Fewer than `n` in the log: all
    /// of them. 0 for an empty log or `n` = 0.
    pub fn rate(&self, n: usize, now: u32) -> u32 {
        let n = n.min(self.len);
        if n == 0 {
            return 0;
        }
        let first = self.items[self.len - n].seconds();
        let span = now.saturating_sub(first).max(60);
        (n as u64 * 3600 / u64::from(span)) as u32
    }
}
