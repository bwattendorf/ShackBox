//! A tiny reader for one flat JSON object (one line of ClickHouse
//! `JSONEachRow`). It walks each `"key":value` pair once, never nests and
//! never loops forever: every step moves forward or stops.
//!
//! Only flat objects are handled (our query selects scalars and strings).
//! A value that opens an array or object stops the line with `false`, so a
//! surprising answer is skipped, never mis-read.

/// Integer parse of a byte run that may start with `-`; `None` on empty,
/// a stray sign, a non-digit or overflow.
pub fn parse_i64(b: &[u8]) -> Option<i64> {
    let (neg, digits) = match b.first() {
        Some(b'-') => (true, b.get(1..)?),
        _ => (false, b),
    };
    if digits.is_empty() {
        return None;
    }
    let mut v: i64 = 0;
    for &c in digits {
        if !c.is_ascii_digit() {
            return None;
        }
        v = v.checked_mul(10)?.checked_add(i64::from(c - b'0'))?;
    }
    Some(if neg { -v } else { v })
}

/// Unsigned integer parse; `None` on empty, a non-digit or overflow.
pub fn parse_u64(b: &[u8]) -> Option<u64> {
    if b.is_empty() {
        return None;
    }
    let mut v: u64 = 0;
    for &c in b {
        if !c.is_ascii_digit() {
            return None;
        }
        v = v.checked_mul(10)?.checked_add(u64::from(c - b'0'))?;
    }
    Some(v)
}

/// Call `f(key, value, value_is_string)` for each pair of the flat JSON
/// object in `line`. Returns `false` if `line` is not a well-formed flat
/// object (so the caller skips it). Strings are handed back raw (with
/// simple `\"` and `\\` unescaped in place is not done: callsigns and
/// grids never contain escapes, and `f` only reads ASCII it knows).
pub fn object<'a>(line: &'a [u8], mut f: impl FnMut(&'a [u8], &'a [u8], bool)) -> bool {
    let mut p = 0usize;
    let n = line.len();
    let skip_ws = |p: &mut usize| {
        while matches!(line.get(*p), Some(b' ' | b'\t' | b'\r' | b'\n')) {
            *p += 1;
        }
    };

    skip_ws(&mut p);
    if line.get(p) != Some(&b'{') {
        return false;
    }
    p += 1;
    skip_ws(&mut p);
    if line.get(p) == Some(&b'}') {
        return true; // empty object
    }

    let _ = n;
    loop {
        skip_ws(&mut p);
        // key (a JSON string)
        if line.get(p) != Some(&b'"') {
            return false;
        }
        let Some((key, np)) = read_string(line, p) else {
            return false;
        };
        p = np;
        skip_ws(&mut p);
        if line.get(p) != Some(&b':') {
            return false;
        }
        p += 1;
        skip_ws(&mut p);
        // value: string or bare scalar
        match line.get(p) {
            Some(b'"') => {
                let Some((val, np)) = read_string(line, p) else {
                    return false;
                };
                f(key, val, true);
                p = np;
            }
            Some(b'{') | Some(b'[') => return false, // not flat
            Some(_) => {
                let start = p;
                while let Some(&c) = line.get(p) {
                    if matches!(c, b',' | b'}' | b' ' | b'\t' | b'\r' | b'\n') {
                        break;
                    }
                    p += 1;
                }
                if p == start {
                    return false;
                }
                f(key, line.get(start..p).unwrap_or(&[]), false);
            }
            None => return false,
        }
        skip_ws(&mut p);
        match line.get(p) {
            Some(b',') => {
                p += 1;
            }
            Some(b'}') => return true,
            _ => return false,
        }
    }
}

/// Read a JSON string starting at `start` (which must be `"`). Returns the
/// bytes between the quotes (escapes left as-is) and the offset after the
/// closing quote.
fn read_string(line: &[u8], start: usize) -> Option<(&[u8], usize)> {
    if line.get(start) != Some(&b'"') {
        return None;
    }
    let mut p = start + 1;
    let begin = p;
    while let Some(&c) = line.get(p) {
        match c {
            b'"' => return Some((line.get(begin..p)?, p + 1)),
            b'\\' => p += 2, // skip the escaped byte
            _ => p += 1,
        }
    }
    None
}
