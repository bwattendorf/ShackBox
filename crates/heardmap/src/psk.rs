//! Read a PSKReporter retrieve answer (XML) into map spots.
//!
//! The answer is an XML document with `<receptionReport .../>` elements.
//! We scan for each element and read its attributes:
//! `receiverCallsign`, `receiverLocator` (grid), `senderCallsign`,
//! `frequency` (Hz), `flowStartSeconds` (unix seconds), `mode`, `sNR`.
//! Attribute order is not assumed, missing ones are tolerated, and a spot
//! with no usable grid is skipped. The scan only moves forward, so no
//! input can make it loop; a truncated or malformed element simply ends
//! the scan with whatever was read so far.

use crate::jsonrow::{parse_i64, parse_u64};
use crate::spot::{Collector, Raw, Source};

const TAG: &[u8] = b"<receptionReport";

/// Parse `body` and place spots into `c`. Returns the number of
/// `receptionReport` elements seen.
pub fn parse(body: &[u8], c: &mut Collector<'_>) -> usize {
    let mut seen = 0;
    let mut p = 0usize;
    while let Some(off) = find(body, p, TAG) {
        let start = off + TAG.len();
        // The byte after the tag name must end it, so `<receptionReports>`
        // (the container) is not mistaken for a `<receptionReport` element.
        match body.get(start) {
            Some(b' ' | b'\t' | b'\r' | b'\n' | b'/' | b'>') => {}
            _ => {
                p = off + 1;
                continue;
            }
        }
        // The element runs to the next '>'.
        let end = match find_byte(body, start, b'>') {
            Some(e) => e,
            None => break, // truncated: stop
        };
        let attrs = body.get(start..end).unwrap_or(&[]);
        seen += 1;
        read_element(attrs, c);
        p = end + 1;
    }
    seen
}

fn read_element(attrs: &[u8], c: &mut Collector<'_>) {
    let mut call: &[u8] = &[];
    let mut grid: &[u8] = &[];
    let mut freq: u64 = 0;
    let mut t: Option<i64> = None;
    let mut snr: Option<i16> = None;

    let mut q = 0usize;
    while let Some((name, value, np)) = next_attr(attrs, q) {
        match name {
            b"receiverCallsign" => call = value,
            b"receiverLocator" => grid = value,
            b"frequency" => freq = parse_u64(value).unwrap_or(0),
            b"flowStartSeconds" => t = parse_i64(value),
            b"sNR" => snr = parse_i64(value).and_then(|v| i16::try_from(v).ok()),
            _ => {}
        }
        if np <= q {
            break;
        }
        q = np;
    }

    c.add(Raw {
        call,
        grid,
        freq_hz: freq,
        time_utc: t,
        snr_db: snr,
        band: 0,
        source: Source::PskReporter,
    });
}

/// The next `name="value"` attribute at or after `from`: the name, the
/// value (quotes stripped, not unescaped), and the offset after it.
fn next_attr(b: &[u8], from: usize) -> Option<(&[u8], &[u8], usize)> {
    let mut p = from;
    // skip to the start of a name (a letter)
    while let Some(&c) = b.get(p) {
        if c.is_ascii_alphabetic() {
            break;
        }
        p += 1;
    }
    let ns = p;
    while let Some(&c) = b.get(p) {
        if c == b'=' || c.is_ascii_whitespace() {
            break;
        }
        p += 1;
    }
    let name = b.get(ns..p)?;
    if name.is_empty() {
        return None;
    }
    // whitespace then '='
    while matches!(b.get(p), Some(c) if c.is_ascii_whitespace()) {
        p += 1;
    }
    if b.get(p) != Some(&b'=') {
        return None;
    }
    p += 1;
    while matches!(b.get(p), Some(c) if c.is_ascii_whitespace()) {
        p += 1;
    }
    let quote = match b.get(p) {
        Some(&q @ (b'"' | b'\'')) => q,
        _ => return None,
    };
    p += 1;
    let vs = p;
    while let Some(&c) = b.get(p) {
        if c == quote {
            break;
        }
        p += 1;
    }
    let value = b.get(vs..p)?;
    if b.get(p) != Some(&quote) {
        return None; // unterminated
    }
    Some((name, value, p + 1))
}

/// First offset of `needle` in `hay` at or after `from`.
fn find(hay: &[u8], from: usize, needle: &[u8]) -> Option<usize> {
    if needle.is_empty() || from > hay.len() {
        return None;
    }
    let last = hay.len().checked_sub(needle.len())?;
    let mut i = from;
    while i <= last {
        if hay.get(i..i + needle.len()) == Some(needle) {
            return Some(i);
        }
        i += 1;
    }
    None
}

fn find_byte(hay: &[u8], from: usize, b: u8) -> Option<usize> {
    let mut i = from;
    while let Some(&c) = hay.get(i) {
        if c == b {
            return Some(i);
        }
        i += 1;
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::spot::Spot;

    // Hand-written sample (made-up spots; W1BAW is the call we queried).
    const SAMPLE: &[u8] = br#"<?xml version="1.0"?>
<receptionReports>
<receptionReport receiverCallsign="K1ABC" receiverLocator="FN42" senderCallsign="W1BAW" frequency="14074000" flowStartSeconds="1766412000" mode="FT8" sNR="-3"/>
<receptionReport senderCallsign="W1BAW" receiverLocator="JO31" receiverCallsign="DL1XYZ" sNR="-15" flowStartSeconds="1766412300" mode="FT8" frequency="14074500"/>
<receptionReport receiverCallsign="NOGRIDSTN" senderCallsign="W1BAW" frequency="14074000" flowStartSeconds="1766412100" mode="FT8"/>
</receptionReports>
"#;

    #[test]
    fn reads_sample_newest_first() {
        let mut buf = [Spot::blank(); 16];
        let mut c = Collector::new(&mut buf, 42_000_000, -72_000_000, 1_766_413_000, 0);
        let seen = parse(SAMPLE, &mut c);
        assert_eq!(seen, 3);
        // Third has no locator -> dropped; two placed, newest first.
        assert_eq!(c.len(), 2);
        assert_eq!(buf[0].time_utc, 1_766_412_300);
        assert_eq!(buf[0].call(), b"DL1XYZ");
        assert_eq!(buf[0].snr_db, -15);
        assert_eq!(buf[0].source, Source::PskReporter as u8);
        assert_eq!(buf[1].freq_hz, 14_074_000);
        assert!(buf[0].dist_m > 0);
    }

    #[test]
    fn truncated_element_stops_cleanly() {
        let body = br#"<receptionReport receiverCallsign="K1ABC" receiverLocator="FN42" flowStartSeconds="100"/>
<receptionReport receiverCallsign="K2DEF" receiverLocator="EM10" flowStartSeconds="200"#; // no closing >
        let mut buf = [Spot::blank(); 8];
        let mut c = Collector::new(&mut buf, 0, 0, 1000, 0);
        parse(body, &mut c);
        // Only the first, complete element is placed.
        assert_eq!(c.len(), 1);
        assert_eq!(buf[0].time_utc, 100);
    }

    #[test]
    fn no_reports_is_fine() {
        let mut buf = [Spot::blank(); 4];
        let mut c = Collector::new(&mut buf, 0, 0, 0, 0);
        assert_eq!(parse(b"<receptionReports></receptionReports>", &mut c), 0);
        assert_eq!(c.len(), 0);
    }
}
