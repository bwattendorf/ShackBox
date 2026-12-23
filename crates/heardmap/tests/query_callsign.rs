//! The query a session builds must carry the operator's own call and no
//! other callsign. (Our own call W1BAW is allowed in tests per CLAUDE.md;
//! grids and other calls here are made up.)

use heardmap::query::{pskreporter, wspr_live};

/// Pull out every run that looks like an amateur callsign: 3..=12 bytes of
/// upper-case letters and digits with at least one of each. This catches
/// any call that slipped into the query.
fn calls_in(q: &str) -> Vec<String> {
    let bytes = q.as_bytes();
    let mut out = Vec::new();
    let mut i = 0;
    while i < bytes.len() {
        // A token of [A-Z0-9/]
        if bytes[i].is_ascii_uppercase() || bytes[i].is_ascii_digit() {
            let start = i;
            while i < bytes.len()
                && (bytes[i].is_ascii_uppercase() || bytes[i].is_ascii_digit() || bytes[i] == b'/')
            {
                i += 1;
            }
            let tok = &q[start..i];
            let has_l = tok.bytes().any(|c| c.is_ascii_uppercase());
            let has_d = tok.bytes().any(|c| c.is_ascii_digit());
            // Exclude SQL/known tokens that happen to mix letters and digits.
            let known = ["JSONEachRow"];
            if (3..=12).contains(&tok.len()) && has_l && has_d && !known.contains(&tok) {
                out.push(tok.to_string());
            }
        } else {
            i += 1;
        }
    }
    out
}

#[test]
fn wspr_query_has_only_our_call() {
    let mut out = [0u8; 400];
    let n = wspr_live(b"W1BAW", 6, 100, &mut out).unwrap();
    let q = core::str::from_utf8(&out[..n]).unwrap();
    // The SQL is URL-encoded, so decode the %XX back for the scan.
    let decoded = urldecode(q);
    let calls = calls_in(&decoded);
    assert!(
        calls.contains(&"W1BAW".to_string()),
        "no W1BAW in {decoded}"
    );
    // Nothing that looks like a different call.
    for c in &calls {
        assert_eq!(c, "W1BAW", "unexpected call-like token {c:?} in {decoded}");
    }
}

#[test]
fn psk_query_has_only_our_call() {
    let mut out = [0u8; 400];
    // appcontact deliberately contains a digit+letter string that is NOT a
    // callsign shape (has '@' and '.'), so it should not register as a call.
    let n = pskreporter(b"W1BAW", 3600, 100, b"ab12@x.org", &mut out).unwrap();
    let q = core::str::from_utf8(&out[..n]).unwrap();
    let decoded = urldecode(q);
    let calls = calls_in(&decoded);
    assert!(
        calls.contains(&"W1BAW".to_string()),
        "no W1BAW in {decoded}"
    );
    for c in &calls {
        assert_eq!(c, "W1BAW", "unexpected call-like token {c:?} in {decoded}");
    }
}

#[test]
fn lowercase_is_upcased_in_query() {
    let mut out = [0u8; 400];
    let n = wspr_live(b"w1baw/p", 6, 100, &mut out).unwrap();
    let q = urldecode(core::str::from_utf8(&out[..n]).unwrap());
    assert!(q.contains("tx_sign='W1BAW/P'"), "{q}");
    assert!(!q.contains("w1baw"), "{q}");
}

fn urldecode(s: &str) -> String {
    let b = s.as_bytes();
    let mut out = Vec::new();
    let mut i = 0;
    while i < b.len() {
        if b[i] == b'%' && i + 2 < b.len() {
            let h = |c: u8| -> Option<u8> {
                match c {
                    b'0'..=b'9' => Some(c - b'0'),
                    b'A'..=b'F' => Some(c - b'A' + 10),
                    b'a'..=b'f' => Some(c - b'a' + 10),
                    _ => None,
                }
            };
            if let (Some(hi), Some(lo)) = (h(b[i + 1]), h(b[i + 2])) {
                out.push(hi * 16 + lo);
                i += 3;
                continue;
            }
        }
        out.push(b[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}
