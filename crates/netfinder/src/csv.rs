//! CSV import and export of the net list (columns in docs/NETS.md).
//!
//! The reader is fed bytes in pieces of any size ([`Importer::feed`]), as
//! they come off the SD card or out of an upload, and needs no more memory
//! than one record. It reads RFC 4180 CSV as a Google Sheet's "publish to
//! web as CSV" writes it: a header row, fields in double quotes when they
//! hold a comma, a quote (doubled) or a line break, CRLF line ends. A
//! UTF-8 byte-order mark is skipped. Columns are found by their header
//! names, in any order; unknown columns are ignored. A file without a
//! header row is read in the order of [`COLUMNS`].
//!
//! A row that cannot be read is skipped and its line number (the line the
//! row starts on, 1-based) and the reason kept ([`KEPT_ERRORS`] of them,
//! all counted); the rest of the file still loads. Nothing in it can panic
//! or loop without end, whatever the bytes.

use crate::zones;
use crate::{
    day_bit, Added, Book, Mode, Net, PutError, Repeat, Text, TzSel, LAST_WEEK, MAX_OFFSET_HZ,
    MAX_TONE_DHZ, MIN_TONE_DHZ,
};

/// Longest record kept, bytes (fields after unquoting); longer rows are
/// refused.
pub const MAX_RECORD: usize = 512;
/// Most fields in a record.
pub const MAX_FIELDS: usize = 24;
/// Errors kept with their line numbers.
pub const KEPT_ERRORS: usize = 8;

/// The columns, in the order written on export.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Col {
    Name,
    Frequency,
    Mode,
    Offset,
    Tone,
    Days,
    Time,
    Duration,
    TimeZone,
    NetControl,
    Notes,
    Follow,
    Remind,
}

pub const COLUMNS: [Col; 13] = [
    Col::Name,
    Col::Frequency,
    Col::Mode,
    Col::Offset,
    Col::Tone,
    Col::Days,
    Col::Time,
    Col::Duration,
    Col::TimeZone,
    Col::NetControl,
    Col::Notes,
    Col::Follow,
    Col::Remind,
];

/// The header row written on export (no line end).
pub const HEADER: &str =
    "Name,Frequency,Mode,Offset,Tone,Days,Time,Duration,TimeZone,NetControl,Notes,Follow,Remind";

impl Col {
    /// Header names it is known by, lower case, letters and digits only.
    fn aliases(self) -> &'static [&'static str] {
        match self {
            Col::Name => &["name", "net", "netname"],
            Col::Frequency => &["frequency", "freq", "frequencymhz", "freqmhz", "mhz"],
            Col::Mode => &["mode"],
            Col::Offset => &["offset", "offsetmhz", "shift"],
            Col::Tone => &["tone", "ctcss", "tonehz", "pl"],
            Col::Days => &["days", "day", "schedule", "repeat"],
            Col::Time => &["time", "start", "starttime"],
            Col::Duration => &["duration", "length", "minutes", "durationmin"],
            Col::TimeZone => &["timezone", "tz", "zone"],
            Col::NetControl => &["netcontrol", "ncs", "control"],
            Col::Notes => &["notes", "note", "comment", "comments"],
            Col::Follow => &["follow", "following"],
            Col::Remind => &["remind", "reminder", "remindmin"],
        }
    }

    fn from_header(h: &[u8]) -> Option<Col> {
        let mut key = [0u8; 24];
        let mut n = 0;
        for &b in h {
            if b.is_ascii_alphanumeric() {
                if let Some(k) = key.get_mut(n) {
                    *k = b.to_ascii_lowercase();
                }
                n += 1;
            }
        }
        let key = key.get(..n)?;
        COLUMNS
            .iter()
            .copied()
            .find(|c| c.aliases().iter().any(|a| a.as_bytes() == key))
    }
}

/// Why a row was skipped.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum RowError {
    /// Longer than [`MAX_RECORD`] bytes, or more than [`MAX_FIELDS`] fields.
    TooLong = 1,
    /// The header row lacks Name, Frequency, Days or Time; nothing more
    /// is read.
    Header = 2,
    Name = 3,
    Frequency = 4,
    Mode = 5,
    Offset = 6,
    Tone = 7,
    Days = 8,
    Time = 9,
    Duration = 10,
    TimeZone = 11,
    Follow = 12,
    Remind = 13,
    /// The list is full.
    Full = 14,
    /// A quoted field was still open at the end of the file.
    Unterminated = 15,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Q {
    /// At the start of a field.
    Start,
    /// In an unquoted field.
    Plain,
    /// In a quoted field.
    Quoted,
    /// After a quote inside a quoted field (end, or the first of "").
    QuoteSeen,
}

