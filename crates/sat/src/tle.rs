//! Two-line element sets (TLEs) and the card file that holds several.
//!
//! Format: the NORAD two-line element set as published by CelesTrak and
//! Space-Track (columns as described in Spacetrack Report #3 and on
//! CelesTrak's "NORAD Two-Line Element Set Format" page). Each line is 69
//! characters; column 69 is a checksum: the sum of all digits on the line,
//! plus one for each minus sign, modulo 10.
//!
//! Only the fields SGP4 needs are kept, plus the name and catalog number
//! for the screen. Catalog numbers may be in the Alpha-5 form (a letter
//! A-Z without I and O in front of four digits, A0000 = 100000).

use crate::time::days_from_civil;

/// Longest satellite name kept (CelesTrak names are at most 24 characters).
pub const NAME_LEN: usize = 24;

/// What was wrong with a TLE.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TleError {
    /// A line shorter than 69 characters (after trailing spaces/CR).
    TooShort,
    /// Line 1 does not start with "1 " or line 2 with "2 ".
    LineNumber,
    /// The column-69 checksum does not match.
    Checksum,
    /// The catalog numbers on the two lines differ.
    CatalogMismatch,
    /// A field that must be a number is not one.
    BadField,
    /// A value out of its physical range (eccentricity >= 1, mean motion
    /// <= 0, inclination outside 0..180 degrees and the like).
    OutOfRange,
    /// Not ASCII.
    NotAscii,
}

/// One element set, in the units the TLE uses.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Tle {
    /// Name from the title line, space padded at the end; all spaces if none.
    pub name: [u8; NAME_LEN],
    pub catalog: u32,
    /// Epoch, days since 1970-01-01 00:00 UTC (fractional).
    pub epoch_unix_days: f64,
    /// Epoch year (four digits) and day of year (1.0 = Jan 1 00:00).
    pub epoch_year: u16,
    pub epoch_day: f64,
    /// First derivative of mean motion / 2, rev/day^2 (not used by SGP4).
    pub ndot: f64,
    /// Second derivative / 6, rev/day^3 (not used by SGP4).
    pub nddot: f64,
    /// B* drag term, 1/earth radii.
    pub bstar: f64,
    pub incl_deg: f64,
    pub raan_deg: f64,
    pub ecc: f64,
    pub argp_deg: f64,
    pub mean_anomaly_deg: f64,
    /// Mean motion, revolutions per day.
    pub mean_motion: f64,
    pub rev_number: u32,
}

impl Tle {
    /// The name as text, trailing spaces removed ("" if none).
    pub fn name_str(&self) -> &str {
        let n = self
            .name
            .iter()
            .rposition(|&c| c != b' ')
            .map_or(0, |i| i + 1);
        core::str::from_utf8(&self.name[..n]).unwrap_or("")
    }

    /// Parse lines 1 and 2, checking both checksums.
    pub fn parse(line1: &str, line2: &str) -> Result<Tle, TleError> {
        Self::parse_opts(None, line1, line2, true)
    }

