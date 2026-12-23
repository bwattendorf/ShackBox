//! Just enough XML for QRZ's and HamQTH's answers: an element's content
//! by name (any case, attributes allowed, `<?..?>`, comments and other
//! elements skipped), and its text with the five named entities and
//! numeric character references undone. Not a general XML parser: these
//! answers are flat records, and anything unexpected gives None.

use crate::text::Text;

fn eq_ic(a: &[u8], b: &[u8]) -> bool {
    a.len() == b.len() && a.iter().zip(b).all(|(x, y)| x.eq_ignore_ascii_case(y))
}

/// The end of a start or end tag at `i` (`<`), one past `>`, skipping
/// quoted attribute values.
fn tag_end(b: &[u8], i: usize) -> Option<usize> {
    let mut j = i + 1;
    let mut quote = 0u8;
    loop {
        let c = *b.get(j)?;
        if quote != 0 {
            if c == quote {
                quote = 0;
            }
        } else if c == b'"' || c == b'\'' {
            quote = c;
        } else if c == b'>' {
            return Some(j + 1);
        }
        j += 1;
    }
}

/// The name of the tag at `i` (`<`, then optional `/`), and whether it is
/// an end tag.
fn tag_name(b: &[u8], i: usize) -> (&[u8], bool) {
    let mut s = i + 1;
    let end = b.get(s) == Some(&b'/');
    if end {
        s += 1;
    }
    let mut e = s;
    while let Some(&c) = b.get(e) {
        if c.is_ascii_whitespace() || c == b'>' || c == b'/' {
            break;
        }
        e += 1;
    }
    (b.get(s..e).unwrap_or(&[]), end)
}

/// The content of the first element named `name` in `b` (between its
/// start and end tags; empty for `<name/>`).
pub fn element<'a>(b: &'a [u8], name: &str) -> Option<&'a [u8]> {
    let name = name.as_bytes();
    let mut i = 0;
    while i < b.len() {
        let rel = b.get(i..)?.iter().position(|&c| c == b'<')?;
        let lt = i + rel;
        // comments, CDATA outside a record, declarations
        if b.get(lt + 1..lt + 4) == Some(b"!--") {
            let after = b.get(lt + 4..)?;
            let e = after.windows(3).position(|w| w == b"-->")?;
            i = lt + 4 + e + 3;
            continue;
        }
        let te = tag_end(b, lt)?;
        let (tn, is_end) = tag_name(b, lt);
        if !is_end && eq_ic(tn, name) {
            if b.get(te.checked_sub(2)?) == Some(&b'/') {
                return Some(&[]);
            }
            // the matching end tag
            let mut k = te;
            loop {
                let r = b.get(k..)?.iter().position(|&c| c == b'<')?;
                let at = k + r;
                let (en, end) = tag_name(b, at);
                if end && eq_ic(en, name) {
                    return b.get(te..at);
                }
                k = at + 1;
            }
        }
        i = te;
    }
    None
}

/// `raw`'s text into `out` (entities undone, white space at both ends
/// removed, control characters dropped, cut to fit). False if `raw`
/// holds markup or a bad reference.
pub fn text_into<const N: usize>(raw: &[u8], out: &mut Text<N>) -> bool {
    out.clear();
    let raw = match raw
        .strip_prefix(b"<![CDATA[")
        .and_then(|r| r.strip_suffix(b"]]>"))
    {
        Some(inner) => return plain(inner, out),
        None => raw,
    };
    if raw.contains(&b'<') {
        return false;
    }
    let mut i = 0;
    let mut tmp = [0u8; 4];
    while i < raw.len() {
        let c = raw.get(i).copied().unwrap_or(0);
        if c == b'&' {
            let rest = raw.get(i + 1..).unwrap_or(&[]);
            let Some(semi) = rest.iter().take(10).position(|&x| x == b';') else {
                return false;
            };
            let ent = rest.get(..semi).unwrap_or(&[]);
            let ch = match ent {
                b"amp" => Some('&'),
                b"lt" => Some('<'),
                b"gt" => Some('>'),
                b"quot" => Some('"'),
                b"apos" => Some('\''),
                _ => numeric(ent),
            };
            let Some(ch) = ch else { return false };
            if !ch.is_control() {
                out.push(ch);
            }
            i += semi + 2;
            continue;
        }
        // one UTF-8 character (a bad byte becomes U+FFFD)
        let len = utf8_len(c);
        let chunk = raw.get(i..i + len).unwrap_or(&[]);
        match core::str::from_utf8(chunk)
            .ok()
            .and_then(|s| s.chars().next())
        {
            Some(ch) if len > 0 => {
                if !ch.is_control() || ch == ' ' {
                    out.push(ch);
                } else if ch == '\n' || ch == '\t' || ch == '\r' {
                    out.push(' ');
                }
                i += len;
            }
            _ => {
                let s = '\u{FFFD}'.encode_utf8(&mut tmp);
                out.push_str(s);
                i += 1;
            }
        }
    }
    out.trim();
    true
}