/// The streaming CSV reader and its import counts.
pub struct Importer {
    rec: [u8; MAX_RECORD],
    rec_len: usize,
    ends: [u16; MAX_FIELDS],
    nfields: usize,
    overflow: bool,
    q: Q,
    /// Bytes of the current record seen (to skip a blank line).
    any: bool,
    line: u32,
    rec_line: u32,
    at_start: u8,
    /// Column of each field; None ignored. Set from the header row.
    map: [Option<Col>; MAX_FIELDS],
    header_done: bool,
    stopped: bool,
    /// Rows added as new nets.
    pub added: u32,
    /// Rows that replaced the same net already in the list.
    pub folded: u32,
    /// Rows skipped.
    pub errors: u32,
    kept: [(u32, RowError); KEPT_ERRORS],
}

impl Default for Importer {
    fn default() -> Self {
        Self::new()
    }
}

impl Importer {
    pub const fn new() -> Self {
        let mut map = [None; MAX_FIELDS];
        let mut i = 0;
        while i < COLUMNS.len() && i < MAX_FIELDS {
            map[i] = Some(COLUMNS[i]);
            i += 1;
        }
        Importer {
            rec: [0; MAX_RECORD],
            rec_len: 0,
            ends: [0; MAX_FIELDS],
            nfields: 0,
            overflow: false,
            q: Q::Start,
            any: false,
            line: 1,
            rec_line: 1,
            at_start: 0,
            map,
            header_done: false,
            stopped: false,
            added: 0,
            folded: 0,
            errors: 0,
            kept: [(0, RowError::TooLong); KEPT_ERRORS],
        }
    }

    /// The `i`th kept error: (line, reason).
    pub fn error(&self, i: usize) -> Option<(u32, RowError)> {
        let n = (self.errors as usize).min(KEPT_ERRORS);
        self.kept.get(..n)?.get(i).copied()
    }

    fn fail(&mut self, line: u32, e: RowError) {
        if let Some(k) = self.kept.get_mut(self.errors as usize) {
            *k = (line, e);
        }
        self.errors = self.errors.saturating_add(1);
    }

    fn push_byte(&mut self, b: u8) {
        match self.rec.get_mut(self.rec_len) {
            Some(d) => {
                *d = b;
                self.rec_len += 1;
            }
            None => self.overflow = true,
        }
    }

    fn end_field(&mut self) {
        match self.ends.get_mut(self.nfields) {
            Some(e) => {
                *e = self.rec_len as u16;
                self.nfields += 1;
            }
            None => self.overflow = true,
        }
        self.q = Q::Start;
    }

    /// Feed the next bytes of the file; complete rows go into `book`.
    pub fn feed<const N: usize>(&mut self, bytes: &[u8], book: &mut Book<N>) {
        for &b in bytes {
            // Skip a UTF-8 byte-order mark at the very start.
            if self.at_start < 3 {
                const BOM: [u8; 3] = [0xef, 0xbb, 0xbf];
                if BOM.get(usize::from(self.at_start)) == Some(&b) && self.line == 1 && !self.any {
                    self.at_start += 1;
                    continue;
                }
                self.at_start = 3;
            }
            if b == b'\n' && self.q != Q::Quoted {
                self.end_record(book);
                self.line = self.line.saturating_add(1);
                self.rec_line = self.line;
                continue;
            }
            if b == b'\n' {
                self.line = self.line.saturating_add(1);
            }
            if b != b'\r' && b != b' ' && b != b'\t' {
                self.any = true;
            }
            match self.q {
                Q::Start => match b {
                    b'"' => self.q = Q::Quoted,
                    b',' => self.end_field(),
                    b'\r' => {}
                    _ => {
                        self.push_byte(b);
                        self.q = Q::Plain;
                    }
                },
                Q::Plain => match b {
                    b',' => self.end_field(),
                    b'\r' => {}
                    _ => self.push_byte(b),
                },
                Q::Quoted => match b {
                    b'"' => self.q = Q::QuoteSeen,
                    _ => self.push_byte(b),
                },
                Q::QuoteSeen => match b {
                    b'"' => {
                        self.push_byte(b'"');
                        self.q = Q::Quoted;
                    }
                    b',' => self.end_field(),
                    b'\r' => {}
                    // Text after the closing quote: kept, as spreadsheets do.
                    _ => {
                        self.push_byte(b);
                        self.q = Q::Plain;
                    }
                },
            }
        }
    }

    /// The end of the file: the last row if it had no line end. Returns
    /// the rows added (new or folded) over the whole import.
    pub fn finish<const N: usize>(&mut self, book: &mut Book<N>) -> u32 {
        if self.q == Q::Quoted {
            if self.any && !self.stopped {
                self.fail(self.rec_line, RowError::Unterminated);
            }
            self.reset_record();
        } else {
            self.end_record(book);
        }
        self.added + self.folded
    }

