//! The park list on the card: a CSV file sorted by reference, searched a
//! piece at a time through a caller's buffer (one line long), so the file
//! can be any size and nothing is held in RAM.
//!
//! Format (docs/cloud/pota-activator.md has the whole description):
//!
//! ```text
//! reference,name,location,grid,latitude,longitude
//! US-0001,Acadia National Park,US-ME,FN54,44.31,-68.21
//! US-1234,"Made-up Park, North",US-RI,FN41,,
//! ```
//!
//! - One park a line, `\n` or `\r\n`; fields as RFC 4180 CSV (a field in
//!   double quotes may hold commas; `""` is a quote).
//! - The first line may be a header naming the columns; the names
//!   `reference`, `name`, `location` (or `locationDesc`), `grid` (or
//!   `grid6`, `grid4`), `latitude`, `longitude` are found in any order and
//!   other columns are ignored. With no header the order is the one above.
//!   Lines before the first park (header, blank, `#` comments) are skipped.
//! - Lines sorted by reference in park order ([`Ref::order`]: prefix, then
//!   the number as a number, then the location). [`check`] says whether a
//!   file is sorted and well formed.
//! - Latitude and longitude in decimal degrees; grid 4 or 6 characters;
//!   all three may be empty.

use core::cmp::Ordering;

use logbook::Field;

use crate::refs::Ref;

/// Reads the file. `read_at` fills `buf` from byte `off` on and gives the
/// bytes read (fewer only at the end of the file), or `Err` for a card
/// error.
pub trait Source {
    fn read_at(&mut self, off: u32, buf: &mut [u8]) -> Result<usize, ReadFailed>;
}

/// The card could not be read.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct ReadFailed;

/// A park from the file.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Park {
    pub reference: Ref,
    pub name: Field<48>,
    pub location: Field<24>,
    pub grid: Field<8>,
    /// Micro-degrees, north and east positive; valid if `has_pos`.
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub has_pos: bool,
}

/// What went wrong with the file.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ParkError {
    /// The card read failed.
    Read,
    /// A line longer than the buffer.
    LineTooLong,
    /// A park's line has a bad field (or a line that is not a park after
    /// the first park).
    Malformed,
    /// A park out of order.
    Unsorted,
    /// The same reference twice.
    Duplicate,
    /// The buffer is too small to work with (fewer than 32 bytes).
    BufTooSmall,
}

const MIN_BUF: usize = 32;

/// Column positions; `NONE` = not in the file.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Columns {
    reference: u8,
    name: u8,
    location: u8,
    grid: u8,
    lat: u8,
    lon: u8,
}

const NONE: u8 = 0xFF;

impl Default for Columns {
    fn default() -> Self {
        Columns {
            reference: 0,
            name: 1,
            location: 2,
            grid: 3,
            lat: 4,
            lon: 5,
        }
    }
}

/// An open park file: its length and its columns.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct ParkFile {
    len: u32,
    cols: Columns,
}

/// A quoted CSV field that never closes, or text after its closing quote.
struct BadQuote;

/// One CSV field at a time, quotes removed into `tmp`.
struct Csv<'a> {
    line: &'a [u8],
    pos: usize,
    done: bool,
}

impl<'a> Csv<'a> {
    fn new(line: &'a [u8]) -> Self {
        Csv {
            line,
            pos: 0,
            done: false,
        }
    }

