//! A small CSV record reader over a whole file held in memory.
//!
//! RFC 4180 style: fields split by a delimiter (`,`, or `;` for the files
//! some European CPS installs write), a field in double quotes may hold the
//! delimiter, a line end, and `""` for a quote. Blanks around an unquoted
//! field are trimmed. A UTF-8 byte-order mark at the start is skipped. Each
//! record is copied (unquoted) into the caller's [`Record`], so nothing is
//! allocated. Line numbers count from 1 and name the line a record starts on.

use crate::Why;

/// Bytes of one record's text, after unquoting.
pub const REC_BYTES: usize = 16384;
/// Fields in one record.
pub const MAX_FIELDS: usize = 128;

const BOM: [u8; 3] = [0xEF, 0xBB, 0xBF];

/// One record's fields.
pub struct Record {
    buf: [u8; REC_BYTES],
    spans: [(u16, u16); MAX_FIELDS],
    n: usize,
}

impl Default for Record {
    fn default() -> Self {
        Self::new()
    }
}

impl Record {
    pub const fn new() -> Self {
        Record {
            buf: [0; REC_BYTES],
            spans: [(0, 0); MAX_FIELDS],
            n: 0,
        }
    }

    /// Field `i`, or empty if the record is shorter.
    pub fn get(&self, i: usize) -> &[u8] {
        match self.spans.get(i) {
            Some(&(a, z)) if i < self.n => self.buf.get(a as usize..z as usize).unwrap_or(&[]),
            _ => &[],
        }
    }

    pub fn len(&self) -> usize {
        self.n
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    /// Every field empty.
    pub fn is_blank(&self) -> bool {
        (0..self.n).all(|i| self.get(i).is_empty())
    }
}

/// The records of a file.
pub struct Records<'a> {
    s: &'a [u8],
    pos: usize,
    line: u32,
    delim: u8,
    comments: bool,
}

fn blank(c: u8) -> bool {
    c == b' ' || c == b'\t'
}

impl<'a> Records<'a> {
    /// `comments`: a line whose first byte is `#` is skipped (ShackBox's own
    /// files). Without, only a line starting `# ` (a ShackBox title line)
    /// is: OpenGD77's Contacts.csv header starts `#,`.
    pub fn new(s: &'a [u8], delim: u8, comments: bool) -> Self {
        let pos = if s.starts_with(&BOM) { 3 } else { 0 };
        Records {
            s,
            pos,
            line: 1,
            delim,
            comments,
        }
    }

    /// The next record that is not blank (or a comment): `Ok(line)` with
    /// the record filled, `Err((line, Why::Fields))` for a record that is
    /// not good CSV (an unclosed quote, too many fields, too long), which
    /// is skipped whole. `None` at the end.
    pub fn next_into(&mut self, rec: &mut Record) -> Option<Result<u32, (u32, Why)>> {
        loop {
            if self.pos >= self.s.len() {
                return None;
            }
            let start = self.line;
            if self.s.get(self.pos) == Some(&b'#')
                && (self.comments || self.s.get(self.pos + 1) == Some(&b' '))
            {
                self.skip_line();
                continue;
            }
            let r = self.record(rec);
            match r {
                Ok(()) if rec.is_blank() => continue,
                Ok(()) => return Some(Ok(start)),
                Err(()) => return Some(Err((start, Why::Fields))),
            }
        }
    }

    fn skip_line(&mut self) {
        while let Some(&c) = self.s.get(self.pos) {
            self.pos += 1;
            if c == b'\n' {
                self.line = self.line.saturating_add(1);
                return;
            }
            if c == b'\r' {
                self.line = self.line.saturating_add(1);
                if self.s.get(self.pos) == Some(&b'\n') {
                    self.pos += 1;
                }
                return;
            }
        }
    }