    fn reset_record(&mut self) {
        self.rec_len = 0;
        self.nfields = 0;
        self.overflow = false;
        self.q = Q::Start;
        self.any = false;
    }

    fn field(&self, i: usize) -> &[u8] {
        let end = self.ends.get(i).map_or(0, |&e| usize::from(e));
        let start = if i == 0 {
            0
        } else {
            self.ends.get(i - 1).map_or(0, |&e| usize::from(e))
        };
        self.rec.get(start..end).unwrap_or(&[])
    }

    fn end_record<const N: usize>(&mut self, book: &mut Book<N>) {
        if !self.any {
            self.reset_record();
            return;
        }
        self.end_field();
        let line = self.rec_line;
        // A row of empty cells (spreadsheets write them below the data).
        if !self.overflow && (0..self.nfields).all(|i| trim(self.field(i)).is_empty()) {
            self.reset_record();
            return;
        }
        if self.stopped {
            self.reset_record();
            return;
        }
        if self.overflow {
            self.fail(line, RowError::TooLong);
            self.reset_record();
            return;
        }
        if !self.header_done {
            self.header_done = true;
            if self.read_header() {
                self.reset_record();
                return;
            }
        }
        match self.parse_row() {
            Ok(net) => match book.add(net) {
                Ok(Added::New(_)) => self.added += 1,
                Ok(Added::Folded(_)) => self.folded += 1,
                Err(PutError::Full) => self.fail(line, RowError::Full),
                Err(_) => self.fail(line, RowError::Name),
            },
            Err(e) => self.fail(line, e),
        }
        self.reset_record();
    }

    /// True if the record is a header row (some field names a column).
    fn read_header(&mut self) -> bool {
        let mut map = [None; MAX_FIELDS];
        let mut any = false;
        for (i, m) in map.iter_mut().enumerate().take(self.nfields) {
            *m = Col::from_header(self.field(i));
            any |= m.is_some();
        }
        // A header names at least two columns (a net called "Net" alone
        // is not one).
        if !any || map.iter().filter(|m| m.is_some()).count() < 2 {
            return false;
        }
        for need in [Col::Name, Col::Frequency, Col::Days, Col::Time] {
            if !map.contains(&Some(need)) {
                self.fail(self.rec_line, RowError::Header);
                self.stopped = true;
                return true;
            }
        }
        // A column named twice: the first wins.
        for i in 0..MAX_FIELDS {
            if let Some(c) = map.get(i).copied().flatten() {
                for m in map.iter_mut().skip(i + 1) {
                    if *m == Some(c) {
                        *m = None;
                    }
                }
            }
        }
        self.map = map;
        true
    }

    fn col(&self, c: Col) -> &[u8] {
        match self
            .map
            .iter()
            .take(self.nfields)
            .position(|m| *m == Some(c))
        {
            Some(i) => trim(self.field(i)),
            None => &[],
        }
    }

    fn parse_row(&self) -> Result<Net, RowError> {
        let name = Text::new(self.col(Col::Name));
        if name.is_empty() {
            return Err(RowError::Name);
        }
        let freq_hz = parse_mhz(self.col(Col::Frequency))
            .and_then(|v| u32::try_from(v).ok())
            .filter(|&f| f > 0)
            .ok_or(RowError::Frequency)?;
        let mode = parse_mode(self.col(Col::Mode), freq_hz).ok_or(RowError::Mode)?;
        let off = self.col(Col::Offset);
        let offset_hz = if off.is_empty() {
            0
        } else {
            parse_mhz(off)
                .filter(|v| v.unsigned_abs() <= u64::from(MAX_OFFSET_HZ))
                .and_then(|v| i32::try_from(v).ok())
                .ok_or(RowError::Offset)?
        };
        let tone_dhz = parse_tone(self.col(Col::Tone)).ok_or(RowError::Tone)?;
        let repeat = parse_days(self.col(Col::Days)).ok_or(RowError::Days)?;
        let start_min = parse_time(self.col(Col::Time)).ok_or(RowError::Time)?;
        let d = self.col(Col::Duration);
        let dur_min = if d.is_empty() {
            60
        } else {
            parse_uint(d)
                .filter(|v| (1..=1440).contains(v))
                .ok_or(RowError::Duration)? as u16
        };
        let tz = parse_zone(self.col(Col::TimeZone)).ok_or(RowError::TimeZone)?;
        let follow = parse_bool(self.col(Col::Follow)).ok_or(RowError::Follow)?;
        let r = self.col(Col::Remind);
        let remind_min = if r.is_empty() {
            0
        } else {
            parse_uint(r)
                .filter(|&v| v <= 1440)
                .ok_or(RowError::Remind)? as u16
        };
        Ok(Net {
            name,
            freq_hz,
            mode,
            offset_hz,
            tone_dhz,
            repeat,
            start_min,
            dur_min,
            tz,
            net_control: Text::new(self.col(Col::NetControl)),
            notes: Text::new(self.col(Col::Notes)),
            follow,
            remind_min,
        })
    }
}

