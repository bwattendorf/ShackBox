//! Reading the spot list SOTA's API answers with.
//!
//! The answer is a JSON array of spots. The fields kept, as SOTA's public
//! API documentation names them (see `docs/PROVENANCE.md`): `id`,
//! `timeStamp`, `callsign` (who spotted), `activatorCallsign`,
//! `activatorName`, `associationCode`, `summitCode`, `frequency` (MHz,
//! text or number), `mode`, `comments`, `summitDetails`. Every other field
//! (`userID`, `highlightColor` and anything new) is skipped. Values of a
//! kind that is not expected read as empty; text longer than a field holds
//! is cut. Spots beyond the caller's room are counted, not stored.

use crate::json::{JsonError, Reader};
use crate::reference::SummitRef;
use crate::text::Text;

/// One spot from the list.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct ListedSpot {
    /// SOTA's spot number (0 if missing or not a number).
    pub id: u64,
    /// `timeStamp` as given ("2026-12-21T15:04:05", UTC).
    pub time: Text<19>,
    /// Who spotted (`callsign`).
    pub spotter: Text<15>,
    /// The activator (`activatorCallsign`).
    pub activator: Text<15>,
    /// `activatorName`.
    pub activator_name: Text<31>,
    /// `associationCode` ("W1").
    pub assoc: Text<8>,
    /// `summitCode` ("HA-001").
    pub summit_code: Text<8>,
    /// Frequency, Hz (0 if missing or not a frequency).
    pub freq_hz: u64,
    /// `mode`.
    pub mode: Text<7>,
    /// `comments`.
    pub comments: Text<63>,
    /// `summitDetails` (name and height as SOTA writes them).
    pub summit_details: Text<63>,
}

impl ListedSpot {
    /// The summit, if the two parts form a valid reference.
    pub fn summit(&self) -> Option<SummitRef> {
        SummitRef::from_parts(self.assoc.as_bytes(), self.summit_code.as_bytes()).ok()
    }

    /// The time stamp as seconds since 1970 (UTC), if it reads as
    /// `YYYY-MM-DDTHH:MM:SS` (anything after the seconds is ignored).
    pub fn time_utc(&self) -> Option<i64> {
        parse_time(self.time.as_bytes())
    }
}

/// What a list held.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct ListSummary {
    /// Spots stored in the caller's slots.
    pub count: usize,
    /// Array entries that were not spots (not an object, or no activator).
    pub skipped: usize,
    /// Spots that did not fit in the caller's slots.
    pub more: usize,
}

/// Parse "14.313" (MHz) into Hz: digits, an optional point and up to six
/// more digits (later ones are ignored but must be digits). `None` if it
/// is not that, or above 300 GHz.
pub fn parse_mhz(s: &[u8]) -> Option<u64> {
    let (int, frac) = match s.iter().position(|&b| b == b'.') {
        Some(p) => (s.get(..p)?, s.get(p + 1..)?),
        None => (s, &[][..]),
    };
    if int.is_empty()
        || int.len() > 6
        || !int.iter().all(u8::is_ascii_digit)
        || !frac.iter().all(u8::is_ascii_digit)
    {
        return None;
    }
    let mut hz = int
        .iter()
        .fold(0u64, |a, d| a * 10 + u64::from(d - b'0'))
        .checked_mul(1_000_000)?;
    let mut scale = 100_000u64;
    for d in frac.iter().take(6) {
        hz += u64::from(d - b'0') * scale;
        scale /= 10;
    }
    if hz > crate::spot::FREQ_MAX_HZ {
        return None;
    }
    Some(hz)
}

fn digits(s: &[u8]) -> Option<u64> {
    if s.is_empty() || s.len() > 19 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0u64, |a, d| a * 10 + u64::from(d - b'0')))
}

fn num_at(s: &[u8], a: usize, n: usize) -> Option<i64> {
    digits(s.get(a..a + n)?).map(|v| v as i64)
}

/// Days from 1970-01-01 to a civil date (proleptic Gregorian).
fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let mp = (m + 9) % 12;
    let doy = (153 * mp + 2) / 5 + d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146_097 + doe - 719_468
}

