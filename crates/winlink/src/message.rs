//! The Winlink message: header lines, a blank line, the body, then each
//! attachment, as published in Winlink's "Open B2F" description
//! (winlink.org/B2F):
//!
//! ```text
//! Mid: ABCDEFGHIJKL           first line, at most 12 characters
//! Body: 17                    body length in bytes
//! Content-Type: text/plain; charset=ISO-8859-1
//! Content-Transfer-Encoding: 8bit
//! Date: 2026/12/18 15:04      UTC
//! From: N0CALL
//! Mbo: N0CALL
//! Subject: Test
//! To: N0CALL                  (repeatable; Cc likewise)
//! Type: Private
//! File: 5 notes.txt           size and name, in attachment order
//!
//! <body>CRLF<file 1>CRLF ...
//! ```
//!
//! Header names are matched without regard to case; unknown headers are
//! kept and ignored. The CRLF after the body and after each attachment is
//! not counted in their lengths; a missing last CRLF is accepted when
//! reading (wl2k-go writes none after a body without attachments).
//!
//! Subjects and file names are written as plain printable ASCII (no MIME
//! word encoding: a character outside that range is refused, never
//! mangled). Reading takes whatever bytes are there.

use crate::md5::md5;

/// Longest message ID.
pub const MID_LEN: usize = 12;
/// Longest subject.
pub const SUBJECT_MAX: usize = 128;
/// Longest attachment name.
pub const FILE_NAME_MAX: usize = 255;
/// Attachments one message may carry here.
pub const MAX_FILES: usize = 8;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MsgError {
    /// The output buffer is too small.
    OutputFull,
    /// A required field is missing or empty (its name).
    Missing(&'static str),
    /// A field is longer than allowed (its name).
    TooLong(&'static str),
    /// A field holds a byte that is not allowed there (its name).
    BadChar(&'static str),
    /// Calls out of order (for example a `To` after the body).
    Order,
    /// Too many attachments, or attachment data not as declared.
    Files,
    /// The text read is not a well-formed message.
    Malformed,
}

/// A UTC date and time to the minute.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Date {
    pub year: u16,
    pub month: u8,
    pub day: u8,
    pub hour: u8,
    pub minute: u8,
}

impl Date {
    fn valid(&self) -> bool {
        (1..=12).contains(&self.month)
            && (1..=31).contains(&self.day)
            && self.hour < 24
            && self.minute < 60
            && self.year <= 9999
    }

    /// `YYYY/MM/DD HH:MM` (also `.` or `-` between the date's parts, as
    /// RMS Relay rewrites them), or `YYYYMMDDHHMMSS` (seconds checked and
    /// dropped), the forms wl2k-go's tests list as seen on the air.
    pub fn parse(s: &[u8]) -> Option<Date> {
        if s.len() == 14 && s.iter().all(u8::is_ascii_digit) {
            let n = |a: usize, b: usize| -> u32 {
                s.get(a..b)
                    .unwrap_or(&[])
                    .iter()
                    .fold(0, |v, &c| v * 10 + (c - b'0') as u32)
            };
            let d = Date {
                year: n(0, 4) as u16,
                month: n(4, 6) as u8,
                day: n(6, 8) as u8,
                hour: n(8, 10) as u8,
                minute: n(10, 12) as u8,
            };
            return (d.valid() && n(12, 14) < 60).then_some(d);
        }
        if s.len() != 16 || s.get(10) != Some(&b' ') || s.get(13) != Some(&b':') {
            return None;
        }
        let sep = *s.get(4)?;
        if !matches!(sep, b'/' | b'.' | b'-') || s.get(7) != Some(&sep) {
            return None;
        }
        let num = |a: usize, b: usize| -> Option<u32> {
            let mut v = 0u32;
            for &c in s.get(a..b)? {
                if !c.is_ascii_digit() {
                    return None;
                }
                v = v * 10 + (c - b'0') as u32;
            }
            Some(v)
        };
        let d = Date {
            year: num(0, 4)? as u16,
            month: num(5, 7)? as u8,
            day: num(8, 10)? as u8,
            hour: num(11, 13)? as u8,
            minute: num(14, 16)? as u8,
        };
        d.valid().then_some(d)
    }

    /// The date as written in the `Date` header.
    pub fn text(&self) -> [u8; 16] {
        let mut t = [0u8; 16];
        self.write(&mut t);
        t
    }

    fn write(&self, out: &mut [u8; 16]) {
        let mut put = |at: usize, v: u32, n: usize| {
            let mut v = v;
            for k in (0..n).rev() {
                if let Some(o) = out.get_mut(at + k) {
                    *o = b'0' + (v % 10) as u8;
                }
                v /= 10;
            }
        };
        put(0, self.year as u32, 4);
        put(5, self.month as u32, 2);
        put(8, self.day as u32, 2);
        put(11, self.hour as u32, 2);
        put(14, self.minute as u32, 2);
        out[4] = b'/';
        out[7] = b'/';
        out[10] = b' ';
        out[13] = b':';
    }
}

/// Copy text into `out` with every line ending made CRLF (a lone LF, a
/// lone CR or CRLF in, CRLF out), as the message body is sent. Returns
/// the length written, or `OutputFull`.
pub fn crlf(text: &[u8], out: &mut [u8]) -> Result<usize, MsgError> {
    let mut n = 0usize;
    let mut put = |b: u8, n: &mut usize| -> Result<(), MsgError> {
        *out.get_mut(*n).ok_or(MsgError::OutputFull)? = b;
        *n += 1;
        Ok(())
    };
    let mut i = 0;
    while let Some(&c) = text.get(i) {
        i += 1;
        match c {
            b'\r' => {
                if text.get(i) == Some(&b'\n') {
                    i += 1;
                }
                put(b'\r', &mut n)?;
                put(b'\n', &mut n)?;
            }
            b'\n' => {
                put(b'\r', &mut n)?;
                put(b'\n', &mut n)?;
            }
            _ => put(c, &mut n)?,
        }
    }
    Ok(n)
}

/// Winlink message precedence, carried in the subject as `//WL2K Z/`
/// (flash), `O/` (immediate), `P/` (priority) or `R/` (routine, also
/// anything without the mark). Lower is more urgent: send it first.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Precedence {
    Flash = 0,
    Immediate = 1,
    Priority = 2,
    Routine = 3,
}

/// The precedence marked anywhere in a subject (so `Re: //WL2K O/...`
/// counts), as wl2k-go reads it.
pub fn precedence(subject: &[u8]) -> Precedence {
    let has = |m: &[u8]| subject.windows(m.len()).any(|w| w == m);
    if has(b"//WL2K Z/") {
        Precedence::Flash
    } else if has(b"//WL2K O/") {
        Precedence::Immediate
    } else if has(b"//WL2K P/") {
        Precedence::Priority
    } else {
        Precedence::Routine
    }
}

/// A message ID: the first 12 characters of the base32 of MD5(`seed`),
/// as wl2k-go makes them. The seed must differ for every message (the
/// caller's call sign, the time and a counter, say).
pub fn make_mid(seed: &[u8]) -> [u8; MID_LEN] {
    const B32: &[u8; 32] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    let d = md5(&[seed]);
    let mut out = [b'A'; MID_LEN];
    for (k, o) in out.iter_mut().enumerate() {
        let bit = k * 5;
        let byte = bit / 8;
        let hi = d.get(byte).copied().unwrap_or(0) as u16;
        let lo = d.get(byte + 1).copied().unwrap_or(0) as u16;
        let v = (((hi << 8) | lo) >> (11 - (bit % 8))) & 31;
        *o = B32.get(v as usize).copied().unwrap_or(b'A');
    }
    out
}

fn printable(s: &[u8]) -> bool {
    s.iter().all(|&c| (0x20..0x7f).contains(&c))
}

fn check_field(v: &[u8], name: &'static str, max: usize) -> Result<(), MsgError> {
    if v.is_empty() {
        return Err(MsgError::Missing(name));
    }
    if v.len() > max {
        return Err(MsgError::TooLong(name));
    }
    if !printable(v) {
        return Err(MsgError::BadChar(name));
    }
    Ok(())
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Stage {
    Headers,
    Files,
    Done,
}

/// Writes a message a piece at a time into a caller's buffer, in the
/// order the format needs: [`Writer::begin`], any number of
/// [`Writer::to`] / [`Writer::cc`] / [`Writer::header`], the attachment
/// declarations ([`Writer::file`]), the body ([`Writer::body`]), then
/// each attachment's bytes ([`Writer::file_data`], in the same order).
/// [`Writer::finish`] checks everything declared was written.
pub struct Writer {
    pos: usize,
    stage: Stage,
    sizes: [u32; MAX_FILES],
    nfiles: usize,
    written: usize,
    nto: usize,
}

/// The fields every message has.
#[derive(Clone, Copy, Debug)]
pub struct Head<'a> {
    pub mid: &'a [u8],
    pub date: Date,
    pub from: &'a [u8],
    pub subject: &'a [u8],
    /// The originating mailbox: usually the sender's own call.
    pub mbo: &'a [u8],
}

impl Writer {
    /// Write the fixed header lines.
    pub fn begin(out: &mut [u8], h: &Head) -> Result<Writer, MsgError> {
        check_field(h.mid, "Mid", MID_LEN)?;
        if h.mid.contains(&b' ') {
            return Err(MsgError::BadChar("Mid"));
        }
        check_field(h.from, "From", 128)?;
        check_field(h.subject, "Subject", SUBJECT_MAX)?;
        check_field(h.mbo, "Mbo", 64)?;
        if !h.date.valid() {
            return Err(MsgError::BadChar("Date"));
        }
        let mut w = Writer {
            pos: 0,
            stage: Stage::Headers,
            sizes: [0; MAX_FILES],
            nfiles: 0,
            written: 0,
            nto: 0,
        };
        let mut date = [0u8; 16];
        h.date.write(&mut date);
        w.line(out, b"Mid", h.mid)?;
        w.line(out, b"Date", &date)?;
        w.line(out, b"From", h.from)?;
        w.line(out, b"Subject", h.subject)?;
        w.line(out, b"Mbo", h.mbo)?;
        w.line(out, b"Type", b"Private")?;
        w.line(out, b"Content-Type", b"text/plain; charset=ISO-8859-1")?;
        w.line(out, b"Content-Transfer-Encoding", b"8bit")?;
        Ok(w)
    }

    fn put(&mut self, out: &mut [u8], data: &[u8]) -> Result<(), MsgError> {
        let end = self
            .pos
            .checked_add(data.len())
            .ok_or(MsgError::OutputFull)?;
        let dst = out.get_mut(self.pos..end).ok_or(MsgError::OutputFull)?;
        dst.copy_from_slice(data);
        self.pos = end;
        Ok(())
    }

    fn line(&mut self, out: &mut [u8], name: &[u8], value: &[u8]) -> Result<(), MsgError> {
        self.put(out, name)?;
        self.put(out, b": ")?;
        self.put(out, value)?;
        self.put(out, b"\r\n")
    }

    /// A recipient: a call sign, or `SMTP:` and an internet address.
    pub fn to(&mut self, out: &mut [u8], addr: &[u8]) -> Result<(), MsgError> {
        self.addr(out, b"To", addr)?;
        self.nto += 1;
        Ok(())
    }

    /// A copy recipient.
    pub fn cc(&mut self, out: &mut [u8], addr: &[u8]) -> Result<(), MsgError> {
        self.addr(out, b"Cc", addr)?;
        self.nto += 1;
        Ok(())
    }

    fn addr(&mut self, out: &mut [u8], name: &[u8], addr: &[u8]) -> Result<(), MsgError> {
        if self.stage != Stage::Headers {
            return Err(MsgError::Order);
        }
        check_field(addr, "To", 128)?;
        if addr.contains(&b' ') {
            return Err(MsgError::BadChar("To"));
        }
        self.line(out, name, addr)
    }

    /// Any other header (for example `X-Location`). Name: letters, digits
    /// and `-`; value: printable ASCII.
    pub fn header(&mut self, out: &mut [u8], name: &[u8], value: &[u8]) -> Result<(), MsgError> {
        if self.stage != Stage::Headers {
            return Err(MsgError::Order);
        }
        if name.is_empty() || !name.iter().all(|c| c.is_ascii_alphanumeric() || *c == b'-') {
            return Err(MsgError::BadChar("header name"));
        }
        if value.len() > 200 || !printable(value) {
            return Err(MsgError::BadChar("header value"));
        }
        self.line(out, name, value)
    }

    /// Declare an attachment (its bytes come after the body).
    pub fn file(&mut self, out: &mut [u8], name: &[u8], size: u32) -> Result<(), MsgError> {
        if self.stage != Stage::Headers {
            return Err(MsgError::Order);
        }
        check_field(name, "File", FILE_NAME_MAX)?;
        if self.nfiles >= MAX_FILES {
            return Err(MsgError::Files);
        }
        let mut num = [0u8; 10];
        let n = fmt_u32(size, &mut num);
        self.put(out, b"File: ")?;
        self.put(out, num.get(..n).unwrap_or(&[]))?;
        self.put(out, b" ")?;
        self.put(out, name)?;
        self.put(out, b"\r\n")?;
        if let Some(s) = self.sizes.get_mut(self.nfiles) {
            *s = size;
        }
        self.nfiles += 1;
        Ok(())
    }

    /// The body (not empty), which ends the header.
    pub fn body(&mut self, out: &mut [u8], body: &[u8]) -> Result<(), MsgError> {
        if self.stage != Stage::Headers {
            return Err(MsgError::Order);
        }
        if self.nto == 0 {
            return Err(MsgError::Missing("To"));
        }
        if body.is_empty() {
            return Err(MsgError::Missing("Body"));
        }
        let len = u32::try_from(body.len()).map_err(|_| MsgError::TooLong("Body"))?;
        let mut num = [0u8; 10];
        let n = fmt_u32(len, &mut num);
        self.line(out, b"Body", num.get(..n).unwrap_or(&[]))?;
        self.put(out, b"\r\n")?;
        self.put(out, body)?;
        self.put(out, b"\r\n")?;
        self.stage = Stage::Files;
        Ok(())
    }

    /// The next attachment's bytes, exactly the declared size.
    pub fn file_data(&mut self, out: &mut [u8], data: &[u8]) -> Result<(), MsgError> {
        if self.stage != Stage::Files {
            return Err(MsgError::Order);
        }
        let want = *self.sizes.get(self.written).ok_or(MsgError::Files)?;
        if self.written >= self.nfiles || data.len() as u64 != want as u64 {
            return Err(MsgError::Files);
        }
        self.put(out, data)?;
        self.put(out, b"\r\n")?;
        self.written += 1;
        Ok(())
    }

    /// The message's length, once everything declared has been written.
    pub fn finish(&mut self) -> Result<usize, MsgError> {
        if self.stage != Stage::Files || self.written != self.nfiles {
            return Err(MsgError::Order);
        }
        self.stage = Stage::Done;
        Ok(self.pos)
    }

    /// Bytes written so far.
    pub fn len(&self) -> usize {
        self.pos
    }

    pub fn is_empty(&self) -> bool {
        self.pos == 0
    }
}

fn fmt_u32(mut v: u32, out: &mut [u8; 10]) -> usize {
    let mut tmp = [0u8; 10];
    let mut n = 0;
    loop {
        if let Some(t) = tmp.get_mut(n) {
            *t = b'0' + (v % 10) as u8;
        }
        n += 1;
        v /= 10;
        if v == 0 || n >= 10 {
            break;
        }
    }
    for (o, t) in out.iter_mut().zip(tmp.get(..n).unwrap_or(&[]).iter().rev()) {
        *o = *t;
    }
    n
}

pub(crate) fn parse_u32(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 10 {
        return None;
    }
    let mut v: u64 = 0;
    for &c in s {
        if !c.is_ascii_digit() {
            return None;
        }
        v = v * 10 + (c - b'0') as u64;
    }
    u32::try_from(v).ok()
}

fn trim(mut s: &[u8]) -> &[u8] {
    while let [b' ' | b'\t', rest @ ..] = s {
        s = rest;
    }
    while let [rest @ .., b' ' | b'\t' | b'\r'] = s {
        s = rest;
    }
    s
}

/// A message read from bytes; everything borrows from them.
#[derive(Clone, Copy, Debug)]
pub struct Message<'a> {
    head: &'a [u8],
    body: &'a [u8],
    files_at: usize,
    raw: &'a [u8],
}