fn trim(s: &[u8]) -> &[u8] {
    let s = match s.iter().position(|b| !b.is_ascii_whitespace()) {
        Some(i) => s.get(i..).unwrap_or(&[]),
        None => return &[],
    };
    match s.iter().rposition(|b| !b.is_ascii_whitespace()) {
        Some(i) => s.get(..=i).unwrap_or(&[]),
        None => &[],
    }
}

fn parse_uint(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 9 {
        return None;
    }
    let mut v: u32 = 0;
    for &b in s {
        if !b.is_ascii_digit() {
            return None;
        }
        v = v * 10 + u32::from(b - b'0');
    }
    Some(v)
}

/// A decimal number of MHz with up to six decimals, optional sign, to Hz.
pub fn parse_mhz(s: &[u8]) -> Option<i64> {
    let (neg, s) = match s.split_first() {
        Some((b'-', r)) => (true, r),
        Some((b'+', r)) => (false, r),
        _ => (false, s),
    };
    let mut parts = s.splitn(2, |&b| b == b'.');
    let int = parts.next().unwrap_or(&[]);
    let frac = parts.next().unwrap_or(&[]);
    if (int.is_empty() && frac.is_empty()) || int.len() > 5 || frac.len() > 6 {
        return None;
    }
    let mut v: i64 = 0;
    for &b in int {
        if !b.is_ascii_digit() {
            return None;
        }
        v = v * 10 + i64::from(b - b'0');
    }
    let mut f: i64 = 0;
    for i in 0..6 {
        let d = match frac.get(i) {
            Some(&b) if b.is_ascii_digit() => i64::from(b - b'0'),
            Some(_) => return None,
            None => 0,
        };
        f = f * 10 + d;
    }
    let hz = v * 1_000_000 + f;
    Some(if neg { -hz } else { hz })
}

/// Hz written as MHz with at least three decimals ("146.520", "7.2635").
pub fn write_mhz<W: Out>(w: &mut W, hz: i64) {
    if hz < 0 {
        w.put(b"-");
    }
    let a = hz.unsigned_abs();
    let mut buf = [0u8; 24];
    let n = fmt_u64(&mut buf, a / 1_000_000);
    w.put(buf.get(..n).unwrap_or(&[]));
    w.put(b".");
    let frac = a % 1_000_000;
    let mut digits = [b'0'; 6];
    let mut f = frac;
    for d in digits.iter_mut().rev() {
        *d = b'0' + (f % 10) as u8;
        f /= 10;
    }
    let mut keep = 6;
    while keep > 3 && digits.get(keep - 1) == Some(&b'0') {
        keep -= 1;
    }
    w.put(digits.get(..keep).unwrap_or(&[]));
}

fn fmt_u64(buf: &mut [u8; 24], mut v: u64) -> usize {
    let mut tmp = [0u8; 24];
    let mut n = 0;
    loop {
        if let Some(t) = tmp.get_mut(n) {
            *t = b'0' + (v % 10) as u8;
        }
        n += 1;
        v /= 10;
        if v == 0 || n >= 24 {
            break;
        }
    }
    for i in 0..n {
        if let (Some(d), Some(&s)) = (buf.get_mut(i), tmp.get(n - 1 - i)) {
            *d = s;
        }
    }
    n
}

fn eq_ci(a: &[u8], b: &str) -> bool {
    a.eq_ignore_ascii_case(b.as_bytes())
}

/// A mode name; "SSB" is LSB below 10 MHz (60 m excepted) and USB above.
/// Empty: FM above 50 MHz, else USB.
pub fn parse_mode(s: &[u8], freq_hz: u32) -> Option<Mode> {
    if s.is_empty() {
        return Some(if freq_hz >= 50_000_000 {
            Mode::Fm
        } else {
            Mode::Usb
        });
    }
    if eq_ci(s, "SSB") {
        let lsb = freq_hz < 10_000_000 && !(5_000_000..5_500_000).contains(&freq_hz);
        return Some(if lsb { Mode::Lsb } else { Mode::Usb });
    }
    let alias = [
        ("D-STAR", Mode::Dstar),
        ("DV", Mode::Dstar),
        ("C4FM", Mode::Ysf),
        ("FUSION", Mode::Ysf),
        ("NFM", Mode::Fm),
        ("PSK31", Mode::Psk),
        ("DIGITAL", Mode::Data),
    ];
    Mode::ALL
        .iter()
        .copied()
        .find(|m| eq_ci(s, m.name()))
        .or_else(|| alias.iter().find(|(n, _)| eq_ci(s, n)).map(|&(_, m)| m))
}