fn parse_time(s: &[u8]) -> Option<i64> {
    let sep = |i: usize, c: &[u8]| s.get(i).is_some_and(|b| c.contains(b));
    if !(sep(4, b"-") && sep(7, b"-") && sep(10, b"T ") && sep(13, b":") && sep(16, b":")) {
        return None;
    }
    let (y, mo, d) = (num_at(s, 0, 4)?, num_at(s, 5, 2)?, num_at(s, 8, 2)?);
    let (h, mi, se) = (num_at(s, 11, 2)?, num_at(s, 14, 2)?, num_at(s, 17, 2)?);
    if !(1..=12).contains(&mo) || !(1..=31).contains(&d) || h > 23 || mi > 59 || se > 60 {
        return None;
    }
    Some(days_from_civil(y, mo, d) * 86_400 + h * 3600 + mi * 60 + se)
}

fn text_into<const N: usize>(r: &mut Reader<'_>, t: &mut Text<N>) -> Result<(), JsonError> {
    t.clear();
    match r.peek() {
        Some(b'"') => r.string(&mut |b| {
            t.push(b);
        }),
        Some(b'{' | b'[') => r.skip(),
        _ => {
            // A number or true/false: keep its text; null stays empty.
            let s = r.scalar()?;
            if s != b"null" {
                for &b in s {
                    t.push(b);
                }
            }
            Ok(())
        }
    }
}

const KEY_MAX: usize = 24;

fn read_spot(r: &mut Reader<'_>, s: &mut ListedSpot) -> Result<(), JsonError> {
    r.expect(b'{')?;
    if r.eat(b'}') {
        return Ok(());
    }
    loop {
        let mut key: Text<KEY_MAX> = Text::new();
        r.string(&mut |b| {
            key.push(b);
        })?;
        r.expect(b':')?;
        let k = if key.cut() { &b""[..] } else { key.as_bytes() };
        match k {
            b"id" => {
                let mut t: Text<24> = Text::new();
                text_into(r, &mut t)?;
                s.id = digits(t.as_bytes()).unwrap_or(0);
            }
            b"timeStamp" => text_into(r, &mut s.time)?,
            b"callsign" => text_into(r, &mut s.spotter)?,
            b"activatorCallsign" => text_into(r, &mut s.activator)?,
            b"activatorName" => text_into(r, &mut s.activator_name)?,
            b"associationCode" => text_into(r, &mut s.assoc)?,
            b"summitCode" => text_into(r, &mut s.summit_code)?,
            b"frequency" => {
                let mut t: Text<24> = Text::new();
                text_into(r, &mut t)?;
                s.freq_hz = if t.cut() {
                    0
                } else {
                    parse_mhz(t.as_bytes()).unwrap_or(0)
                };
            }
            b"mode" => text_into(r, &mut s.mode)?,
            b"comments" => text_into(r, &mut s.comments)?,
            b"summitDetails" => text_into(r, &mut s.summit_details)?,
            _ => r.skip()?,
        }
        if r.eat(b',') {
            continue;
        }
        return r.expect(b'}');
    }
}

/// Read a whole spot list into `out` (oldest entries first as given).
/// An answer that is not a JSON array, or is broken part-way, is an error;
/// `out`'s first entries may then have been written.
pub fn read(json: &[u8], out: &mut [ListedSpot]) -> Result<ListSummary, JsonError> {
    let mut r = Reader::new(json);
    let mut sum = ListSummary::default();
    r.expect(b'[')?;
    if r.eat(b']') {
        return end(&mut r, sum);
    }
    loop {
        if r.peek() == Some(b'{') {
            let mut s = ListedSpot::default();
            read_spot(&mut r, &mut s)?;
            if s.activator.is_empty() {
                sum.skipped += 1;
            } else if let Some(slot) = out.get_mut(sum.count) {
                *slot = s;
                sum.count += 1;
            } else {
                sum.more += 1;
            }
        } else {
            r.skip()?;
            sum.skipped += 1;
        }
        if r.eat(b',') {
            continue;
        }
        r.expect(b']')?;
        return end(&mut r, sum);
    }
}

fn end(r: &mut Reader<'_>, sum: ListSummary) -> Result<ListSummary, JsonError> {
    match r.peek() {
        None => Ok(sum),
        Some(_) => Err(JsonError::Unexpected(r.pos())),
    }
}