    /// The next field into `tmp` (cut to fit); its length, or `Err` for a
    /// quote that never closes or text after a closing quote.
    fn next_field(&mut self, tmp: &mut [u8]) -> Option<Result<usize, BadQuote>> {
        if self.done {
            return None;
        }
        let mut n = 0;
        let mut put = |b: u8, n: &mut usize| {
            if let Some(d) = tmp.get_mut(*n) {
                *d = b;
                *n += 1;
            }
        };
        let rest = self.line.get(self.pos..).unwrap_or(&[]);
        if rest.first() == Some(&b'"') {
            let mut i = 1;
            loop {
                match rest.get(i) {
                    None => return Some(Err(BadQuote)),
                    Some(b'"') => {
                        if rest.get(i + 1) == Some(&b'"') {
                            put(b'"', &mut n);
                            i += 2;
                        } else {
                            i += 1;
                            break;
                        }
                    }
                    Some(&b) => {
                        put(b, &mut n);
                        i += 1;
                    }
                }
            }
            match rest.get(i) {
                None => self.done = true,
                Some(b',') => self.pos += i + 1,
                Some(_) => return Some(Err(BadQuote)),
            }
        } else {
            match rest.iter().position(|&b| b == b',') {
                Some(c) => {
                    for &b in rest.get(..c).unwrap_or(&[]) {
                        put(b, &mut n);
                    }
                    self.pos += c + 1;
                }
                None => {
                    for &b in rest {
                        put(b, &mut n);
                    }
                    self.done = true;
                }
            }
        }
        Some(Ok(n))
    }
}

/// Decimal degrees text to micro-degrees, within +-`limit` degrees.
fn degrees(s: &[u8], limit: i64) -> Option<i32> {
    let s = s.trim_ascii();
    let (neg, body) = match s.first() {
        Some(b'-') => (true, s.get(1..)?),
        Some(b'+') => (false, s.get(1..)?),
        _ => (false, s),
    };
    let mut whole: i64 = 0;
    let mut frac: i64 = 0;
    let mut fd = 0;
    let mut dot = false;
    let mut any = false;
    for &b in body {
        match b {
            b'0'..=b'9' => {
                any = true;
                let d = i64::from(b - b'0');
                if !dot {
                    whole = whole * 10 + d;
                    if whole > limit {
                        return None;
                    }
                } else if fd < 6 {
                    frac = frac * 10 + d;
                    fd += 1;
                }
            }
            b'.' if !dot => dot = true,
            _ => return None,
        }
    }
    if !any {
        return None;
    }
    while fd < 6 {
        frac *= 10;
        fd += 1;
    }
    let v = whole * 1_000_000 + frac;
    if v > limit * 1_000_000 {
        return None;
    }
    i32::try_from(if neg { -v } else { v }).ok()
}

/// A Maidenhead grid of 4 or 6 characters (upper or lower case)?
fn grid_ok(g: &[u8]) -> bool {
    let field = |b: &u8| (b'A'..=b'R').contains(&b.to_ascii_uppercase());
    let sq = |b: &u8| b.is_ascii_digit();
    let sub = |b: &u8| (b'A'..=b'X').contains(&b.to_ascii_uppercase());
    match g {
        [a, b, c, d] => field(a) && field(b) && sq(c) && sq(d),
        [a, b, c, d, e, f] => field(a) && field(b) && sq(c) && sq(d) && sub(e) && sub(f),
        _ => false,
    }
}

impl Columns {
    /// From a header line, if it is one (it names `reference`).
    fn from_header(line: &[u8]) -> Option<Columns> {
        let mut c = Columns {
            reference: NONE,
            name: NONE,
            location: NONE,
            grid: NONE,
            lat: NONE,
            lon: NONE,
        };
        let mut csv = Csv::new(line);
        let mut tmp = [0u8; 24];
        let mut i: u8 = 0;
        while let Some(f) = csv.next_field(&mut tmp) {
            let n = f.ok()?;
            let name = tmp.get(..n)?.trim_ascii();
            let is = |s: &[u8]| name.eq_ignore_ascii_case(s);
            if is(b"reference") {
                c.reference = i;
            } else if is(b"name") {
                c.name = i;
            } else if is(b"location") || is(b"locationDesc") {
                c.location = i;
            } else if is(b"grid") || (c.grid == NONE && (is(b"grid6") || is(b"grid4"))) {
                c.grid = i;
            } else if is(b"latitude") || is(b"lat") {
                c.lat = i;
            } else if is(b"longitude") || is(b"lon") {
                c.lon = i;
            }
            i = i.checked_add(1)?;
        }
        (c.reference != NONE).then_some(c)
    }