fn parse_tone(s: &[u8]) -> Option<u16> {
    if s.is_empty() || eq_ci(s, "none") || s == b"0" {
        return Some(0);
    }
    let mut parts = s.splitn(2, |&b| b == b'.');
    let int = parse_uint(parts.next().unwrap_or(&[]))?;
    let frac = match parts.next() {
        None => 0,
        Some([d]) if d.is_ascii_digit() => u32::from(d - b'0'),
        Some([d, b'0']) if d.is_ascii_digit() => u32::from(d - b'0'),
        Some(_) => return None,
    };
    let v = u16::try_from(int.checked_mul(10)?.checked_add(frac)?).ok()?;
    (MIN_TONE_DHZ..=MAX_TONE_DHZ).contains(&v).then_some(v)
}

fn weekday_of(t: &[u8]) -> Option<u8> {
    const NAMES: [&str; 7] = [
        "sunday",
        "monday",
        "tuesday",
        "wednesday",
        "thursday",
        "friday",
        "saturday",
    ];
    if t.len() < 2 {
        return None;
    }
    // "Tu"/"Th", "Sa"/"Su" need two letters; three for the rest is usual.
    // Two letters tell every day apart (Su Mo Tu We Th Fr Sa).
    NAMES
        .iter()
        .position(|n| {
            t.len() <= n.len()
                && n.as_bytes()
                    .get(..t.len())
                    .is_some_and(|p| p.eq_ignore_ascii_case(t))
        })
        .and_then(|i| u8::try_from(i).ok())
}

fn ordinal(t: &[u8]) -> Option<u8> {
    const ORD: [(&str, u8); 12] = [
        ("1st", 1),
        ("first", 1),
        ("2nd", 2),
        ("second", 2),
        ("3rd", 4),
        ("third", 4),
        ("4th", 8),
        ("fourth", 8),
        ("5th", 16),
        ("fifth", 16),
        ("last", LAST_WEEK),
        ("final", LAST_WEEK),
    ];
    ORD.iter().find(|(n, _)| eq_ci(t, n)).map(|&(_, v)| v)
}

/// "Daily", "Mon Wed Fri", "Mon-Fri", "Weekdays", "Weekends", "2nd Tue",
/// "1st & 3rd Wed", "Last Sun".
pub fn parse_days(s: &[u8]) -> Option<Repeat> {
    let mut mask: u8 = 0;
    let mut weeks: u8 = 0;
    let mut monthly_day: Option<u8> = None;
    let mut daily = false;
    let mut any = false;
    for tok in s.split(|&b| matches!(b, b' ' | b',' | b'/' | b';' | b'&' | b'+' | b'\t')) {
        if tok.is_empty()
            || eq_ci(tok, "and")
            || eq_ci(tok, "of")
            || eq_ci(tok, "the")
            || eq_ci(tok, "month")
            || eq_ci(tok, "every")
        {
            continue;
        }
        any = true;
        if eq_ci(tok, "daily") || eq_ci(tok, "everyday") || eq_ci(tok, "nightly") {
            daily = true;
        } else if eq_ci(tok, "weekdays") {
            mask |= 0b0111110;
        } else if eq_ci(tok, "weekends") {
            mask |= 0b1000001;
        } else if let Some(w) = ordinal(tok) {
            if monthly_day.is_some() {
                return None;
            }
            weeks |= w;
        } else if weeks != 0 && monthly_day.is_none() {
            monthly_day = Some(weekday_of(trim_plural(tok))?);
        } else if let Some(dash) = tok.iter().position(|&b| b == b'-') {
            let a = weekday_of(tok.get(..dash)?)?;
            let b = weekday_of(tok.get(dash + 1..)?)?;
            let mut d = a;
            for _ in 0..7 {
                mask |= day_bit(u32::from(d));
                if d == b {
                    break;
                }
                d = (d + 1) % 7;
            }
        } else {
            mask |= day_bit(u32::from(weekday_of(trim_plural(tok))?));
        }
    }
    if !any {
        return None;
    }
    match (daily, mask, weeks, monthly_day) {
        (true, 0, 0, None) => Some(Repeat::Daily),
        (false, m, 0, None) if m != 0 => Some(if m == 0x7f {
            Repeat::Daily
        } else {
            Repeat::Weekly(m)
        }),
        (false, 0, w, Some(d)) if w != 0 => Some(Repeat::Monthly {
            weeks: w,
            weekday: d,
        }),
        _ => None,
    }
}

/// "Mondays" -> "Monday".
fn trim_plural(t: &[u8]) -> &[u8] {
    match t.split_last() {
        Some((b's' | b'S', rest)) if rest.len() >= 6 => rest,
        _ => t,
    }
}

