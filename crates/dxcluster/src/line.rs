//! Parsing one line of a DX cluster stream.
//!
//! The cluster sends CR/LF-terminated lines. A line is one of:
//!
//! - `DX de <spotter>:  <freq_kHz>  <dx>  <comment ...>  [HHMMZ]` — a spot;
//! - `WWV de <call> <<hour>> :  SFI=.., A=.., K=.., ...` — WWV indices;
//! - `WCY de <call> <<hour>> :  K=.. .. A=.. R=.. SFI=.. ...` — WCY indices;
//! - `To ALL de <call>: <text>` (or `To LOCAL de ...`) — an announcement;
//! - anything else (login prompts, menus, chatter) — ignored.
//!
//! Frequencies on a cluster are in kHz; they are kept here in Hz. The
//! parser reads only what it is sure of: a malformed or truncated line
//! becomes [`Line::Ignore`] (or, for a solar line, a [`Solar`] with the
//! fields it could read), never a panic.

use crate::mode::ModeClass;
use crate::{band, Buf, ANNOUNCE_LEN, CALL_LEN, COMMENT_LEN};

/// A spotted station.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Spot {
    /// The station spotted.
    pub dx: Buf<CALL_LEN>,
    /// Who reported it.
    pub spotter: Buf<CALL_LEN>,
    /// Frequency in Hz (from the line's kHz).
    pub freq_hz: u32,
    /// The free-text comment (mode, signal report, grid ...).
    pub comment: Buf<COMMENT_LEN>,
    /// Mode class read from the comment, or [`ModeClass::Unknown`].
    pub mode: ModeClass,
    /// Band index ([`band`]) of the frequency, or `None` if out of band.
    pub band: Option<u8>,
    /// Minutes since 00:00 UTC from the line's `HHMMZ`, or -1 if absent.
    pub utc_min: i16,
}

/// Solar indices from a WWV or WCY line. An absent field is -1.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Solar {
    /// Solar flux index.
    pub sfi: i16,
    /// A index.
    pub a: i16,
    /// K index.
    pub k: i16,
    /// R (sunspot number); WCY only.
    pub r: i16,
    /// Hour (UTC) from the `<hour>` field, or -1.
    pub utc_hour: i16,
}

impl Solar {
    const EMPTY: Solar = Solar {
        sfi: -1,
        a: -1,
        k: -1,
        r: -1,
        utc_hour: -1,
    };
}

/// An announcement to all (or local) users.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Announce {
    /// Who sent it.
    pub from: Buf<CALL_LEN>,
    /// The text.
    pub text: Buf<ANNOUNCE_LEN>,
}

/// One parsed line.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Line {
    /// A DX spot.
    Spot(Spot),
    /// WWV solar indices.
    Wwv(Solar),
    /// WCY solar indices.
    Wcy(Solar),
    /// An announcement.
    Announce(Announce),
    /// A login prompt, menu, chatter or anything unrecognised.
    Ignore,
}

fn is_space(b: u8) -> bool {
    b == b' ' || b == b'\t' || b == b'\r' || b == b'\n'
}

fn trim(b: &[u8]) -> &[u8] {
    let start = b.iter().position(|&c| !is_space(c)).unwrap_or(b.len());
    let end = b
        .iter()
        .rposition(|&c| !is_space(c))
        .map_or(start, |i| i + 1);
    b.get(start..end).unwrap_or(&[])
}

/// If `b` starts with `prefix` (case-insensitive), the rest after it.
fn starts_ci<'a>(b: &'a [u8], prefix: &[u8]) -> Option<&'a [u8]> {
    if b.len() >= prefix.len() && b.get(..prefix.len())?.eq_ignore_ascii_case(prefix) {
        b.get(prefix.len()..)
    } else {
        None
    }
}

/// The index in `hay` just after the first case-insensitive match of
/// `needle`, or `None`.
fn find_ci_after(hay: &[u8], needle: &[u8]) -> Option<usize> {
    if needle.is_empty() || hay.len() < needle.len() {
        return None;
    }
    for i in 0..=hay.len() - needle.len() {
        if hay.get(i..i + needle.len())?.eq_ignore_ascii_case(needle) {
            return Some(i + needle.len());
        }
    }
    None
}