    /// A park line into a `Park`. `Ok(None)`: not a park line.
    fn parse(&self, line: &[u8]) -> Result<Option<Park>, ParkError> {
        let mut p = Park::default();
        let mut csv = Csv::new(line);
        let mut tmp = [0u8; 64];
        let mut i: u8 = 0;
        let (mut lat, mut lon): (Option<i32>, Option<i32>) = (None, None);
        let (mut lat_text, mut lon_text) = (false, false);
        let mut have_ref = false;
        let mut bad_grid = false;
        while let Some(f) = csv.next_field(&mut tmp) {
            let Ok(n) = f else {
                return if have_ref {
                    Err(ParkError::Malformed)
                } else {
                    Ok(None)
                };
            };
            let v = tmp.get(..n).unwrap_or(&[]).trim_ascii();
            if i == self.reference {
                match Ref::parse(v) {
                    Some(r) => {
                        p.reference = r;
                        have_ref = true;
                    }
                    None => return Ok(None),
                }
            } else if i == self.name {
                p.name.set(v);
            } else if i == self.location {
                p.location.set_upper(v);
            } else if i == self.grid {
                if v.is_empty() {
                    p.grid = Field::new();
                } else if grid_ok(v) {
                    // Field and square upper case, subsquare lower.
                    let mut g = [0u8; 6];
                    for (k, (d, s)) in g.iter_mut().zip(v).enumerate() {
                        *d = if k < 4 {
                            s.to_ascii_uppercase()
                        } else {
                            s.to_ascii_lowercase()
                        };
                    }
                    p.grid.set(g.get(..v.len()).unwrap_or(&[]));
                } else {
                    bad_grid = true;
                }
            } else if i == self.lat {
                lat_text = !v.is_empty();
                lat = degrees(v, 90);
            } else if i == self.lon {
                lon_text = !v.is_empty();
                lon = degrees(v, 180);
            }
            i = i.saturating_add(1);
        }
        if !have_ref {
            return Ok(None);
        }
        if bad_grid {
            return Err(ParkError::Malformed);
        }
        match (lat, lon, lat_text, lon_text) {
            (Some(a), Some(o), _, _) => {
                p.lat_e6 = a;
                p.lon_e6 = o;
                p.has_pos = true;
            }
            (_, _, false, false) => {}
            _ => return Err(ParkError::Malformed),
        }
        Ok(Some(p))
    }
}

/// The line starting at `off`: its content's length in `buf` (no `\r` or
/// `\n`) and where the next line starts. `Ok(None)` at the end.
fn line_at<S: Source>(
    src: &mut S,
    len: u32,
    off: u32,
    buf: &mut [u8],
) -> Result<Option<(usize, u32)>, ParkError> {
    if off >= len {
        return Ok(None);
    }
    let want = buf.len().min((len - off) as usize);
    let got = src
        .read_at(off, buf.get_mut(..want).ok_or(ParkError::Read)?)
        .map_err(|_| ParkError::Read)?;
    let got = got.min(want);
    let data = buf.get(..got).ok_or(ParkError::Read)?;
    let (mut content, next) = match data.iter().position(|&b| b == b'\n') {
        Some(nl) => (nl, off.saturating_add(nl as u32 + 1)),
        None if off as usize + got >= len as usize => (got, len),
        None => return Err(ParkError::LineTooLong),
    };
    if content > 0 && data.get(content - 1) == Some(&b'\r') {
        content -= 1;
    }
    Ok(Some((content, next)))
}

/// Where the first line starting at or after `mid` starts (`len` if none).
fn line_start_from<S: Source>(
    src: &mut S,
    len: u32,
    mid: u32,
    buf: &mut [u8],
) -> Result<u32, ParkError> {
    if mid == 0 {
        return Ok(0);
    }
    // The line holding byte mid-1 ends somewhere after it.
    match line_at(src, len, mid - 1, buf)? {
        Some((_, next)) => Ok(next),
        None => Ok(len),
    }
}

impl ParkFile {
    /// Open a file of `len` bytes: reads its first line for a header.
    pub fn open<S: Source>(src: &mut S, len: u32, buf: &mut [u8]) -> Result<ParkFile, ParkError> {
        if buf.len() < MIN_BUF {
            return Err(ParkError::BufTooSmall);
        }
        let cols = match line_at(src, len, 0, buf)? {
            Some((n, _)) => Columns::from_header(buf.get(..n).unwrap_or(&[])).unwrap_or_default(),
            None => Columns::default(),
        };
        Ok(ParkFile { len, cols })
    }