    /// Parse with an optional title line. `check_sum` false skips the
    /// column-69 checksums (some published test sets have edited lines).
    pub fn parse_opts(
        title: Option<&str>,
        line1: &str,
        line2: &str,
        check_sum: bool,
    ) -> Result<Tle, TleError> {
        let l1 = trim_end(line1).as_bytes();
        let l2 = trim_end(line2).as_bytes();
        if !l1.is_ascii() || !l2.is_ascii() {
            return Err(TleError::NotAscii);
        }
        if l1.len() < 68 || l2.len() < 68 {
            return Err(TleError::TooShort);
        }
        if l1[0] != b'1' || l1[1] != b' ' || l2[0] != b'2' || l2[1] != b' ' {
            return Err(TleError::LineNumber);
        }
        if check_sum {
            if l1.len() < 69 || l2.len() < 69 {
                return Err(TleError::TooShort);
            }
            if checksum(&l1[..68]) != digit(l1[68])? || checksum(&l2[..68]) != digit(l2[68])? {
                return Err(TleError::Checksum);
            }
        }
        let cat1 = catalog(&l1[2..7])?;
        let cat2 = catalog(&l2[2..7])?;
        if cat1 != cat2 {
            return Err(TleError::CatalogMismatch);
        }
        // Line 1.
        let yy = int(&l1[18..20])?;
        let epoch_day = float(&l1[20..32])?;
        let ndot = float(&l1[33..43])?;
        let nddot = implied(&l1[44..52])?;
        let bstar = implied(&l1[53..61])?;
        // Line 2.
        let incl_deg = float(&l2[8..16])?;
        let raan_deg = float(&l2[17..25])?;
        let ecc = implied_fraction(&l2[26..33])?;
        let argp_deg = float(&l2[34..42])?;
        let mean_anomaly_deg = float(&l2[43..51])?;
        let mean_motion = float(&l2[52..63])?;
        let rev_number = if l2.len() >= 68 {
            int(&l2[63..68])
                .ok()
                .and_then(|v| u32::try_from(v).ok())
                .unwrap_or(0)
        } else {
            0
        };

        // Two-digit years: 57..99 are 1957..1999, 00..56 are 2000..2056.
        if !(0..=99).contains(&yy) {
            return Err(TleError::BadField);
        }
        let year = if yy < 57 { 2000 + yy } else { 1900 + yy };
        if !(1.0..367.0).contains(&epoch_day)
            || !(0.0..=180.0).contains(&incl_deg)
            || !(0.0..=360.0).contains(&raan_deg)
            || !(0.0..=360.0).contains(&argp_deg)
            || !(0.0..=360.0).contains(&mean_anomaly_deg)
            || !(0.0..1.0).contains(&ecc)
            || mean_motion <= 0.0
            || !mean_motion.is_finite()
        {
            return Err(TleError::OutOfRange);
        }
        let epoch_unix_days = f64::from(days_from_civil(year as i32, 1, 1)) + epoch_day - 1.0;

        let mut name = [b' '; NAME_LEN];
        if let Some(t) = title {
            let t = trim_end(t);
            // CelesTrak's 3LE form puts "0 " before the name.
            let t = t.strip_prefix("0 ").unwrap_or(t).trim();
            for (d, s) in name.iter_mut().zip(t.bytes()) {
                *d = if (0x20..0x7f).contains(&s) { s } else { b'?' };
            }
        }
        Ok(Tle {
            name,
            catalog: cat1,
            epoch_unix_days,
            epoch_year: year as u16,
            epoch_day,
            ndot,
            nddot,
            bstar,
            incl_deg,
            raan_deg,
            ecc,
            argp_deg,
            mean_anomaly_deg,
            mean_motion,
            rev_number,
        })
    }
}

/// Column-69 checksum of the first 68 characters.
pub fn checksum(line: &[u8]) -> u8 {
    let mut s: u32 = 0;
    for &c in line {
        match c {
            b'0'..=b'9' => s += u32::from(c - b'0'),
            b'-' => s += 1,
            _ => {}
        }
    }
    (s % 10) as u8
}

fn trim_end(s: &str) -> &str {
    s.trim_end_matches(['\r', '\n', ' ', '\t'])
}

fn digit(c: u8) -> Result<u8, TleError> {
    if c.is_ascii_digit() {
        Ok(c - b'0')
    } else {
        Err(TleError::BadField)
    }
}

fn text(f: &[u8]) -> Result<&str, TleError> {
    core::str::from_utf8(f)
        .map(str::trim)
        .map_err(|_| TleError::NotAscii)
}

fn int(f: &[u8]) -> Result<i64, TleError> {
    let t = text(f)?;
    if t.is_empty() {
        return Ok(0);
    }
    t.parse::<i64>().map_err(|_| TleError::BadField)
}

fn float(f: &[u8]) -> Result<f64, TleError> {
    let t = text(f)?;
    if t.is_empty() || t.contains(' ') {
        return Err(TleError::BadField);
    }
    // Only plain decimal forms ("-.00000084", "15.5", "+.1") are TLE fields.
    if !t
        .bytes()
        .all(|c| c.is_ascii_digit() || c == b'.' || c == b'-' || c == b'+')
    {
        return Err(TleError::BadField);
    }
    t.parse::<f64>().map_err(|_| TleError::BadField)
}

/// Catalog number: five digits, or Alpha-5 (letter then four digits).
fn catalog(f: &[u8]) -> Result<u32, TleError> {
    let t = text(f)?;
    let b = t.as_bytes();
    match b.first() {
        Some(&c) if c.is_ascii_uppercase() && b.len() == 5 => {
            if c == b'I' || c == b'O' {
                return Err(TleError::BadField);
            }
            // A=10 ... H=17, J=18 ... N=22, P=23 ... Z=33.
            let mut v = u32::from(c - b'A') + 10;
            if c > b'I' {
                v -= 1;
            }
            if c > b'O' {
                v -= 1;
            }
            let rest = int(&b[1..])?;
            if !(0..10000).contains(&rest) {
                return Err(TleError::BadField);
            }
            Ok(v * 10000 + rest as u32)
        }
        _ => {
            let n = int(b)?;
            if !(0..100000).contains(&n) {
                return Err(TleError::BadField);
            }
            Ok(n as u32)
        }
    }
}

