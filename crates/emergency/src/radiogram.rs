//! The ARRL radiogram (NTS message): fields, the check count, precedence
//! and handling, and a plain-text layout for Winlink, packet and the screen.
//!
//! Rules rebuilt in our own words from two public ARRL documents (see
//! docs/PROVENANCE.md): FSD-218 (1/04), the radiogram form and its
//! instructions, and the NTS Methods and Practices Guidelines, chapter 1
//! "The ARRL Message Format" (W3YVQ.v1.04-5/02), cited below as MPG with
//! the section number.
//!
//! The layout [`build`] writes and [`parse`] reads is the usual one for
//! traffic sent as text (our own arrangement of it):
//!
//! ```text
//! NR 1 R HXE W1AW 12 NEWINGTON CT 1830Z JUL 1
//! JOHN EXAMPLE
//! 123 EXAMPLE STREET
//! ANYTOWN CT 06111
//! 555 555 0123
//! BT
//! THANKS FOR MESSAGE X HOPE
//! TO SEE YOU AT HAMFEST
//! X 73
//! BT
//! DIANA
//! AR
//! ```
//!
//! An operator note follows the phone number or the signature on its own
//! line starting `OP NOTE` (MPG 1.2.5, 1.4.2). The station records (MPG
//! 1.5-1.9: received from, sent to) may follow `AR` as `RCVD <station>
//! <when>` and `SENT <station> <when>` lines; they are the handling
//! station's own notes. **Nothing here sends anything.**
//!
//! A wrong check is a warning ([`Warnings`]), never a refusal: MPG 1.1.5
//! says a relay keeps the check it received (adding a correction such as
//! `13/12`) rather than changing it.

use crate::text::{trim, Out, Text, TextError};

pub const STATION_MAX: usize = 12;
pub const PLACE_MAX: usize = 40;
pub const ADDR_LINES: usize = 6;
pub const LINE_MAX: usize = 60;
pub const PHONE_MAX: usize = 20;
pub const ZONE_MAX: usize = 4;
pub const TEXT_MAX: usize = 600;
pub const WHEN_MAX: usize = 24;
/// The largest message number written or read.
pub const NUMBER_MAX: u32 = 999_999;

/// Precedence (MPG 1.1.2; FSD-218 gives the meanings).
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub enum Precedence {
    /// R: most everyday traffic; in a disaster, handled last or not at all.
    #[default]
    Routine,
    /// W: an inquiry about the health and welfare of someone in a disaster
    /// area, or a reply saying all is well; after Emergency and Priority,
    /// before Routine.
    Welfare,
    /// P: important traffic with a time limit, official traffic, and
    /// notices of death or injury from a disaster area.
    Priority,
    /// EMERGENCY (always spelled out): life and death, with no regular
    /// commercial service available. Rare.
    Emergency,
}

impl Precedence {
    /// As written in the preamble.
    pub fn text(self) -> &'static [u8] {
        match self {
            Precedence::Routine => b"R",
            Precedence::Welfare => b"W",
            Precedence::Priority => b"P",
            Precedence::Emergency => b"EMERGENCY",
        }
    }

    /// `R`, `W`, `P`, `EMERGENCY`, or the words ROUTINE, WELFARE,
    /// PRIORITY; any case. EMERGENCY has no letter (MPG 1.1.2).
    pub fn parse(s: &[u8]) -> Option<Precedence> {
        let s = trim(s);
        [
            (Precedence::Routine, b"R" as &[u8], b"ROUTINE" as &[u8]),
            (Precedence::Welfare, b"W", b"WELFARE"),
            (Precedence::Priority, b"P", b"PRIORITY"),
            (Precedence::Emergency, b"EMERGENCY", b"EMERGENCY"),
        ]
        .iter()
        .find(|(_, a, b)| s.eq_ignore_ascii_case(a) || s.eq_ignore_ascii_case(b))
        .map(|(p, _, _)| *p)
    }
}

/// The handling instructions (MPG 1.1.3): which are present and their
/// numbers. Bit `n` of `codes` is HX plus the letter `A + n`.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Handling {
    pub codes: u8,
    /// HXA: collect landline delivery allowed within this many miles;
    /// 0 = no number given, no limit.
    pub a_miles: u16,
    /// HXB: cancel if not delivered within this many hours of filing
    /// (required, 1 or more, with HXB).
    pub b_hours: u16,
    /// HXF: hold delivery until this date (the number as given, required,
    /// 1 or more, with HXF).
    pub f_date: u16,
}

/// One handling instruction.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Hx {
    /// Collect landline delivery authorised (within a number of miles).
    A,
    /// Cancel if not delivered within a number of hours.
    B,
    /// Report date and time of delivery to the originating station.
    C,
    /// Report to the originating station who the message came from and
    /// went to, with dates and times, and how it was delivered.
    D,
    /// Get a reply from the addressee and originate a message back.
    E,
    /// Hold delivery until a given date.
    F,
    /// Delivery by mail or toll call not required; cancel and tell the
    /// originating station if it would cost money.
    G,
}

impl Hx {
    pub const ALL: [Hx; 7] = [Hx::A, Hx::B, Hx::C, Hx::D, Hx::E, Hx::F, Hx::G];

    pub fn letter(self) -> u8 {
        b'A' + self as u8
    }

    fn bit(self) -> u8 {
        1 << (self as u8)
    }
}

impl Handling {
    pub fn has(&self, h: Hx) -> bool {
        self.codes & h.bit() != 0
    }