    pub fn len(&self) -> u32 {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// The first park at or after `off` (lines that are not parks
    /// skipped), stopping before `stop`: the park and where its line
    /// starts and the next begins.
    fn park_from<S: Source>(
        &self,
        src: &mut S,
        mut off: u32,
        stop: u32,
        buf: &mut [u8],
    ) -> Result<Option<(Park, u32, u32)>, ParkError> {
        while off < stop {
            let Some((n, next)) = line_at(src, self.len, off, buf)? else {
                return Ok(None);
            };
            if let Some(p) = self.cols.parse(buf.get(..n).unwrap_or(&[]))? {
                return Ok(Some((p, off, next)));
            }
            off = next;
        }
        Ok(None)
    }

    /// Where reading should start to find the first park not before `key`
    /// (in park order): a bisection over byte offsets, about 2 log2(size)
    /// reads.
    pub fn lower_bound<S: Source>(
        &self,
        src: &mut S,
        key: &Ref,
        buf: &mut [u8],
    ) -> Result<u32, ParkError> {
        // Every park starting before lo is < key; every park at or after
        // hi is >= key. Both are line starts (or the end).
        let (mut lo, mut hi) = (0u32, self.len);
        while lo < hi {
            let mid = lo + (hi - lo) / 2;
            let mut s = line_start_from(src, self.len, mid, buf)?;
            if s >= hi {
                s = lo;
            }
            match self.park_from(src, s, hi, buf)? {
                None => hi = s,
                Some((p, _start, next)) => {
                    if p.reference.order(key) == Ordering::Less {
                        lo = next;
                    } else {
                        hi = s;
                    }
                }
            }
        }
        Ok(lo)
    }

    /// The park at or after `off` and where the next one may start.
    pub fn next<S: Source>(
        &self,
        src: &mut S,
        off: u32,
        buf: &mut [u8],
    ) -> Result<Option<(Park, u32)>, ParkError> {
        Ok(self
            .park_from(src, off, self.len, buf)?
            .map(|(p, _, n)| (p, n)))
    }

    /// The park `key` (exactly, location included).
    pub fn find<S: Source>(
        &self,
        src: &mut S,
        key: &Ref,
        buf: &mut [u8],
    ) -> Result<Option<Park>, ParkError> {
        let off = self.lower_bound(src, key, buf)?;
        Ok(self
            .next(src, off, buf)?
            .map(|(p, _)| p)
            .filter(|p| p.reference == *key))
    }
}

/// Read the whole file: the number of parks, or the first fault and its
/// line number (from 1).
pub fn check<S: Source>(src: &mut S, len: u32, buf: &mut [u8]) -> Result<u32, (ParkError, u32)> {
    let pf = ParkFile::open(src, len, buf).map_err(|e| (e, 1))?;
    let mut off = 0;
    let mut line = 0u32;
    let mut count = 0u32;
    let mut prev: Option<Ref> = None;
    loop {
        line = line.saturating_add(1);
        let Some((n, next)) = line_at(src, len, off, buf).map_err(|e| (e, line))? else {
            return Ok(count);
        };
        let text = buf.get(..n).unwrap_or(&[]);
        match pf.cols.parse(text).map_err(|e| (e, line))? {
            Some(p) => {
                if let Some(q) = prev {
                    match q.order(&p.reference) {
                        Ordering::Less => {}
                        Ordering::Equal => return Err((ParkError::Duplicate, line)),
                        Ordering::Greater => return Err((ParkError::Unsorted, line)),
                    }
                }
                prev = Some(p.reference);
                count = count.saturating_add(1);
            }
            None => {
                // Only header, blank and comment lines before the first
                // park; after it, a line that is not a park is a fault
                // (a lookup could miss parks around it).
                let skippable = text.trim_ascii().is_empty() || text.first() == Some(&b'#');
                if prev.is_some() && !skippable {
                    return Err((ParkError::Malformed, line));
                }
            }
        }
        off = next;
    }
}