fn plain<const N: usize>(b: &[u8], out: &mut Text<N>) -> bool {
    for ch in core::str::from_utf8(b).unwrap_or("").chars() {
        if !ch.is_control() {
            out.push(ch);
        }
    }
    out.trim();
    true
}

fn utf8_len(c: u8) -> usize {
    match c {
        0x00..=0x7F => 1,
        0xC2..=0xDF => 2,
        0xE0..=0xEF => 3,
        0xF0..=0xF4 => 4,
        _ => 0,
    }
}

fn numeric(ent: &[u8]) -> Option<char> {
    let digits = ent.strip_prefix(b"#")?;
    let (radix, ds) = match digits
        .strip_prefix(b"x")
        .or_else(|| digits.strip_prefix(b"X"))
    {
        Some(h) => (16, h),
        None => (10, digits),
    };
    if ds.is_empty() {
        return None;
    }
    let mut v: u32 = 0;
    for &d in ds {
        v = v
            .checked_mul(radix)?
            .checked_add(char::from(d).to_digit(radix)?)?;
    }
    char::from_u32(v)
}

/// The text of `name` inside `scope`, or None if absent or bad.
pub fn field<const N: usize>(scope: &[u8], name: &str) -> Option<Text<N>> {
    let raw = element(scope, name)?;
    let mut t = Text::new();
    text_into(raw, &mut t).then_some(t)
}

#[cfg(test)]
mod tests {
    use super::*;

    const DOC: &[u8] = b"<?xml version=\"1.0\"?>\n<!-- <call>NOT</call> -->\
<Root version=\"1.0\" xmlns=\"https://example.invalid\"><Callsign>\
<call>K1ABC</call><callsign_x>no</callsign_x><fname>Ann &amp; Bo</fname>\
<name>Caf&#xE9; &#233;</name><empty/><attr kind=\"a>b\">v</attr>\
</Callsign></Root>";

    #[test]
    fn finds_elements_by_exact_name_any_case() {
        let rec = element(DOC, "callsign").expect("record");
        assert_eq!(element(rec, "CALL"), Some(&b"K1ABC"[..]));
        assert_eq!(element(rec, "callsign_x"), Some(&b"no"[..]));
        assert_eq!(element(rec, "empty"), Some(&b""[..]));
        assert_eq!(element(rec, "attr"), Some(&b"v"[..]));
        assert_eq!(element(rec, "missing"), None);
        assert_eq!(
            field::<32>(rec, "fname"),
            Some(Text::from_str_lossy("Ann & Bo"))
        );
        assert_eq!(
            field::<32>(rec, "name"),
            Some(Text::from_str_lossy("Caf\u{e9} \u{e9}"))
        );
    }

    #[test]
    fn comments_are_skipped() {
        assert_eq!(element(DOC, "call"), Some(&b"K1ABC"[..]));
    }

    #[test]
    fn bad_text_is_refused() {
        let mut t = Text::<16>::new();
        assert!(!text_into(b"a &bogus; b", &mut t));
        assert!(!text_into(b"a & b", &mut t));
        assert!(!text_into(b"a <b>x</b>", &mut t));
        assert!(!text_into(b"&#xZZ;", &mut t));
        assert!(!text_into(b"&#xD800;", &mut t));
        assert!(text_into(b"<![CDATA[a < b]]>", &mut t));
        assert_eq!(t.as_str(), "a < b");
        assert!(text_into(b"  x\ny\x01 ", &mut t));
        assert_eq!(t.as_str(), "x y");
        assert!(text_into(b"\xFFok", &mut t));
        assert_eq!(t.as_str(), "\u{FFFD}ok");
    }

    #[test]
    fn unclosed_or_truncated_input_gives_none() {
        assert_eq!(element(b"<a>text", "a"), None);
        assert_eq!(element(b"<a", "a"), None);
        assert_eq!(element(b"<!-- never closed <a>x</a>", "a"), None);
        // every prefix of a document is safe
        for n in 0..DOC.len() {
            let _ = element(&DOC[..n], "call");
            let _ = element(&DOC[..n], "Callsign");
        }
    }
}