/// Header lines in order: (name, value).
pub struct Headers<'a> {
    rest: &'a [u8],
}

impl<'a> Iterator for Headers<'a> {
    type Item = (&'a [u8], &'a [u8]);

    fn next(&mut self) -> Option<Self::Item> {
        loop {
            if self.rest.is_empty() {
                return None;
            }
            let end = self
                .rest
                .iter()
                .position(|&c| c == b'\n')
                .unwrap_or(self.rest.len());
            let (line, rest) = self.rest.split_at(end);
            self.rest = rest.get(1..).unwrap_or(&[]);
            let line = trim(line);
            if let Some(colon) = line.iter().position(|&c| c == b':') {
                let (name, value) = line.split_at(colon);
                return Some((trim(name), trim(value.get(1..).unwrap_or(&[]))));
            }
            // a line without a colon (folded or junk): skipped
        }
    }
}

/// Attachments in order: (name, data).
pub struct Files<'a> {
    headers: Headers<'a>,
    data: &'a [u8],
}

impl<'a> Iterator for Files<'a> {
    type Item = (&'a [u8], &'a [u8]);

    fn next(&mut self) -> Option<Self::Item> {
        for (name, value) in self.headers.by_ref() {
            if !name.eq_ignore_ascii_case(b"File") {
                continue;
            }
            let (size, fname) = split_file(value)?;
            let (data, rest) = take_section(self.data, size)?;
            self.data = rest;
            return Some((fname, data));
        }
        None
    }
}

