//! A memory channel's D-STAR route, UR, RPT1 and RPT2, by the radio's own
//! rules (firmware/src/app/dv_cs.c): capitals, 8 characters, padded with
//! spaces; a repeater's module letter in position 8.

/// One call sign, padded with spaces.
pub type Call = [u8; 8];
/// Not set.
pub const NO_CALL: Call = [0; 8];

fn trim(s: &[u8]) -> &[u8] {
    let a = s.iter().take_while(|&&c| c == b' ').count();
    let z = s.len() - s.iter().rev().take_while(|&&c| c == b' ').count();
    s.get(a..z).unwrap_or(&[])
}

/// `s`, at most 8 characters of A-Z, 0-9, space and '/', in capitals.
fn pad(s: &[u8]) -> Option<Call> {
    let mut out = [b' '; 8];
    for (i, c) in s.iter().map(u8::to_ascii_uppercase).enumerate() {
        if !(c.is_ascii_alphanumeric() || c == b' ' || c == b'/') {
            return None;
        }
        *out.get_mut(i)? = c;
    }
    Some(out)
}

/// UR as typed: not empty; E, I or U alone is the command, in position 8.
fn ur(s: &[u8]) -> Option<Call> {
    let out = pad(s)?;
    match *trim(&out) {
        [] => None,
        [c] => {
            matches!(c, b'E' | b'I' | b'U').then_some([b' ', b' ', b' ', b' ', b' ', b' ', b' ', c])
        }
        _ => Some(out),
    }
}

/// A repeater as typed ("W1AW C", or its module already in position 8),
/// `gateway` for module G: `Some(NO_CALL)` when empty or "DIRECT".
fn rpt(s: &[u8], gateway: bool) -> Option<Call> {
    let s = trim(s);
    if s.is_empty() || s.eq_ignore_ascii_case(b"DIRECT") {
        return Some(NO_CALL);
    }
    let mut out = pad(s)?;
    if s.len() < 8 {
        let [call @ .., b' ', module] = s else {
            return None;
        };
        if call.contains(&b' ') {
            return None;
        }
        out = pad(call)?;
        out[7] = module.to_ascii_uppercase();
    }
    let [call @ .., module] = &out;
    let call = trim(call);
    let ok = call.len() >= 3
        && call.iter().all(u8::is_ascii_alphanumeric)
        && call.iter().any(u8::is_ascii_alphabetic)
        && call.iter().any(u8::is_ascii_digit)
        && module.is_ascii_alphabetic()
        && (*module == b'G') == gateway;
    ok.then_some(out)
}

/// UR, RPT1 and RPT2 as typed, whole or not at all: UR empty is CQCQCQ;
/// RPT2 only with RPT1, and that one's own gateway.
pub fn route(typed: [&[u8]; 3]) -> Option<[Call; 3]> {
    let u = if typed[0].is_empty() {
        &b"CQCQCQ"[..]
    } else {
        typed[0]
    };
    let r = [ur(u)?, rpt(typed[1], false)?, rpt(typed[2], true)?];
    (r[2] == NO_CALL || (r[1] != NO_CALL && r[1][..7] == r[2][..7])).then_some(r)
}

/// `c` as a file has it: no spaces around it, empty when not set.
pub fn text(c: &Call) -> &[u8] {
    if *c == NO_CALL {
        &[]
    } else {
        trim(c)
    }
}