/// Assumed-decimal value with exponent: " 12345-3" = 0.12345e-3, "-11606-4".
fn implied(f: &[u8]) -> Result<f64, TleError> {
    let t = text(f)?;
    if t.is_empty() {
        return Ok(0.0);
    }
    let b = t.as_bytes();
    let (sign, rest) = match b[0] {
        b'-' => (-1.0, &b[1..]),
        b'+' => (1.0, &b[1..]),
        _ => (1.0, b),
    };
    // Mantissa digits, an exponent sign (+, - or a space), one exponent digit.
    if rest.len() < 3 {
        return Err(TleError::BadField);
    }
    let (mant, exp) = rest.split_at(rest.len() - 2);
    let es = match exp[0] {
        b'-' => -1,
        b'+' | b' ' => 1,
        _ => return Err(TleError::BadField),
    };
    let e = es * i32::from(digit(exp[1])?);
    if !mant.iter().all(u8::is_ascii_digit) {
        return Err(TleError::BadField);
    }
    let m: f64 = text(mant)?
        .parse::<u32>()
        .map_err(|_| TleError::BadField)?
        .into();
    let scale = libm::pow(10.0, mant.len() as f64);
    Ok(sign * m / scale * libm::pow(10.0, f64::from(e)))
}

/// "0030035" = 0.0030035.
fn implied_fraction(f: &[u8]) -> Result<f64, TleError> {
    let t = text(f)?;
    if t.is_empty() || !t.bytes().all(|c| c.is_ascii_digit()) {
        return Err(TleError::BadField);
    }
    let m: f64 = t.parse::<u32>().map_err(|_| TleError::BadField)?.into();
    Ok(m / libm::pow(10.0, t.len() as f64))
}

/// One entry found in a card file: the element set, or the error and the
/// (1-based) line number where the entry started.
#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Entry {
    Ok(Tle),
    Err { line: u32, error: TleError },
}

/// Reads a text file of element sets, the form CelesTrak serves
/// ("3LE": a name line, then lines 1 and 2; names optional).
///
/// Blank lines and lines starting with `#` are skipped. A line that is
/// neither a "1 " nor a "2 " line is taken as the name of the next set.
/// A broken set is reported and reading carries on with the next.
pub struct CardFile<'a> {
    lines: core::str::Lines<'a>,
    line_no: u32,
    check_sum: bool,
    /// A line read ahead that starts the next entry, and its number.
    pending: Option<(&'a str, u32)>,
}

impl<'a> CardFile<'a> {
    pub fn new(text: &'a str) -> Self {
        CardFile {
            lines: text.lines(),
            line_no: 0,
            check_sum: true,
            pending: None,
        }
    }

    /// Accept sets whose checksums do not match (test data only).
    pub fn without_checksums(mut self) -> Self {
        self.check_sum = false;
        self
    }

    fn next_line(&mut self) -> Option<&'a str> {
        if let Some((l, n)) = self.pending.take() {
            self.line_no = n;
            return Some(l);
        }
        loop {
            let l = self.lines.next()?;
            self.line_no += 1;
            let t = l.trim();
            if t.is_empty() || t.starts_with('#') {
                continue;
            }
            return Some(l);
        }
    }
}

impl<'a> Iterator for CardFile<'a> {
    type Item = Entry;

    fn next(&mut self) -> Option<Entry> {
        let mut title = None;
        let mut first = self.next_line()?;
        let mut start = self.line_no;
        if !first.starts_with("1 ") {
            if first.starts_with("2 ") {
                return Some(Entry::Err {
                    line: start,
                    error: TleError::LineNumber,
                });
            }
            title = Some(first);
            first = match self.next_line() {
                Some(l) => l,
                None => {
                    return Some(Entry::Err {
                        line: start,
                        error: TleError::LineNumber,
                    })
                }
            };
            start = self.line_no;
            if !first.starts_with("1 ") {
                // Perhaps a name line: let it start the next entry.
                self.pending = Some((first, self.line_no));
                return Some(Entry::Err {
                    line: start,
                    error: TleError::LineNumber,
                });
            }
        }
        let Some(second) = self.next_line() else {
            return Some(Entry::Err {
                line: start,
                error: TleError::LineNumber,
            });
        };
        if !second.starts_with("2 ") {
            // A broken entry: do not let it swallow the next one's lines.
            self.pending = Some((second, self.line_no));
            return Some(Entry::Err {
                line: start,
                error: TleError::LineNumber,
            });
        }
        // Lines in the test sets carry extra columns after 69 (times):
        // TLE fields stop at 69, so cut there.
        let cut = |s: &'a str| -> &'a str {
            let s = trim_end(s);
            if s.len() > 69 && s.is_char_boundary(69) {
                &s[..69]
            } else {
                s
            }
        };
        Some(
            match Tle::parse_opts(title, cut(first), cut(second), self.check_sum) {
                Ok(t) => Entry::Ok(t),
                Err(error) => Entry::Err { line: start, error },
            },
        )
    }
}
