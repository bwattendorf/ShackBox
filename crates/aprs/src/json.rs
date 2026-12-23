//! The heard-station list as JSON for the radio's Wi-Fi page.
//!
//! ```text
//! {"now":5100,"own":{"lat":42.123456,"lon":-71.123456},"stations":[
//!  {"call":"W1AW","lat":41.714775,"lon":-72.727260,"sym":"/>","age":12,
//!   "spd":35,"crs":90,"cmt":"Mobile","obj":false}, ...]}
//! ```
//!
//! `spd` is tenths of a knot and `crs` degrees true; `cmt` is the
//! packet's comment (printable ASCII, at most 40 bytes); all three are left out
//! when the station did not send them. `own` is left out without a position. The
//! output is always complete, valid JSON: stations that do not fit in the
//! buffer are left out (newest first, and the list stops at the first that
//! does not fit, so the freshest are kept), never half
//! written. Integers only, no floats.

use crate::ax25::SliceWriter;
use crate::stations::{Station, Table, MAX_STATIONS};
use core::fmt::Write;

/// A microdegree value as a decimal number with six places.
fn e6(w: &mut impl Write, v: i64) {
    let a = v.unsigned_abs();
    let _ = write!(
        w,
        "{}{}.{:06}",
        if v < 0 { "-" } else { "" },
        a / 1_000_000,
        a % 1_000_000
    );
}

/// A JSON string body: quotes, backslashes and anything outside printable
/// ASCII are escaped.
fn text(w: &mut impl Write, s: &[u8]) {
    for &b in s {
        let _ = match b {
            b'"' => w.write_str("\\\""),
            b'\\' => w.write_str("\\\\"),
            0x20..=0x7E => w.write_char(b as char),
            _ => write!(w, "\\u{:04x}", b),
        };
    }
}

fn station(w: &mut impl Write, s: &Station, now: u32) {
    let _ = w.write_str("{\"call\":\"");
    text(w, s.name());
    let _ = w.write_str("\",\"lat\":");
    e6(w, (s.pos.lat * 1e6) as i64);
    let _ = w.write_str(",\"lon\":");
    e6(w, (s.pos.lon * 1e6) as i64);
    let _ = w.write_str(",\"sym\":\"");
    text(w, &[s.pos.symbol_table, s.pos.symbol_code]);
    let _ = write!(w, "\",\"age\":{}", now.saturating_sub(s.heard));
    if let Some(k) = s.pos.speed_knots {
        let _ = write!(w, ",\"spd\":{}", (k * 10.0).clamp(0.0, 65_535.0) as u32);
    }
    if let Some(c) = s.pos.course {
        let _ = write!(w, ",\"crs\":{}", c);
    }
    if !s.comment().is_empty() {
        let _ = w.write_str(",\"cmt\":\"");
        text(w, s.comment());
        let _ = w.write_str("\"");
    }
    let _ = write!(w, ",\"obj\":{}}}", s.is_object);
}

/// Write the list; returns the length. 0 if even the empty list does not fit.
/// `own` is your position in microdegrees.
pub fn stations_json(table: &Table, now: u32, own: Option<(i32, i32)>, out: &mut [u8]) -> usize {
    const TAIL: &str = "]}";
    // The head is built whole first: a cut-off head would not be JSON.
    let mut head = [0u8; 120];
    let mut h = SliceWriter::new(&mut head);
    let _ = write!(h, "{{\"now\":{now}");
    if let Some((la, lo)) = own {
        let _ = h.write_str(",\"own\":{\"lat\":");
        e6(&mut h, i64::from(la));
        let _ = h.write_str(",\"lon\":");
        e6(&mut h, i64::from(lo));
        let _ = h.write_str("}");
    }
    let _ = h.write_str(",\"stations\":[");
    let head_len = h.len;
    if head_len >= head.len() || head_len + TAIL.len() > out.len() {
        return 0;
    }
    let mut w = SliceWriter::new(out);
    w.buf[..head_len].copy_from_slice(&head[..head_len]);
    w.len = head_len;
    // Newest first, by index into the table.
    let mut order = [0u16; MAX_STATIONS];
    let mut n = 0;
    for (i, _) in table.iter().enumerate() {
        order[n] = i as u16;
        n += 1;
    }
    let heard = |i: u16| table.nth(i as usize).map_or(0, |s| s.heard);
    // Insertion sort, newest first (the table is small).
    for k in 1..n {
        let mut j = k;
        while j > 0 && heard(order[j]) > heard(order[j - 1]) {
            order.swap(j, j - 1);
            j -= 1;
        }
    }
    let mut first = true;
    for &i in &order[..n] {
        let Some(s) = table.nth(i as usize) else {
            continue;
        };
        let mut tmp = [0u8; 320];
        let mut t = SliceWriter::new(&mut tmp);
        station(&mut t, s, now);
        let len = t.len;
        // A station that overflowed the scratch is incomplete. The list
        // stops at the first one that does not fit, so what is kept is
        // always the newest ones.
        let comma = usize::from(!first);
        if len >= 320 || w.len + comma + len + TAIL.len() > w.buf.len() {
            break;
        }
        if !first {
            let _ = w.write_str(",");
        }
        w.buf[w.len..w.len + len].copy_from_slice(&tmp[..len]);
        w.len += len;
        first = false;
    }
    let _ = w.write_str(TAIL);
    w.len
}