    pub fn is_empty(&self) -> bool {
        self.codes == 0
    }

    pub fn set(&mut self, h: Hx) {
        self.codes |= h.bit();
    }

    /// Groups such as `HXA50 HXC` or `HXCE` (any case, spaces between
    /// groups); empty text is no instructions. `None` if any group is not
    /// one or a code repeats.
    pub fn parse(s: &[u8]) -> Option<Handling> {
        let mut h = Handling::default();
        for g in groups(s) {
            if !h.add_group(g) {
                return None;
            }
        }
        Some(h)
    }

    /// The numbers are where the codes need them, and only there.
    pub fn valid(&self) -> bool {
        self.codes < 0x80
            && (self.has(Hx::A) || self.a_miles == 0)
            && (self.has(Hx::B) == (self.b_hours > 0))
            && (self.has(Hx::F) == (self.f_date > 0))
    }

    fn number(&self, h: Hx) -> u16 {
        match h {
            Hx::A => self.a_miles,
            Hx::B => self.b_hours,
            Hx::F => self.f_date,
            _ => 0,
        }
    }

    /// Written as MPG 1.1.3 shows: the letters after one `HX` when no code
    /// carries a number (`HXCE`), else each code with its own `HX` and the
    /// number attached (`HXA50 HXC`).
    pub fn write(&self, o: &mut Out) {
        let any_number = Hx::ALL.iter().any(|&h| self.has(h) && self.number(h) > 0);
        let mut first = true;
        for h in Hx::ALL {
            if !self.has(h) {
                continue;
            }
            if any_number || first {
                if !first {
                    o.bytes(b" ");
                }
                o.bytes(b"HX");
            }
            o.bytes(&[h.letter()]);
            if self.number(h) > 0 {
                o.number(u32::from(self.number(h)), 1);
            }
            first = false;
        }
    }

    /// Add one `HX...` group (any case): letters A..G, each once in all,
    /// with a number after the last letter where that code takes one.
    /// False (and nothing changed) if the group is not one.
    pub fn add_group(&mut self, g: &[u8]) -> bool {
        let mut next = *self;
        let Some(rest) = g
            .get(..2)
            .filter(|p| p.eq_ignore_ascii_case(b"HX"))
            .and(g.get(2..))
        else {
            return false;
        };
        let letters = rest.iter().take_while(|b| b.is_ascii_alphabetic()).count();
        let (ls, ds) = rest.split_at(letters);
        if ls.is_empty() {
            return false;
        }
        let mut last = Hx::A;
        for &l in ls {
            let Some(h) = Hx::ALL
                .iter()
                .copied()
                .find(|h| h.letter() == l.to_ascii_uppercase())
            else {
                return false;
            };
            if next.has(h) {
                return false;
            }
            next.set(h);
            last = h;
        }
        if !ds.is_empty() {
            let Some(n) = number_of(ds)
                .and_then(|n| u16::try_from(n).ok())
                .filter(|&n| n > 0)
            else {
                return false;
            };
            match last {
                Hx::A => next.a_miles = n,
                Hx::B => next.b_hours = n,
                Hx::F => next.f_date = n,
                _ => return false,
            }
        }
        if !next.valid() {
            return false;
        }
        *self = next;
        true
    }
}

/// The check (MPG 1.1.5): the number of groups in the text, `ARL` before
/// it when the text holds an ARRL numbered radiogram, and a correction
/// added by a relay that counted differently.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Check {
    pub arl: bool,
    pub count: u16,
    /// A relay's correction: written `count/corrected`.
    pub corrected: Option<u16>,
}

impl Check {
    /// The count that should match the text: the correction if any.
    pub fn effective(&self) -> u16 {
        self.corrected.unwrap_or(self.count)
    }

    /// The check a text should carry.
    pub fn of(text: &[u8]) -> Check {
        Check {
            arl: has_arl(text),
            count: count_groups(text),
            corrected: None,
        }
    }

    pub fn write(&self, o: &mut Out) {
        if self.arl {
            o.bytes(b"ARL ");
        }
        o.number(u32::from(self.count), 1);
        if let Some(c) = self.corrected {
            o.bytes(b"/");
            o.number(u32::from(c), 1);
        }
    }

    /// `12`, `13/12`, with or without a leading `ARL` (any case, one or
    /// more spaces).
    pub fn parse(s: &[u8]) -> Option<Check> {
        let mut words = s.split(|&b| b == b' ').filter(|w| !w.is_empty());
        let mut w = words.next()?;
        let arl = w.eq_ignore_ascii_case(b"ARL");
        if arl {
            w = words.next()?;
        }
        if words.next().is_some() {
            return None;
        }
        Check::number(w).map(|(count, corrected)| Check {
            arl,
            count,
            corrected,
        })
    }

    fn number(w: &[u8]) -> Option<(u16, Option<u16>)> {
        let mut parts = w.split(|&b| b == b'/');
        let a = parts
            .next()
            .and_then(number_of)
            .and_then(|n| u16::try_from(n).ok())?;
        let b = match parts.next() {
            Some(p) => Some(number_of(p).and_then(|n| u16::try_from(n).ok())?),
            None => None,
        };
        if parts.next().is_some() {
            return None;
        }
        Some((a, b))
    }
}

