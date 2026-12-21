//! Word wrapping of plain text to a width in characters: the screen view
//! of a message, and the helper that makes a long message body fit a
//! line length before it is sent.

use crate::text::Out;

/// Write `src` with every line at most `width` characters (line end not
/// counted), breaking at spaces; a word longer than a line is split.
/// Continuation lines start with `indent` spaces (less than `width`).
/// Source lines end at LF (a CR before it is dropped); an empty source
/// line stays an empty line. Each output line ends with `nl`. Spaces
/// between words become one space; spaces at line ends are dropped.
///
/// Returns the length written, or `None` if `out` is too small or
/// `width` is 0 or not more than `indent`.
pub fn wrap(src: &[u8], width: usize, indent: usize, nl: &[u8], out: &mut [u8]) -> Option<usize> {
    if width == 0 || indent >= width {
        return None;
    }
    let mut o = Out::new(out);
    let mut lines = src.split(|&b| b == b'\n').peekable();
    while let Some(raw) = lines.next() {
        let line = raw.strip_suffix(b"\r").unwrap_or(raw);
        // A final LF does not start another (empty) line.
        if line.is_empty() && lines.peek().is_none() && !src.is_empty() {
            break;
        }
        wrap_line(&mut o, line, width, indent, nl);
    }
    o.done()
}

fn wrap_line(o: &mut Out, line: &[u8], width: usize, indent: usize, nl: &[u8]) {
    let mut col = 0usize;
    let mut first = true;
    for mut word in line.split(|&b| b == b' ').filter(|w| !w.is_empty()) {
        let sep = usize::from(!first);
        if col + sep + word.len() <= width {
            if !first {
                o.bytes(b" ");
            }
            o.bytes(word);
            col += sep + word.len();
            first = false;
            continue;
        }
        if !first {
            o.bytes(nl);
            col = pad(o, indent);
        }
        while col + word.len() > width {
            let room = width.saturating_sub(col).max(1).min(word.len());
            let (head, tail) = word.split_at(room);
            o.bytes(head);
            o.bytes(nl);
            col = pad(o, indent);
            word = tail;
        }
        o.bytes(word);
        col += word.len();
        first = false;
    }
    o.bytes(nl);
}

fn pad(o: &mut Out, n: usize) -> usize {
    for _ in 0..n {
        o.bytes(b" ");
    }
    n
}

#[cfg(test)]
mod tests {
    use super::*;

    fn w(src: &str, width: usize, indent: usize) -> String {
        let mut buf = [0u8; 4096];
        match wrap(src.as_bytes(), width, indent, b"\n", &mut buf) {
            Some(n) => String::from_utf8_lossy(&buf[..n]).into_owned(),
            None => panic!("no room"),
        }
    }

    #[test]
    fn lines_fit_and_words_survive() {
        let src = "Need 40 cots, 200 bottles of water and one generator by 2000 local.\n\
                   \n\
                   - 40 cots\n- 200 water";
        // Each word fits on a continuation line (indent 2 + 9) from 11 up.
        for width in [11usize, 20, 33, 64] {
            let s = w(src, width, 2);
            for line in s.lines() {
                assert!(line.len() <= width, "{width}: {line:?}");
            }
            let a: Vec<&str> = s.split_whitespace().collect();
            let b: Vec<&str> = src.split_whitespace().collect();
            assert_eq!(a, b, "{width}");
            // The blank line is kept.
            assert!(s.contains("\n\n"), "{width}: {s:?}");
        }
        // Short lines are left alone; a final LF adds no line.
        assert_eq!(w("a b\nc\n", 10, 0), "a b\nc\n");
        assert_eq!(w("a  b\r\nc", 10, 0), "a b\nc\n");
    }

    #[test]
    fn long_words_split_and_bad_args() {
        let s = w(&"Y".repeat(25), 10, 0);
        assert_eq!(s, "YYYYYYYYYY\nYYYYYYYYYY\nYYYYY\n");
        let mut b = [0u8; 8];
        assert_eq!(wrap(b"abc", 0, 0, b"\n", &mut b), None);
        assert_eq!(wrap(b"abc", 4, 4, b"\n", &mut b), None);
        assert_eq!(wrap(b"abcdefghij", 40, 0, b"\n", &mut b), None);
    }
}