fn split_file(value: &[u8]) -> Option<(usize, &[u8])> {
    let sp = value.iter().position(|&c| c == b' ')?;
    let (size, name) = value.split_at(sp);
    Some((parse_u32(size)? as usize, trim(name)))
}

/// `n` bytes, then a CRLF (or LF, or the end) that is not part of them.
fn take_section(data: &[u8], n: usize) -> Option<(&[u8], &[u8])> {
    let sec = data.get(..n)?;
    let mut rest = data.get(n..)?;
    if let [b'\r', b'\n', r @ ..] = rest {
        rest = r;
    } else if let [b'\n', r @ ..] = rest {
        rest = r;
    } else if !rest.is_empty() {
        return None;
    }
    Some((sec, rest))
}

/// Read a message. Checks: a `Mid` of 1..12 characters, a `Body` length
/// that fits, every declared attachment present with its length.
pub fn parse(raw: &[u8]) -> Result<Message<'_>, MsgError> {
    // leading white space is skipped, as wl2k-go does
    let start = raw
        .iter()
        .position(|c| !matches!(c, b' ' | b'\t' | b'\r' | b'\n'))
        .unwrap_or(raw.len());
    let text = raw.get(start..).unwrap_or(&[]);
    // header ends at the first empty line
    let mut i = 0;
    let head_end;
    let body_start;
    loop {
        let rest = text.get(i..).ok_or(MsgError::Malformed)?;
        let nl = rest
            .iter()
            .position(|&c| c == b'\n')
            .ok_or(MsgError::Malformed)?;
        let line = rest.get(..nl).unwrap_or(&[]);
        if line.is_empty() || line == b"\r" {
            head_end = i;
            body_start = i + nl + 1;
            break;
        }
        i += nl + 1;
    }
    let head = text.get(..head_end).ok_or(MsgError::Malformed)?;
    let msg0 = Message {
        head,
        body: &[],
        files_at: 0,
        raw: text,
    };
    let mid = msg0.get(b"Mid").ok_or(MsgError::Missing("Mid"))?;
    if mid.is_empty() {
        return Err(MsgError::Missing("Mid"));
    }
    if mid.len() > MID_LEN {
        return Err(MsgError::TooLong("Mid"));
    }
    let blen = parse_u32(msg0.get(b"Body").ok_or(MsgError::Missing("Body"))?)
        .ok_or(MsgError::Malformed)? as usize;
    let after = text.get(body_start..).ok_or(MsgError::Malformed)?;
    let (body, rest) = take_section(after, blen).ok_or(MsgError::Malformed)?;
    let files_at = text.len() - rest.len();
    let msg = Message {
        head,
        body,
        files_at,
        raw: text,
    };
    let mut nfiles = 0;
    let mut data = rest;
    for (name, value) in msg.headers() {
        if name.eq_ignore_ascii_case(b"File") {
            let (size, _) = split_file(value).ok_or(MsgError::Malformed)?;
            let (_, r) = take_section(data, size).ok_or(MsgError::Malformed)?;
            data = r;
            nfiles += 1;
        }
    }
    let _ = nfiles;
    Ok(msg)
}

