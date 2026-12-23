//! Callsign checking, so the query carries only the operator's own call
//! and nothing can be injected into the wspr.live SQL.
//!
//! A plain amateur callsign is upper-case letters, digits and the slash
//! (for `W1BAW/P` and the like). We allow 3..=12 of those characters and
//! nothing else: no space, quote, semicolon, equals, angle bracket or any
//! other byte that could change the meaning of the SQL `WHERE` clause or
//! the PSKReporter query string. Lower case is accepted and upper-cased.

/// The most characters a callsign we accept may have.
pub const MAX_CALL: usize = 12;

/// True for a byte allowed in a callsign (after upper-casing).
fn ok_upper(c: u8) -> bool {
    c.is_ascii_uppercase() || c.is_ascii_digit() || c == b'/'
}

/// Copy `call` into `out` upper-cased if it is a plain callsign (only
/// `A-Z`, `0-9`, `/`, length 3..=[`MAX_CALL`]); the number of bytes
/// written, or `None` if it is not. `out` must be at least [`MAX_CALL`].
///
/// Because the only bytes that survive are letters, digits and the slash,
/// a value that passes here can never close the SQL string literal or add
/// a parameter to the query.
pub fn normalize(call: &[u8], out: &mut [u8]) -> Option<usize> {
    if call.len() < 3 || call.len() > MAX_CALL || out.len() < MAX_CALL {
        return None;
    }
    let mut n = 0;
    for &c in call {
        let u = c.to_ascii_uppercase();
        if !ok_upper(u) {
            return None;
        }
        *out.get_mut(n)? = u;
        n += 1;
    }
    // A callsign has at least one letter and at least one digit; this also
    // rejects a lone "/" run.
    let has_letter = out.get(..n)?.iter().any(|c| c.is_ascii_uppercase());
    let has_digit = out.get(..n)?.iter().any(|c| c.is_ascii_digit());
    if !has_letter || !has_digit {
        return None;
    }
    Some(n)
}

/// True if `call` is a plain callsign we would accept.
pub fn is_valid(call: &[u8]) -> bool {
    let mut buf = [0u8; MAX_CALL];
    normalize(call, &mut buf).is_some()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn accepts_plain_calls() {
        for c in [
            &b"W1BAW"[..],
            b"w1baw",
            b"K1ABC",
            b"VE3XYZ",
            b"W1BAW/P",
            b"2E0ABC",
            b"W1AW",
        ] {
            assert!(is_valid(c), "{:?}", core::str::from_utf8(c));
        }
    }

    #[test]
    fn upper_cases() {
        let mut out = [0u8; MAX_CALL];
        let n = normalize(b"w1baw/p", &mut out).unwrap();
        assert_eq!(&out[..n], b"W1BAW/P");
    }

    #[test]
    fn rejects_injection_and_junk() {
        for c in [
            &b"W1BAW'"[..],
            b"W1BAW ",
            b"W1BAW;DROP",
            b"W1BAW'--",
            b"W1=BAW",
            b"<script>",
            b"W1BAW\n",
            b"W1BAW\"",
            b"ABCDE", // no digit
            b"12345", // no letter
            b"W1",    // too short
            b"///",
            b"W1BAWTOOLONGX", // 13 chars
            b"",
        ] {
            assert!(!is_valid(c), "accepted {:?}", core::str::from_utf8(c));
        }
    }
}