/// "20:00", "8:00", "2000", "2000Z", "8:00 PM", "8pm" to minutes.
pub fn parse_time(s: &[u8]) -> Option<u16> {
    let mut s = trim(s);
    let mut pm: Option<bool> = None;
    for (suf, p) in [
        ("pm", Some(true)),
        ("am", Some(false)),
        ("z", None),
        ("utc", None),
    ] {
        if s.len() > suf.len() {
            let cut = s.len() - suf.len();
            if s.get(cut..).is_some_and(|t| eq_ci(t, suf)) {
                s = trim(s.get(..cut).unwrap_or(&[]));
                pm = p;
                break;
            }
        }
    }
    let (h, m) = match s.iter().position(|&b| b == b':' || b == b'.') {
        Some(i) => (
            parse_uint(s.get(..i)?)?,
            parse_uint(s.get(i + 1..)?).filter(|_| s.len() - i - 1 == 2)?,
        ),
        None if s.len() == 4 => (parse_uint(s.get(..2)?)?, parse_uint(s.get(2..)?)?),
        None if pm.is_some() && s.len() <= 2 => (parse_uint(s)?, 0),
        None => return None,
    };
    if m > 59 {
        return None;
    }
    let h = match pm {
        Some(p) => {
            if !(1..=12).contains(&h) {
                return None;
            }
            (h % 12) + if p { 12 } else { 0 }
        }
        None => h,
    };
    if h > 23 {
        return None;
    }
    u16::try_from(h * 60 + m).ok()
}

/// "", "UTC", "LOCAL", "UTC-05:00", "UTC+5:30", or a zone name.
pub fn parse_zone(s: &[u8]) -> Option<TzSel> {
    if s.is_empty() || eq_ci(s, "UTC") || eq_ci(s, "Z") || eq_ci(s, "GMT") {
        return Some(TzSel::Utc);
    }
    if eq_ci(s, "LOCAL") || eq_ci(s, "RADIO") {
        return Some(TzSel::Radio);
    }
    if let Some(id) = zones::find(s) {
        return Some(TzSel::Named(id));
    }
    let rest = if s.len() > 3
        && s.get(..3)
            .is_some_and(|p| eq_ci(p, "UTC") || eq_ci(p, "GMT"))
    {
        s.get(3..)?
    } else {
        return None;
    };
    let (neg, rest) = match rest.split_first()? {
        (b'+', r) => (false, r),
        (b'-', r) => (true, r),
        _ => return None,
    };
    let (h, m) = match rest.iter().position(|&b| b == b':') {
        Some(i) => (parse_uint(rest.get(..i)?)?, parse_uint(rest.get(i + 1..)?)?),
        None => (parse_uint(rest)?, 0),
    };
    if h > 14 || m > 59 {
        return None;
    }
    let min = i16::try_from(h * 60 + m).ok()?;
    let min = if neg { -min } else { min };
    if min.unsigned_abs() > 14 * 60 {
        return None;
    }
    Some(if min == 0 {
        TzSel::Utc
    } else {
        TzSel::Fixed(min)
    })
}

fn parse_bool(s: &[u8]) -> Option<bool> {
    if s.is_empty() || ["n", "no", "0", "false"].iter().any(|t| eq_ci(s, t)) {
        Some(false)
    } else if ["y", "yes", "1", "true", "x"].iter().any(|t| eq_ci(s, t)) {
        Some(true)
    } else {
        None
    }
}

/// Where export writes; [`Buf`] stops at its end and says so.
pub trait Out {
    fn put(&mut self, b: &[u8]);
}

/// A caller's buffer; `over` is set if something did not fit.
pub struct Buf<'a> {
    pub buf: &'a mut [u8],
    pub len: usize,
    pub over: bool,
}

impl<'a> Buf<'a> {
    pub fn new(buf: &'a mut [u8]) -> Self {
        Buf {
            buf,
            len: 0,
            over: false,
        }
    }
}

impl Out for Buf<'_> {
    fn put(&mut self, b: &[u8]) {
        for &c in b {
            match self.buf.get_mut(self.len) {
                Some(d) => {
                    *d = c;
                    self.len += 1;
                }
                None => {
                    self.over = true;
                    return;
                }
            }
        }
    }
}

fn put_field<W: Out>(w: &mut W, s: &[u8]) {
    let quote = s.iter().any(|&b| matches!(b, b',' | b'"' | b'\r' | b'\n'))
        || s.first().is_some_and(u8::is_ascii_whitespace)
        || s.last().is_some_and(u8::is_ascii_whitespace);
    if !quote {
        w.put(s);
        return;
    }
    w.put(b"\"");
    for part in s.split(|&b| b == b'"').enumerate() {
        if part.0 > 0 {
            w.put(b"\"\"");
        }
        w.put(part.1);
    }
    w.put(b"\"");
}

fn put_uint<W: Out>(w: &mut W, v: u64) {
    let mut buf = [0u8; 24];
    let n = fmt_u64(&mut buf, v);
    w.put(buf.get(..n).unwrap_or(&[]));
}