/// The number of groups in a radiogram text (MPG 1.1.5 and 1.3.4): every
/// run of characters with spaces (or line breaks) on both sides is one
/// group, whatever it holds: a word, figures, a mixed group such as
/// `34TH/CMD` or `145R67`, `X`, `QUERY`, `ARL` and each word of a
/// spelled-out ARL number, and a `/` standing alone.
pub fn count_groups(text: &[u8]) -> u16 {
    let n = groups(text).count();
    u16::try_from(n).unwrap_or(u16::MAX)
}

/// Does the text hold an ARRL numbered radiogram (a group `ARL`, MPG
/// 1.3.3)? Then the check carries `ARL` too (MPG 1.1.5).
pub fn has_arl(text: &[u8]) -> bool {
    groups(text).any(|g| g.eq_ignore_ascii_case(b"ARL"))
}

/// The groups of a text.
pub fn groups(text: &[u8]) -> impl Iterator<Item = &[u8]> {
    text.split(|b| b.is_ascii_whitespace())
        .filter(|g| !g.is_empty())
}

fn number_of(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 9 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0u32, |n, &b| n * 10 + u32::from(b - b'0')))
}

/// The station records after `AR` (MPG 1.5, 1.6): a station and when.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Record {
    pub station: Text<STATION_MAX>,
    /// Free text, for example `DEC 20 1900Z`.
    pub when: Text<WHEN_MAX>,
}

impl Record {
    pub const EMPTY: Record = Record {
        station: Text::new(),
        when: Text::new(),
    };

    pub fn is_empty(&self) -> bool {
        self.station.is_empty() && self.when.is_empty()
    }
}

/// Up to [`ADDR_LINES`] lines; equal when the lines in use are.
#[derive(Clone, Copy, Debug)]
pub struct Lines {
    pub lines: [Text<LINE_MAX>; ADDR_LINES],
    /// Lines in use.
    pub n: u8,
}

impl Lines {
    pub const EMPTY: Lines = Lines {
        lines: [Text::new(); ADDR_LINES],
        n: 0,
    };

    pub fn as_slice(&self) -> &[Text<LINE_MAX>] {
        self.lines.get(..usize::from(self.n)).unwrap_or(&[])
    }

    /// Add a line; false if full or the text is refused.
    pub fn push(&mut self, line: &[u8]) -> bool {
        let Some(slot) = self.lines.get_mut(usize::from(self.n)) else {
            return false;
        };
        if slot.try_set(line).is_err() {
            return false;
        }
        self.n += 1;
        true
    }

    /// Keep the first `n` lines.
    pub fn truncate(&mut self, n: u8) {
        self.n = self.n.min(n);
    }
}

impl PartialEq for Lines {
    fn eq(&self, other: &Self) -> bool {
        self.as_slice() == other.as_slice()
    }
}

impl Eq for Lines {}

/// A radiogram.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Radiogram {
    /// A service message about another message (`SVC` before the number,
    /// MPG 1.1.1).
    pub service: bool,
    /// Message number, 1..=[`NUMBER_MAX`], digits only (MPG 1.1.1).
    pub number: u32,
    /// `TEST` before the precedence: an exercise (MPG 1.1.2).
    pub test: bool,
    pub precedence: Precedence,
    pub handling: Handling,
    /// Station of origin: the first amateur to handle it (MPG 1.1.4).
    pub station: Text<STATION_MAX>,
    pub check: Check,
    /// Place of origin: city and state of the person who signs it, letters
    /// digits and spaces only (MPG 1.1.6).
    pub place: Text<PLACE_MAX>,
    /// Time filed, HHMM 24 hour (optional, MPG 1.1.7).
    pub time: Option<u16>,
    /// Its zone: `Z` (UTC), `L` (local) or letters such as `EDT`; empty is
    /// read as UTC (MPG 1.1.7).
    pub zone: Text<ZONE_MAX>,
    /// Month 1..=12 and day 1..=31 (MPG 1.1.8, 1.1.9), written `JUL 1`.
    pub month: u8,
    pub day: u8,
    /// Address lines (MPG 1.2): at least one.
    pub address: Lines,
    /// Telephone: digit groups and spaces only (MPG 1.2.4).
    pub phone: Text<PHONE_MAX>,
    /// Operator note after the address (MPG 1.2.5), without `OP NOTE`.
    pub address_note: Text<LINE_MAX>,
    /// The text: groups separated by spaces.
    pub text: Text<TEXT_MAX>,
    /// Signature, one line (MPG 1.4.1).
    pub signature: Text<LINE_MAX>,
    /// Operator note after the signature (MPG 1.4.2), without `OP NOTE`.
    pub signature_note: Text<LINE_MAX>,
    pub received: Record,
    pub sent: Record,
}

impl Default for Radiogram {
    fn default() -> Self {
        Self::EMPTY
    }
}

/// A field that is wrong (refused by [`Radiogram::validate`] and
/// [`build`]).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Field {
    Number,
    Handling,
    Station,
    Place,
    Time,
    Date,
    Address,
    Phone,
    AddressNote,
    Text,
    Signature,
    SignatureNote,
    Records,
}

/// Soft problems: the message can still be sent or relayed (bits).
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Warnings(pub u16);