    /// One record; on a fault, the rest of it is skipped.
    fn record(&mut self, rec: &mut Record) -> Result<(), ()> {
        rec.n = 0;
        let mut len = 0usize;
        let mut bad = false;
        let mut fstart = 0usize;
        let mut quoted = false;
        let mut was_quoted = false;
        let mut after_quote = false;
        loop {
            let c = self.s.get(self.pos).copied();
            let end_rec = match c {
                None => true,
                Some(b'\n') | Some(b'\r') if !quoted => true,
                _ => false,
            };
            let end_field = end_rec || (!quoted && c == Some(self.delim));
            if end_field {
                // close the field: trim an unquoted one
                let mut a = fstart;
                let mut z = len;
                if !was_quoted {
                    while a < z && rec.buf.get(a).copied().is_some_and(blank) {
                        a += 1;
                    }
                    while z > a && rec.buf.get(z - 1).copied().is_some_and(blank) {
                        z -= 1;
                    }
                }
                match rec.spans.get_mut(rec.n) {
                    Some(sp) => {
                        *sp = (a as u16, z as u16);
                        rec.n += 1;
                    }
                    None => bad = true,
                }
                fstart = len;
                was_quoted = false;
                after_quote = false;
                if end_rec {
                    match c {
                        Some(b'\r') => {
                            self.pos += 1;
                            if self.s.get(self.pos) == Some(&b'\n') {
                                self.pos += 1;
                            }
                            self.line = self.line.saturating_add(1);
                        }
                        Some(_) => {
                            self.pos += 1;
                            self.line = self.line.saturating_add(1);
                        }
                        None => {
                            if quoted {
                                bad = true;
                            }
                        }
                    }
                    return if bad { Err(()) } else { Ok(()) };
                }
                self.pos += 1;
                continue;
            }
            let Some(c) = c else { continue };
            self.pos += 1;
            if quoted {
                if c == b'"' {
                    if self.s.get(self.pos) == Some(&b'"') {
                        self.pos += 1;
                    } else {
                        quoted = false;
                        after_quote = true;
                        continue;
                    }
                } else if c == b'\n' || (c == b'\r' && self.s.get(self.pos) != Some(&b'\n')) {
                    self.line = self.line.saturating_add(1);
                }
            } else if c == b'"'
                && !after_quote
                && rec
                    .buf
                    .get(fstart..len)
                    .is_some_and(|f| f.iter().all(|&b| blank(b)))
            {
                quoted = true;
                was_quoted = true;
                len = fstart;
                continue;
            } else if after_quote && blank(c) {
                continue;
            }
            match rec.buf.get_mut(len) {
                Some(slot) => {
                    *slot = c;
                    len += 1;
                }
                None => bad = true,
            }
        }
    }
}

/// Find a header's column, any case, blanks and punctuation ignored on
/// both sides when `loose` ("Group No" matches "groupno").
pub fn find_col(rec: &Record, names: &[&str], loose: bool) -> Option<usize> {
    (0..rec.len()).find(|&i| {
        let h = rec.get(i);
        names.iter().any(|n| {
            if loose {
                loose_eq(h, n.as_bytes())
            } else {
                h.eq_ignore_ascii_case(n.as_bytes())
            }
        })
    })
}

fn loose_eq(a: &[u8], b: &[u8]) -> bool {
    let mut x = a.iter().filter(|c| c.is_ascii_alphanumeric());
    let mut y = b.iter().filter(|c| c.is_ascii_alphanumeric());
    loop {
        match (x.next(), y.next()) {
            (None, None) => return true,
            (Some(p), Some(q)) if p.eq_ignore_ascii_case(q) => {}
            _ => return false,
        }
    }
}

/// The header line's delimiter: whichever of `,`, `;` and tab it holds
/// most of (`,` on a tie or none).
pub fn sniff_delim(s: &[u8]) -> u8 {
    let s = s.strip_prefix(&BOM[..]).unwrap_or(s);
    let line = s.split(|&c| c == b'\n').next().unwrap_or(&[]);
    let count = |d: u8| line.iter().filter(|&&c| c == d).count();
    let (comma, semi, tab) = (count(b','), count(b';'), count(b'\t'));
    if semi > comma && semi >= tab {
        b';'
    } else if tab > comma && tab > semi {
        b'\t'
    } else {
        b','
    }
}