/// Parse a kHz frequency token ("14074.0", "7001.5", "144174.000") to Hz.
/// Up to three fractional digits are kept (the rest ignored). `None` if
/// it is not a number or overflows a `u32` of Hz.
fn parse_freq_khz(tok: &[u8]) -> Option<u32> {
    let mut parts = tok.splitn(2, |&b| b == b'.');
    let int_part = parts.next()?;
    let frac_part = parts.next().unwrap_or(b"");
    if int_part.is_empty() || int_part.len() > 7 || !int_part.iter().all(u8::is_ascii_digit) {
        return None;
    }
    if !frac_part.is_empty() && !frac_part.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let khz = int_part
        .iter()
        .try_fold(0u32, |n, &b| n.checked_mul(10)?.checked_add((b - b'0') as u32))?;
    let hz = khz.checked_mul(1000)?;
    // Up to three fractional digits -> Hz within a kHz (".5" = 500 Hz).
    let mut frac = 0u32;
    let mut scale = 100u32;
    for &d in frac_part.iter().take(3) {
        frac += (d - b'0') as u32 * scale;
        scale /= 10;
    }
    hz.checked_add(frac)
}

/// Parse the leading run of digits of `tok` as a non-negative integer,
/// capped at 32767. `None` if it does not start with a digit.
fn parse_leading_int(tok: &[u8]) -> Option<i16> {
    let digits = tok
        .iter()
        .take_while(|b| b.is_ascii_digit())
        .count();
    if digits == 0 {
        return None;
    }
    let mut n: i32 = 0;
    for &b in tok.iter().take(digits) {
        n = n.saturating_mul(10).saturating_add((b - b'0') as i32);
        if n > 32767 {
            return Some(32767);
        }
    }
    Some(n as i16)
}

/// `HHMMZ` -> minutes since midnight, or `None`.
fn parse_hhmmz(tok: &[u8]) -> Option<i16> {
    if tok.len() != 5 {
        return None;
    }
    let digits = tok.get(..4)?;
    let z = *tok.get(4)?;
    if !(z == b'Z' || z == b'z') || !digits.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let hh = (digits.first()? - b'0') as i16 * 10 + (digits.get(1)? - b'0') as i16;
    let mm = (digits.get(2)? - b'0') as i16 * 10 + (digits.get(3)? - b'0') as i16;
    if hh < 24 && mm < 60 {
        Some(hh * 60 + mm)
    } else {
        None
    }
}

/// Token spans (start, end) of `b`, split on whitespace, up to `MAX`.
const MAX_TOKENS: usize = 24;
fn tokens(b: &[u8]) -> ([(usize, usize); MAX_TOKENS], usize) {
    let mut out = [(0usize, 0usize); MAX_TOKENS];
    let mut n = 0;
    let mut i = 0;
    while i < b.len() && n < MAX_TOKENS {
        // skip spaces
        while i < b.len() && b.get(i).copied().is_some_and(is_space) {
            i += 1;
        }
        if i >= b.len() {
            break;
        }
        let start = i;
        while i < b.len() && !b.get(i).copied().is_some_and(is_space) {
            i += 1;
        }
        if let Some(slot) = out.get_mut(n) {
            *slot = (start, i);
        }
        n += 1;
    }
    (out, n)
}