impl Warnings {
    /// The check does not match the number of groups in the text.
    pub const CHECK_MISMATCH: u16 = 1 << 0;
    /// The text holds `ARL` but the check has no `ARL`.
    pub const ARL_MISSING: u16 = 1 << 1;
    /// The check has `ARL` but the text holds no `ARL` group.
    pub const ARL_EXTRA: u16 = 1 << 2;
    /// The text ends with `X`, which may never be its last group (MPG
    /// 1.3.1).
    pub const ENDS_WITH_X: u16 = 1 << 3;
    /// The text holds a character a radiogram does not carry (anything but
    /// letters, figures and `/`: periods, hyphens and other punctuation are
    /// spelled out, MPG 1.3.1).
    pub const TEXT_CHARS: u16 = 1 << 4;
    /// More than 25 groups (the usual limit, MPG 1.3).
    pub const LONG_TEXT: u16 = 1 << 5;
    /// `TEST` precedence but the text says neither `TEST` nor `EXERCISE`
    /// (MPG 1.1.2 asks for one in the text).
    pub const TEST_NOT_IN_TEXT: u16 = 1 << 6;
    /// Read with no `AR` after the signature.
    pub const NO_AR: u16 = 1 << 7;

    pub fn has(self, w: u16) -> bool {
        self.0 & w != 0
    }
}

const MONTHS: [&[u8; 3]; 12] = [
    b"JAN", b"FEB", b"MAR", b"APR", b"MAY", b"JUN", b"JUL", b"AUG", b"SEP", b"OCT", b"NOV", b"DEC",
];

fn days_in(month: u8) -> u8 {
    match month {
        2 => 29,
        4 | 6 | 9 | 11 => 30,
        1..=12 => 31,
        _ => 0,
    }
}

fn is_station(s: &[u8]) -> bool {
    !s.is_empty()
        && s.iter().all(|b| b.is_ascii_alphanumeric() || *b == b'/')
        && s.iter().any(u8::is_ascii_digit)
        && s.iter().any(u8::is_ascii_alphabetic)
}

fn is_phone(s: &[u8]) -> bool {
    s.iter().any(u8::is_ascii_digit) && s.iter().all(|b| b.is_ascii_digit() || *b == b' ')
}

fn starts_op_note(s: &[u8]) -> bool {
    let t = trim(s);
    t.get(..7)
        .is_some_and(|p| p.eq_ignore_ascii_case(b"OP NOTE"))
        && t.get(7).is_none_or(|&b| b == b' ')
}

/// A line that ends a block or starts a record: it may not be an address
/// line or a signature.
fn is_marker(s: &[u8]) -> bool {
    let t = trim(s);
    t.eq_ignore_ascii_case(b"BT")
        || t.eq_ignore_ascii_case(b"AR")
        || starts_op_note(t)
        || record_kind(t).is_some()
}

fn record_kind(s: &[u8]) -> Option<bool> {
    let first = s.split(|&b| b == b' ').next()?;
    if first.eq_ignore_ascii_case(b"RCVD") {
        Some(true)
    } else if first.eq_ignore_ascii_case(b"SENT") {
        Some(false)
    } else {
        None
    }
}

fn valid_hhmm(t: u16) -> bool {
    t < 2400 && t % 100 < 60
}

/// Writing choices.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct BuildOpts {
    /// Text groups a line: 5 or 10 (MPG 1.3).
    pub groups_per_line: u8,
    /// CR LF line ends (true) or LF.
    pub crlf: bool,
    /// Write `NR` before the number (true), or the number alone.
    pub nr: bool,
}