impl<'a> Message<'a> {
    pub fn headers(&self) -> Headers<'a> {
        Headers { rest: self.head }
    }

    /// The first header of this name (any case).
    pub fn get(&self, name: &[u8]) -> Option<&'a [u8]> {
        self.headers()
            .find(|(n, _)| n.eq_ignore_ascii_case(name))
            .map(|(_, v)| v)
    }

    /// Every header of this name, in order (for `To` and `Cc`).
    pub fn all(&self, name: &'a [u8]) -> impl Iterator<Item = &'a [u8]> + 'a {
        self.headers()
            .filter(move |(n, _)| n.eq_ignore_ascii_case(name))
            .map(|(_, v)| v)
    }

    pub fn mid(&self) -> &'a [u8] {
        self.get(b"Mid").unwrap_or(&[])
    }

    pub fn subject(&self) -> &'a [u8] {
        self.get(b"Subject").unwrap_or(&[])
    }

    pub fn from(&self) -> &'a [u8] {
        self.get(b"From").unwrap_or(&[])
    }

    pub fn date(&self) -> Option<Date> {
        Date::parse(self.get(b"Date")?)
    }

    pub fn body(&self) -> &'a [u8] {
        self.body
    }

    pub fn files(&self) -> Files<'a> {
        Files {
            headers: self.headers(),
            data: self.raw.get(self.files_at..).unwrap_or(&[]),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mid_is_base32_of_md5() {
        // Python: base64.b32encode(hashlib.md5(b"").digest())[:12]
        assert_eq!(&make_mid(b""), b"2QOYZWMPACZA");
        assert_ne!(make_mid(b"N0CALL 1"), make_mid(b"N0CALL 2"));
        assert!(make_mid(b"x")
            .iter()
            .all(|c| c.is_ascii_uppercase() || (b'2'..=b'7').contains(c)));
    }

    #[test]
    fn date_round_trip_and_refusals() {
        let d = Date {
            year: 2026,
            month: 12,
            day: 18,
            hour: 9,
            minute: 5,
        };
        let mut s = [0u8; 16];
        d.write(&mut s);
        assert_eq!(&s, b"2026/12/18 09:05");
        assert_eq!(Date::parse(&s), Some(d));
        assert_eq!(Date::parse(b"2026.12.18 09:05"), Some(d));
        assert_eq!(Date::parse(b"2026/13/18 09:05"), None);
        assert_eq!(Date::parse(b"2026/12/18 9:05"), None);
    }

    /// The date forms in wl2k-go's fbb/message_test.go (MIT): the
    /// winlink.org form, RMS Relay's `.` and `-` forms and the 14-digit
    /// form some BBS software writes. (Its RFC 5322 forms are not read.)
    #[test]
    fn date_forms_seen_on_the_air() {
        let d = Date {
            year: 2016,
            month: 12,
            day: 30,
            hour: 1,
            minute: 0,
        };
        for f in [
            &b"2016/12/30 01:00"[..],
            b"2016.12.30 01:00",
            b"2016-12-30 01:00",
            b"20161230010000",
        ] {
            assert_eq!(Date::parse(f), Some(d), "{}", String::from_utf8_lossy(f));
        }
        assert_eq!(Date::parse(b"20161230010060"), None);
        assert_eq!(Date::parse(b"20161330010000"), None);
        assert_eq!(&d.text(), b"2016/12/30 01:00");
    }

    #[test]
    fn crlf_normalises_every_line_ending() {
        let mut o = [0u8; 64];
        let n = crlf(b"a\nb\r\nc\rd\n\n", &mut o).unwrap();
        assert_eq!(&o[..n], b"a\r\nb\r\nc\r\nd\r\n\r\n");
        let n = crlf(b"", &mut o).unwrap();
        assert_eq!(n, 0);
        assert_eq!(crlf(b"abc\n", &mut o[..4]), Err(MsgError::OutputFull));
    }

    /// The subjects in wl2k-go's TestSortProposals (MIT).
    #[test]
    fn precedence_marks() {
        assert_eq!(
            precedence(b"//WL2K Z/The world is on fire!"),
            Precedence::Flash
        );
        assert_eq!(
            precedence(b"Re://WL2K O/Very important"),
            Precedence::Immediate
        );
        assert_eq!(
            precedence(b"//WL2K P/ Pretty important"),
            Precedence::Priority
        );
        assert_eq!(
            precedence(b"//WL2K R/Read this sometime, or don't"),
            Precedence::Routine
        );
        assert_eq!(precedence(b"Just a test"), Precedence::Routine);
        assert!(Precedence::Flash < Precedence::Routine);
    }

    /// wl2k-go's TestReadMessageWithBadBodySize, TestEmptyMessageReadError
    /// and TestReadMessageWithWhitespaceBeforeHeader, re-made here.
    #[test]
    fn bad_body_sizes_empty_and_leading_space() {
        for size in ["-1", "2000000000"] {
            let raw = format!(
                "Mid: ABC123\r\nBody: {size}\r\nFrom: N0AAA\r\nTo: N0BBB\r\nSubject: x\r\n\r\nshort body\r\n"
            );
            assert!(parse(raw.as_bytes()).is_err(), "Body: {size}");
        }
        assert!(parse(b"").is_err());
        assert!(parse(b"\r\n\r\nfoobar").is_err());
        let ok = b"\r\n\r\n\t Mid: one-long-mid\r\nBody: 11\r\nFrom: W1BAW\r\nTo: N0CALL\r\n\r\nHello world";
        let m = parse(ok).unwrap();
        assert_eq!(m.mid(), b"one-long-mid");
        assert_eq!(m.body(), b"Hello world");
    }
}