/// Parse `rest`, the text after "DX de ".
fn parse_spot(rest: &[u8]) -> Line {
    let colon = match rest.iter().position(|&c| c == b':') {
        Some(c) => c,
        None => return Line::Ignore,
    };
    let spotter = trim(rest.get(..colon).unwrap_or(&[]));
    if spotter.is_empty() {
        return Line::Ignore;
    }
    let after = rest.get(colon + 1..).unwrap_or(&[]);
    let (tok, n) = tokens(after);
    if n < 2 {
        return Line::Ignore;
    }
    let slice = |i: usize| -> &[u8] {
        tok.get(i)
            .and_then(|&(s, e)| after.get(s..e))
            .unwrap_or(&[])
    };
    let freq_hz = match parse_freq_khz(slice(0)) {
        Some(f) => f,
        None => return Line::Ignore,
    };
    let dx = slice(1);
    if dx.is_empty() {
        return Line::Ignore;
    }

    // Comment: everything after the DX call, up to a trailing HHMMZ token.
    let mut utc_min: i16 = -1;
    let mut comment_end = after.len();
    let mut comment_start = after.len();
    if let Some(&(s, _)) = tok.get(2) {
        comment_start = s;
    }
    // A time token is looked for from the end.
    for i in (2..n).rev() {
        let t = slice(i);
        if let Some(m) = parse_hhmmz(t) {
            utc_min = m;
            comment_end = tok.get(i).map_or(after.len(), |&(s, _)| s);
            break;
        }
    }
    let comment_raw = if comment_start <= comment_end {
        trim(after.get(comment_start..comment_end).unwrap_or(&[]))
    } else {
        &[]
    };
    let comment = Buf::from_bytes(comment_raw);
    let mode = ModeClass::from_comment(comment_raw);

    Line::Spot(Spot {
        dx: Buf::from_bytes(dx),
        spotter: Buf::from_bytes(spotter),
        freq_hz,
        comment,
        mode,
        band: band::index(freq_hz),
        utc_min,
    })
}

/// Parse `rest`, the text after "WWV de " or "WCY de ".
fn parse_solar(rest: &[u8], is_wcy: bool) -> Line {
    let mut s = Solar::EMPTY;
    for raw in rest.split(|&b| is_space(b) || b == b',') {
        if raw.is_empty() {
            continue;
        }
        // <hour> field.
        if raw.first() == Some(&b'<') {
            if let Some(h) = parse_leading_int(raw.get(1..).unwrap_or(&[])) {
                s.utc_hour = h;
            }
            continue;
        }
        let mut kv = raw.splitn(2, |&b| b == b'=');
        let key = kv.next().unwrap_or(&[]);
        let val = match kv.next() {
            Some(v) => v,
            None => continue,
        };
        let n = match parse_leading_int(val) {
            Some(n) => n,
            None => continue,
        };
        if key.eq_ignore_ascii_case(b"SFI") {
            s.sfi = n;
        } else if key.eq_ignore_ascii_case(b"A") {
            s.a = n;
        } else if key.eq_ignore_ascii_case(b"K") {
            s.k = n;
        } else if key.eq_ignore_ascii_case(b"R") {
            s.r = n;
        }
    }
    if is_wcy {
        Line::Wcy(s)
    } else {
        Line::Wwv(s)
    }
}

/// Parse `rest`, the text after the leading "To ".
fn parse_announce(rest: &[u8]) -> Option<Announce> {
    let after_de = find_ci_after(rest, b" de ")?;
    let body = rest.get(after_de..)?;
    let colon = body.iter().position(|&c| c == b':')?;
    let from = trim(body.get(..colon).unwrap_or(&[]));
    if from.is_empty() {
        return None;
    }
    let text = trim(body.get(colon + 1..).unwrap_or(&[]));
    Some(Announce {
        from: Buf::from_bytes(from),
        text: Buf::from_bytes(text),
    })
}

/// Parse one line (with or without its trailing CR/LF) into a [`Line`].
pub fn parse_line(raw: &[u8]) -> Line {
    let b = trim(raw);
    if b.is_empty() {
        return Line::Ignore;
    }
    if let Some(rest) = starts_ci(b, b"DX de ") {
        return parse_spot(rest);
    }
    if let Some(rest) = starts_ci(b, b"WWV de ") {
        return parse_solar(rest, false);
    }
    if let Some(rest) = starts_ci(b, b"WCY de ") {
        return parse_solar(rest, true);
    }
    if let Some(rest) = starts_ci(b, b"To ") {
        if let Some(a) = parse_announce(rest) {
            return Line::Announce(a);
        }
    }
    Line::Ignore
}