fn put_2<W: Out>(w: &mut W, v: u16) {
    w.put(&[b'0' + (v / 10 % 10) as u8, b'0' + (v % 10) as u8]);
}

const DAY3: [&str; 7] = ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"];

fn put_days<W: Out>(w: &mut W, r: Repeat) {
    match r {
        Repeat::Daily => w.put(b"Daily"),
        Repeat::Weekly(m) => {
            // Monday first, as people write a week.
            let mut first = true;
            for d in [1u32, 2, 3, 4, 5, 6, 0] {
                if m & day_bit(d) != 0 {
                    if !first {
                        w.put(b" ");
                    }
                    first = false;
                    w.put(DAY3.get(d as usize).copied().unwrap_or("").as_bytes());
                }
            }
        }
        Repeat::Monthly { weeks, weekday } => {
            const ORD: [&str; 6] = ["1st", "2nd", "3rd", "4th", "5th", "Last"];
            let mut first = true;
            for (i, o) in ORD.iter().enumerate() {
                if weeks & (1 << i) != 0 {
                    if !first {
                        w.put(b" ");
                    }
                    first = false;
                    w.put(o.as_bytes());
                }
            }
            w.put(b" ");
            w.put(
                DAY3.get(usize::from(weekday))
                    .copied()
                    .unwrap_or("")
                    .as_bytes(),
            );
        }
    }
}

fn put_zone<W: Out>(w: &mut W, z: TzSel) {
    match z {
        TzSel::Utc => w.put(b"UTC"),
        TzSel::Radio => w.put(b"LOCAL"),
        TzSel::Named(id) => w.put(zones::name(id).unwrap_or("UTC").as_bytes()),
        TzSel::Fixed(m) => {
            w.put(if m < 0 { b"UTC-" } else { b"UTC+" });
            let a = m.unsigned_abs();
            put_2(w, a / 60);
            w.put(b":");
            put_2(w, a % 60);
        }
    }
}

/// Write the header row with its CRLF.
pub fn write_header<W: Out>(w: &mut W) {
    w.put(HEADER.as_bytes());
    w.put(b"\r\n");
}

/// Write one net as a row with its CRLF; it reads back to the same net.
pub fn write_row<W: Out>(w: &mut W, n: &Net) {
    put_field(w, n.name.as_bytes());
    w.put(b",");
    write_mhz(w, i64::from(n.freq_hz));
    w.put(b",");
    w.put(n.mode.name().as_bytes());
    w.put(b",");
    if n.offset_hz != 0 {
        if n.offset_hz > 0 {
            w.put(b"+");
        }
        write_mhz(w, i64::from(n.offset_hz));
    }
    w.put(b",");
    if n.tone_dhz != 0 {
        put_uint(w, u64::from(n.tone_dhz / 10));
        w.put(b".");
        put_uint(w, u64::from(n.tone_dhz % 10));
    }
    w.put(b",");
    put_days(w, n.repeat);
    w.put(b",");
    put_2(w, n.start_min / 60);
    w.put(b":");
    put_2(w, n.start_min % 60);
    w.put(b",");
    put_uint(w, u64::from(n.dur_min));
    w.put(b",");
    put_zone(w, n.tz);
    w.put(b",");
    put_field(w, n.net_control.as_bytes());
    w.put(b",");
    put_field(w, n.notes.as_bytes());
    w.put(b",");
    w.put(if n.follow { b"Y" } else { b"N" });
    w.put(b",");
    put_uint(w, u64::from(n.remind_min));
    w.put(b"\r\n");
}