impl Default for BuildOpts {
    fn default() -> Self {
        BuildOpts {
            groups_per_line: 5,
            crlf: true,
            nr: true,
        }
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum BuildError {
    Field(Field),
    /// `groups_per_line` not 5 or 10.
    Opts,
    NoRoom,
}

impl Radiogram {
    pub const EMPTY: Radiogram = Radiogram {
        service: false,
        number: 0,
        test: false,
        precedence: Precedence::Routine,
        handling: Handling {
            codes: 0,
            a_miles: 0,
            b_hours: 0,
            f_date: 0,
        },
        station: Text::new(),
        check: Check {
            arl: false,
            count: 0,
            corrected: None,
        },
        place: Text::new(),
        time: None,
        zone: Text::new(),
        month: 0,
        day: 0,
        address: Lines::EMPTY,
        phone: Text::new(),
        address_note: Text::new(),
        text: Text::new(),
        signature: Text::new(),
        signature_note: Text::new(),
        received: Record::EMPTY,
        sent: Record::EMPTY,
    };

    /// Add an address line; false if there are already [`ADDR_LINES`] or
    /// the text is refused.
    pub fn push_address(&mut self, line: &[u8]) -> bool {
        self.address.push(line)
    }

    /// Set the text (groups separated by single spaces; line breaks and
    /// runs of spaces become one space) and, if `set_check`, the check to
    /// match it, as the originating station does.
    pub fn set_text(&mut self, text: &[u8], set_check: bool) -> Result<(), TextError> {
        let mut buf = [0u8; TEXT_MAX];
        let mut o = Out::new(&mut buf);
        for (i, g) in groups(text).enumerate() {
            if i > 0 {
                o.bytes(b" ");
            }
            o.bytes(g);
        }
        let n = o.done().ok_or(TextError::TooLong)?;
        self.text.try_set(buf.get(..n).unwrap_or(&[]))?;
        if set_check {
            self.check = Check::of(self.text.as_bytes());
        }
        Ok(())
    }

    /// The first field that cannot be written so it reads back the same.
    pub fn validate(&self) -> Result<(), Field> {
        if !(1..=NUMBER_MAX).contains(&self.number) {
            return Err(Field::Number);
        }
        if !self.handling.valid() {
            return Err(Field::Handling);
        }
        if !is_station(self.station.as_bytes()) {
            return Err(Field::Station);
        }
        let place = self.place.as_bytes();
        if trim(place).is_empty()
            || trim(place).len() != place.len()
            || !place
                .iter()
                .all(|b| b.is_ascii_alphanumeric() || *b == b' ')
            || groups(place)
                .last()
                .is_some_and(|g| place_tail(g).is_some())
        {
            return Err(Field::Place);
        }
        if let Some(t) = self.time {
            if !valid_hhmm(t) || !self.zone.as_bytes().iter().all(u8::is_ascii_uppercase) {
                return Err(Field::Time);
            }
        } else if !self.zone.is_empty() {
            return Err(Field::Time);
        }
        if !(1..=12).contains(&self.month) || self.day == 0 || self.day > days_in(self.month) {
            return Err(Field::Date);
        }
        let lines = self.address.as_slice();
        if lines.is_empty() || usize::from(self.address.n) > ADDR_LINES {
            return Err(Field::Address);
        }
        for l in lines {
            let b = l.as_bytes();
            if trim(b).is_empty() || trim(b).len() != b.len() || is_marker(b) || is_phone(b) {
                return Err(Field::Address);
            }
        }
        let ph = self.phone.as_bytes();
        if !ph.is_empty() && (!is_phone(ph) || trim(ph).len() != ph.len()) {
            return Err(Field::Phone);
        }
        if !one_line(self.address_note.as_bytes()) {
            return Err(Field::AddressNote);
        }
        // Groups with one space between, none of them BT (which would
        // end the text when read back).
        let t = self.text.as_bytes();
        if groups(t).next().is_none()
            || trim(t).len() != t.len()
            || t.windows(2).any(|w| w == b"  ")
            || groups(t).any(|g| g.eq_ignore_ascii_case(b"BT"))
        {
            return Err(Field::Text);
        }
        let s = self.signature.as_bytes();
        if trim(s).is_empty() || trim(s).len() != s.len() || is_marker(s) {
            return Err(Field::Signature);
        }
        if !one_line(self.signature_note.as_bytes()) {
            return Err(Field::SignatureNote);
        }
        for r in [&self.received, &self.sent] {
            if !r.is_empty() && (!is_station(r.station.as_bytes()) || !one_line(r.when.as_bytes()))
            {
                return Err(Field::Records);
            }
        }
        Ok(())
    }

    /// The soft problems (see [`Warnings`]).
    pub fn warnings(&self) -> Warnings {
        let t = self.text.as_bytes();
        let mut w = 0u16;
        let counted = Check::of(t);
        if counted.count != self.check.effective() {
            w |= Warnings::CHECK_MISMATCH;
        }
        if counted.arl && !self.check.arl {
            w |= Warnings::ARL_MISSING;
        }
        if !counted.arl && self.check.arl {
            w |= Warnings::ARL_EXTRA;
        }
        if groups(t)
            .last()
            .is_some_and(|g| g.eq_ignore_ascii_case(b"X"))
        {
            w |= Warnings::ENDS_WITH_X;
        }
        if !t
            .iter()
            .all(|b| b.is_ascii_uppercase() || b.is_ascii_digit() || *b == b'/' || *b == b' ')
        {
            w |= Warnings::TEXT_CHARS;
        }
        if counted.count > 25 {
            w |= Warnings::LONG_TEXT;
        }
        if self.test
            && !groups(t)
                .any(|g| g.eq_ignore_ascii_case(b"TEST") || g.eq_ignore_ascii_case(b"EXERCISE"))
        {
            w |= Warnings::TEST_NOT_IN_TEXT;
        }
        Warnings(w)
    }
}

/// An optional note or record text: empty, or one trimmed line that does
/// not read as a marker.
fn one_line(s: &[u8]) -> bool {
    s.is_empty() || (trim(s).len() == s.len() && !is_marker(s))
}

/// The preamble line.
fn write_preamble(r: &Radiogram, nr: bool, o: &mut Out) {
    if r.service {
        o.bytes(b"SVC ");
    }
    if nr {
        o.bytes(b"NR ");
    }
    o.number(r.number, 1);
    o.bytes(b" ");
    if r.test {
        o.bytes(b"TEST ");
    }
    o.bytes(r.precedence.text());
    if !r.handling.is_empty() {
        o.bytes(b" ");
        r.handling.write(o);
    }
    o.bytes(b" ");
    o.bytes(r.station.as_bytes());
    o.bytes(b" ");
    r.check.write(o);
    o.bytes(b" ");
    o.bytes(r.place.as_bytes());
    if let Some(t) = r.time {
        o.bytes(b" ");
        o.number(u32::from(t), 4);
        o.bytes(r.zone.as_bytes());
    }
    o.bytes(b" ");
    write_date(r.month, r.day, o);
}

/// Write `r` in the layout (see the module comment). Checks the fields
/// first; the check is written as it is (see [`Radiogram::warnings`]).
pub fn build(r: &Radiogram, opts: BuildOpts, out: &mut [u8]) -> Result<usize, BuildError> {
    r.validate().map_err(BuildError::Field)?;
    if opts.groups_per_line != 5 && opts.groups_per_line != 10 {
        return Err(BuildError::Opts);
    }
    let nl: &[u8] = if opts.crlf { b"\r\n" } else { b"\n" };
    let mut o = Out::new(out);
    write_preamble(r, opts.nr, &mut o);
    o.bytes(nl);
    for l in r.address.as_slice() {
        o.bytes(l.as_bytes());
        o.bytes(nl);
    }
    if !r.phone.is_empty() {
        o.bytes(r.phone.as_bytes());
        o.bytes(nl);
    }
    let note = |o: &mut Out, n: &Text<LINE_MAX>| {
        if !n.is_empty() {
            o.bytes(b"OP NOTE ");
            o.bytes(n.as_bytes());
            o.bytes(nl);
        }
    };
    note(&mut o, &r.address_note);
    o.bytes(b"BT");
    o.bytes(nl);
    for (i, g) in groups(r.text.as_bytes()).enumerate() {
        if i > 0 {
            if i % usize::from(opts.groups_per_line) == 0 {
                o.bytes(nl);
            } else {
                o.bytes(b" ");
            }
        }
        o.bytes(g);
    }
    o.bytes(nl);
    o.bytes(b"BT");
    o.bytes(nl);
    o.bytes(r.signature.as_bytes());
    o.bytes(nl);
    note(&mut o, &r.signature_note);
    o.bytes(b"AR");
    o.bytes(nl);
    for (word, rec) in [(b"RCVD ", &r.received), (b"SENT ", &r.sent)] {
        if !rec.is_empty() {
            o.bytes(word);
            o.bytes(rec.station.as_bytes());
            if !rec.when.is_empty() {
                o.bytes(b" ");
                o.bytes(rec.when.as_bytes());
            }
            o.bytes(nl);
        }
    }
    o.done().ok_or(BuildError::NoRoom)
}

/// The screen view: the layout with every line wrapped to `width` (20..=
/// 120) characters, continuation lines indented two spaces, LF line ends.
pub fn view(r: &Radiogram, width: u8, out: &mut [u8]) -> Result<usize, BuildError> {
    if !(20..=120).contains(&width) {
        return Err(BuildError::Opts);
    }
    let mut tmp = [0u8; 2048];
    let n = build(
        r,
        BuildOpts {
            groups_per_line: 5,
            crlf: false,
            nr: true,
        },
        &mut tmp,
    )?;
    crate::wrap::wrap(
        tmp.get(..n).unwrap_or(&[]),
        usize::from(width),
        2,
        b"\n",
        out,
    )
    .ok_or(BuildError::NoRoom)
}

/// Why [`parse`] refused, with the 1-based input line.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct ParseError {
    pub line: u32,
    pub kind: ParseErrorKind,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ParseErrorKind {
    /// No preamble line.
    NoPreamble,
    /// The preamble's part that cannot be read.
    Preamble(Field),
    /// The precedence (or `TEST` with nothing after it).
    Precedence,
    /// The check.
    Check,
    /// The text ended before `BT` after the address, the text or the
    /// signature.
    Missing(Field),
    /// A line in a place where none can be (a second signature line, an
    /// address line after the phone, a line after `AR` that is not a
    /// record, a seventh address line).
    Unexpected,
    /// Too long for its field, or not printable ASCII.
    Value(TextError),
    /// Read, but a field is not valid.
    Field(Field),
}

fn perr(line: u32, kind: ParseErrorKind) -> ParseError {
    ParseError { line, kind }
}

/// The time filed, as one group: `1830Z`, `2215EDT`, `0215`: time and
/// zone (letters, up to four).
pub fn time_token(g: &[u8]) -> Option<(u16, &[u8])> {
    let (d, z) = g.split_at_checked(4)?;
    let t = u16::try_from(number_of(d)?).ok()?;
    (valid_hhmm(t) && z.len() <= ZONE_MAX && z.iter().all(u8::is_ascii_alphabetic))
        .then_some((t, z))
}

/// A place's last group must not read as a time (or the time would be
/// taken for part of the place).
fn place_tail(g: &[u8]) -> Option<(u16, &[u8])> {
    time_token(g)
}

/// A date as `DEC 20` (any case): month and day.
pub fn parse_date(s: &[u8]) -> Option<(u8, u8)> {
    let mut gs = groups(s);
    let (m, d) = (gs.next()?, gs.next()?);
    if gs.next().is_some() || d.first() == Some(&b'0') {
        return None;
    }
    let m = month_of(m)?;
    let d = number_of(d).and_then(|d| u8::try_from(d).ok())?;
    (d >= 1 && d <= days_in(m)).then_some((m, d))
}

/// The date as written, `DEC 20` (nothing for an invalid month).
pub fn write_date(month: u8, day: u8, o: &mut Out) {
    if let Some(m) = MONTHS.get(usize::from(month).wrapping_sub(1)) {
        o.bytes(&m[..]);
        o.bytes(b" ");
        o.number(u32::from(day), 1);
    }
}

fn month_of(g: &[u8]) -> Option<u8> {
    MONTHS
        .iter()
        .position(|m| g.eq_ignore_ascii_case(&m[..]))
        .and_then(|i| u8::try_from(i + 1).ok())
}

fn parse_preamble(line: &[u8], n: u32, r: &mut Radiogram) -> Result<(), ParseError> {
    let toks: [&[u8]; 64] = {
        let mut a: [&[u8]; 64] = [&[]; 64];
        for (slot, g) in a.iter_mut().zip(groups(line)) {
            *slot = g;
        }
        a
    };
    let count = groups(line).count();
    if count > toks.len() {
        return Err(perr(n, ParseErrorKind::Preamble(Field::Place)));
    }
    let toks = toks.get(..count).unwrap_or(&[]);
    let pe = |f| perr(n, ParseErrorKind::Preamble(f));
    let mut i = 0usize;
    let tok = |i: usize| toks.get(i).copied().unwrap_or(b"");
    if tok(i).eq_ignore_ascii_case(b"SVC") {
        r.service = true;
        i += 1;
    }
    if tok(i).eq_ignore_ascii_case(b"NR") {
        i += 1;
    }
    let num = tok(i);
    r.number = number_of(num)
        .filter(|&v| (1..=NUMBER_MAX).contains(&v) && num.first() != Some(&b'0'))
        .ok_or(pe(Field::Number))?;
    i += 1;
    if tok(i).eq_ignore_ascii_case(b"TEST") {
        r.test = true;
        i += 1;
    }
    r.precedence = Precedence::parse(tok(i)).ok_or(perr(n, ParseErrorKind::Precedence))?;
    i += 1;
    // HX groups; a group that starts HX but is not one may be the station
    // (HX is also a call sign prefix).
    while r.handling.add_group(tok(i)) {
        i += 1;
    }
    if !r.handling.valid() {
        return Err(pe(Field::Handling));
    }
    let st = tok(i);
    if !is_station(st) {
        return Err(pe(Field::Station));
    }
    set_upper(&mut r.station, st).map_err(|_| pe(Field::Station))?;
    i += 1;
    let mut arl = false;
    if tok(i).eq_ignore_ascii_case(b"ARL") {
        arl = true;
        i += 1;
    }
    let (count, corrected) = Check::number(tok(i)).ok_or(perr(n, ParseErrorKind::Check))?;
    r.check = Check {
        arl,
        count,
        corrected,
    };
    i += 1;
    // From the end: day, month, then perhaps the time filed.
    let rest = toks.get(i..).unwrap_or(&[]);
    let [place @ .., mon, day] = rest else {
        return Err(pe(Field::Date));
    };
    r.month = month_of(mon).ok_or(pe(Field::Date))?;
    r.day = number_of(day)
        .and_then(|d| u8::try_from(d).ok())
        .filter(|&d| d >= 1 && d <= days_in(r.month) && day.first() != Some(&b'0'))
        .ok_or(pe(Field::Date))?;
    let place = match place {
        [p @ .., t] if time_token(t).is_some() && !p.is_empty() => {
            if let Some((hhmm, zone)) = time_token(t) {
                r.time = Some(hhmm);
                set_upper(&mut r.zone, zone).map_err(|_| pe(Field::Time))?;
            }
            p
        }
        p => p,
    };
    if place.is_empty() || place.last().is_some_and(|g| place_tail(g).is_some()) {
        return Err(pe(Field::Place));
    }
    let mut buf = [0u8; PLACE_MAX];
    let mut o = Out::new(&mut buf);
    for (k, g) in place.iter().enumerate() {
        if k > 0 {
            o.bytes(b" ");
        }
        o.bytes(g);
    }
    let len = o.done().ok_or(pe(Field::Place))?;
    r.place
        .try_set(buf.get(..len).unwrap_or(&[]))
        .map_err(|_| pe(Field::Place))?;
    Ok(())
}

/// Set `t` to `s` in capitals.
fn set_upper<const N: usize>(t: &mut Text<N>, s: &[u8]) -> Result<(), TextError> {
    let mut b = [0u8; N];
    let d = b.get_mut(..s.len()).ok_or(TextError::TooLong)?;
    for (d, c) in d.iter_mut().zip(s) {
        *d = c.to_ascii_uppercase();
    }
    t.try_set(b.get(..s.len()).unwrap_or(&[]))
}

/// Read a radiogram from `src` (CR LF or LF). The preamble is the first
/// line starting `NR` or `SVC` (any case), or failing that the first line
/// that is not blank, so a Winlink or BBS header before it is skipped.
/// Blank lines are ignored. Lines after the records are ignored. `r` is
/// overwritten only when everything reads and checks; the soft problems
/// come back as [`Warnings`].
pub fn parse(src: &[u8], r: &mut Radiogram) -> Result<Warnings, ParseError> {
    let mut g = Radiogram::EMPTY;
    let all = || {
        src.split(|&b| b == b'\n')
            .map(|l| trim(l.strip_suffix(b"\r").unwrap_or(l)))
            .zip(1u32..)
    };
    let starts = |l: &[u8], w: &[u8]| {
        l.get(..w.len()).is_some_and(|p| p.eq_ignore_ascii_case(w))
            && l.get(w.len()).is_some_and(|&b| b == b' ')
    };
    let start = all()
        .find(|(l, _)| starts(l, b"NR") || starts(l, b"SVC"))
        .or_else(|| all().find(|(l, _)| !l.is_empty()))
        .map(|(_, n)| n)
        .ok_or(perr(0, ParseErrorKind::NoPreamble))?;
    let mut lines = all()
        .skip_while(|(_, n)| *n < start)
        .filter(|(l, _)| !l.is_empty());
    let (pre, pn) = lines.next().ok_or(perr(0, ParseErrorKind::NoPreamble))?;
    parse_preamble(pre, pn, &mut g)?;
    let val = |n: u32| move |e| perr(n, ParseErrorKind::Value(e));

    // Address block, up to BT.
    let mut last = pn;
    let mut block: [(&[u8], u32); ADDR_LINES + 2] = [(&[], 0); ADDR_LINES + 2];
    let mut nb = 0usize;
    let mut closed = false;
    for (l, n) in lines.by_ref() {
        last = n;
        if l.eq_ignore_ascii_case(b"BT") {
            closed = true;
            break;
        }
        let Some(slot) = block.get_mut(nb) else {
            return Err(perr(n, ParseErrorKind::Unexpected));
        };
        *slot = (l, n);
        nb += 1;
    }
    if !closed {
        return Err(perr(last, ParseErrorKind::Missing(Field::Address)));
    }
    let mut addr = block.get(..nb).unwrap_or(&[]);
    if let [rest @ .., (l, n)] = addr {
        if starts_op_note(l) {
            g.address_note
                .try_set(trim(l.get(7..).unwrap_or(&[])))
                .map_err(val(*n))?;
            addr = rest;
        }
    }
    if let [rest @ .., (l, n)] = addr {
        if is_phone(l) && !rest.is_empty() {
            g.phone.try_set(l).map_err(val(*n))?;
            addr = rest;
        }
    }
    for (l, n) in addr {
        if is_marker(l) || is_phone(l) {
            return Err(perr(*n, ParseErrorKind::Unexpected));
        }
        if !g.push_address(l) {
            let e = if l.len() > LINE_MAX {
                ParseErrorKind::Value(TextError::TooLong)
            } else if g.address.as_slice().len() >= ADDR_LINES {
                ParseErrorKind::Unexpected
            } else {
                ParseErrorKind::Value(TextError::NotPrintable)
            };
            return Err(perr(*n, e));
        }
    }

    // Text, up to BT.
    let mut buf = [0u8; TEXT_MAX];
    let mut o = Out::new(&mut buf);
    let mut first = true;
    let mut closed = false;
    let mut text_line = last;
    for (l, n) in lines.by_ref() {
        last = n;
        if l.eq_ignore_ascii_case(b"BT") {
            closed = true;
            break;
        }
        for gr in groups(l) {
            if !first {
                o.bytes(b" ");
            }
            o.bytes(gr);
            first = false;
        }
        text_line = n;
    }
    if !closed {
        return Err(perr(last, ParseErrorKind::Missing(Field::Text)));
    }
    let len = o
        .done()
        .ok_or(perr(text_line, ParseErrorKind::Value(TextError::TooLong)))?;
    g.text
        .try_set(buf.get(..len).unwrap_or(&[]))
        .map_err(val(text_line))?;

    // Signature, its note, AR, records.
    let mut warn = 0u16;
    let mut state = 0u8; // 0 signature next, 1 note or AR next, 2 after AR
    for (l, n) in lines.by_ref() {
        last = n;
        match state {
            0 => {
                if is_marker(l) {
                    return Err(perr(n, ParseErrorKind::Missing(Field::Signature)));
                }
                g.signature.try_set(l).map_err(val(n))?;
                state = 1;
            }
            1 if l.eq_ignore_ascii_case(b"AR") => state = 2,
            1 if starts_op_note(l) && g.signature_note.is_empty() => {
                g.signature_note
                    .try_set(trim(l.get(7..).unwrap_or(&[])))
                    .map_err(val(n))?;
            }
            1 => return Err(perr(n, ParseErrorKind::Unexpected)),
            _ => {
                let Some(rcvd) = record_kind(l) else {
                    break;
                };
                let rec = if rcvd { &mut g.received } else { &mut g.sent };
                if !rec.is_empty() {
                    return Err(perr(n, ParseErrorKind::Unexpected));
                }
                let mut ws = groups(l).skip(1);
                let st = ws
                    .next()
                    .ok_or(perr(n, ParseErrorKind::Field(Field::Records)))?;
                set_upper(&mut rec.station, st).map_err(val(n))?;
                let when = trim(l.get(4..).unwrap_or(&[]));
                let when = trim(when.get(st.len()..).unwrap_or(&[]));
                rec.when.try_set(when).map_err(val(n))?;
            }
        }
    }
    match state {
        0 => return Err(perr(last, ParseErrorKind::Missing(Field::Signature))),
        1 => warn |= Warnings::NO_AR,
        _ => {}
    }
    g.validate()
        .map_err(|f| perr(0, ParseErrorKind::Field(f)))?;
    let w = Warnings(g.warnings().0 | warn);
    *r = g;
    Ok(w)
}

#[cfg(test)]
mod tests;

#[cfg(test)]
mod helper_tests {
    use super::*;

    #[test]
    fn field_helpers() {
        assert_eq!(parse_date(b"dec 20"), Some((12, 20)));
        assert_eq!(parse_date(b"FEB 29"), Some((2, 29)));
        for bad in ["FEB 30", "DEC", "DEC 20 X", "DEC 05", "12 20", ""] {
            assert_eq!(parse_date(bad.as_bytes()), None, "{bad}");
        }
        let mut b = [0u8; 8];
        let mut o = Out::new(&mut b);
        write_date(7, 1, &mut o);
        assert_eq!(o.done(), Some(5));
        assert_eq!(&b[..5], b"JUL 1");
        assert_eq!(time_token(b"2215EDT"), Some((2215, &b"EDT"[..])));
        assert_eq!(time_token(b"2215EDTXY"), None);
        assert_eq!(time_token(b"2465Z"), None);
        assert_eq!(Handling::parse(b""), Some(Handling::default()));
        let h = Handling::parse(b"hxa50  HXC");
        assert!(h.is_some_and(|h| h.a_miles == 50 && h.has(Hx::C)));
        assert_eq!(Handling::parse(b"HXC HXC"), None);
        assert_eq!(Handling::parse(b"HXQ"), None);
    }
}
