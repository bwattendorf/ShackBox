//! Writing short text into JSON safely: printable ASCII is copied, `"` and
//! `\` are escaped, anything else becomes `?`. Used for text that does not
//! come from a checked call, grid or mode (reasons, room names).

use core::fmt::Write;

/// Write `t` as a JSON string, quotes included.
pub fn write(w: &mut impl Write, t: &[u8]) {
    let _ = w.write_char('"');
    for &c in t {
        let _ = match c {
            b'"' => w.write_str("\\\""),
            b'\\' => w.write_str("\\\\"),
            0x20..=0x7e => w.write_char(char::from(c)),
            _ => w.write_char('?'),
        };
    }
    let _ = w.write_char('"');
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::SliceWriter;

    #[test]
    fn escapes_and_replaces() {
        let mut b = [0u8; 64];
        let mut w = SliceWriter::new(&mut b);
        write(&mut w, b"a\"b\\c\n\xffd");
        assert_eq!(w.as_bytes(), br#""a\"b\\c??d""#);
    }
}