/// Import a whole file held in memory (tests and small files).
pub fn import<const N: usize>(bytes: &[u8], book: &mut Book<N>) -> Importer {
    let mut imp = Importer::new();
    imp.feed(bytes, book);
    imp.finish(book);
    imp
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn numbers() {
        assert_eq!(parse_mhz(b"146.52"), Some(146_520_000));
        assert_eq!(parse_mhz(b"7.2635"), Some(7_263_500));
        assert_eq!(parse_mhz(b"-0.6"), Some(-600_000));
        assert_eq!(parse_mhz(b"+5"), Some(5_000_000));
        assert_eq!(parse_mhz(b".5"), Some(500_000));
        assert_eq!(parse_mhz(b"1.0000001"), None);
        assert_eq!(parse_mhz(b"1,5"), None);
        assert_eq!(parse_mhz(b""), None);
        assert_eq!(parse_mhz(b"."), None);
        assert_eq!(parse_mhz(b"123456"), None);
        let mut b = [0u8; 32];
        for (hz, s) in [
            (146_520_000i64, "146.520"),
            (7_263_500, "7.2635"),
            (-600_000, "-0.600"),
            (1, "0.000001"),
        ] {
            let mut w = Buf::new(&mut b);
            write_mhz(&mut w, hz);
            let n = w.len;
            assert_eq!(&b[..n], s.as_bytes());
        }
        assert_eq!(parse_tone(b"88.5"), Some(885));
        assert_eq!(parse_tone(b"100"), Some(1000));
        assert_eq!(parse_tone(b"100.0"), Some(1000));
        assert_eq!(parse_tone(b"50"), None);
        assert_eq!(parse_tone(b"88.55"), None);
    }

    #[test]
    fn days() {
        assert_eq!(parse_days(b"Daily"), Some(Repeat::Daily));
        assert_eq!(parse_days(b"Mon Wed Fri"), Some(Repeat::Weekly(0b0101010)));
        assert_eq!(parse_days(b"mon,wed,fri"), Some(Repeat::Weekly(0b0101010)));
        assert_eq!(parse_days(b"Mondays"), Some(Repeat::Weekly(0b10)));
        assert_eq!(parse_days(b"Mon-Fri"), Some(Repeat::Weekly(0b0111110)));
        assert_eq!(parse_days(b"Fri-Mon"), Some(Repeat::Weekly(0b1100011)));
        assert_eq!(parse_days(b"Weekdays"), Some(Repeat::Weekly(0b0111110)));
        assert_eq!(parse_days(b"Weekends"), Some(Repeat::Weekly(0b1000001)));
        assert_eq!(parse_days(b"Sun-Sat"), Some(Repeat::Daily));
        assert_eq!(parse_days(b"Tu Th"), Some(Repeat::Weekly(0b0010100)));
        assert_eq!(
            parse_days(b"2nd Tue"),
            Some(Repeat::Monthly {
                weeks: 2,
                weekday: 2
            })
        );
        assert_eq!(
            parse_days(b"1st & 3rd Wednesday"),
            Some(Repeat::Monthly {
                weeks: 5,
                weekday: 3
            })
        );
        assert_eq!(
            parse_days(b"Last Sunday of the month"),
            Some(Repeat::Monthly {
                weeks: LAST_WEEK,
                weekday: 0
            })
        );
        assert_eq!(
            parse_days(b"Last Sunday of month"),
            Some(Repeat::Monthly {
                weeks: LAST_WEEK,
                weekday: 0
            })
        );
        assert_eq!(parse_days(b"2nd Tue Wed"), None);
        assert_eq!(parse_days(b"Mon 2nd Tue"), None);
        assert_eq!(parse_days(b"Daily Mon"), None);
        assert_eq!(parse_days(b"Funday"), None);
        assert_eq!(parse_days(b""), None);
        assert_eq!(parse_days(b"2nd"), None);
        assert_eq!(parse_days(b"M"), None);
    }

    #[test]
    fn times_and_zones() {
        assert_eq!(parse_time(b"20:00"), Some(1200));
        assert_eq!(parse_time(b"8:05"), Some(485));
        assert_eq!(parse_time(b"2100"), Some(1260));
        assert_eq!(parse_time(b"2100Z"), Some(1260));
        assert_eq!(parse_time(b"8:00 PM"), Some(1200));
        assert_eq!(parse_time(b"12:30am"), Some(30));
        assert_eq!(parse_time(b"12pm"), Some(720));
        assert_eq!(parse_time(b"24:00"), None);
        assert_eq!(parse_time(b"13:00 pm"), None);
        assert_eq!(parse_time(b"9:5"), None);
        assert_eq!(parse_time(b"z"), None);
        assert_eq!(parse_time(b""), None);
        assert_eq!(parse_zone(b""), Some(TzSel::Utc));
        assert_eq!(parse_zone(b"local"), Some(TzSel::Radio));
        assert_eq!(parse_zone(b"UTC-05:00"), Some(TzSel::Fixed(-300)));
        assert_eq!(parse_zone(b"UTC+5:30"), Some(TzSel::Fixed(330)));
        assert_eq!(parse_zone(b"GMT+0"), Some(TzSel::Utc));
        assert_eq!(parse_zone(b"UTC+15"), None);
        assert_eq!(parse_zone(b"ET"), zones::find(b"ET").map(TzSel::Named));
        assert_eq!(parse_zone(b"Mars"), None);
    }

    #[test]
    fn modes() {
        assert_eq!(parse_mode(b"ssb", 3_916_000), Some(Mode::Lsb));
        assert_eq!(parse_mode(b"SSB", 5_357_000), Some(Mode::Usb));
        assert_eq!(parse_mode(b"SSB", 14_300_000), Some(Mode::Usb));
        assert_eq!(parse_mode(b"", 146_520_000), Some(Mode::Fm));
        assert_eq!(parse_mode(b"D-STAR", 1), Some(Mode::Dstar));
        assert_eq!(parse_mode(b"Fusion", 1), Some(Mode::Ysf));
        assert_eq!(parse_mode(b"Morse", 1), None);
    }
}
