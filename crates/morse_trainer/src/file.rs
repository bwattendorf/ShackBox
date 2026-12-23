//! The operator's own training files (\SHACKBOX\MORSE on the card): word
//! lists, call sign lists, QSO texts, lesson lists. Plain text, one item per
//! line; lines starting with `#` are comments; blank lines are skipped.
//!
//! The file stays in the caller's buffer; [`FileIndex`] only records where
//! each line starts. A file that is too big, has too many or too long lines,
//! is not text, or holds a character Morse cannot send is refused with the
//! line and column, never read half-way.

/// Biggest file, bytes.
pub const MAX_FILE: usize = 32 * 1024;
/// Most items (lines that are not blank or comments).
pub const MAX_LINES: usize = 1024;
/// Longest line, bytes (after trimming).
pub const MAX_LINE: usize = 120;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum FileError {
    TooBig,
    Empty,
    TooManyLines,
    /// 1-based line number.
    LineTooLong {
        line: u32,
    },
    /// A byte that is not printable text (NUL, a control byte, or a byte
    /// above 127).
    NotText {
        line: u32,
        col: u32,
    },
    /// A printable character Morse has no code for.
    Unsendable {
        line: u32,
        col: u32,
    },
    /// A `<..>` that is not a known prosign.
    BadProsign {
        line: u32,
        col: u32,
    },
}

impl FileError {
    /// A short message for the screen.
    pub fn message(&self) -> &'static str {
        match self {
            FileError::TooBig => "file too big (32 KB at most)",
            FileError::Empty => "no lines to practise",
            FileError::TooManyLines => "too many lines (1024 at most)",
            FileError::LineTooLong { .. } => "line too long (120 characters at most)",
            FileError::NotText { .. } => "not a plain text file",
            FileError::Unsendable { .. } => "character with no Morse code",
            FileError::BadProsign { .. } => "unknown prosign",
        }
    }

    /// The line it is on (0 when not about a line).
    pub fn line(&self) -> u32 {
        match *self {
            FileError::LineTooLong { line }
            | FileError::NotText { line, .. }
            | FileError::Unsendable { line, .. }
            | FileError::BadProsign { line, .. } => line,
            _ => 0,
        }
    }
}

/// Where each item starts and how long it is.
#[derive(Clone, Copy)]
pub struct FileIndex {
    start: [u16; MAX_LINES],
    len: [u8; MAX_LINES],
    n: usize,
}

impl Default for FileIndex {
    fn default() -> Self {
        Self::new()
    }
}

impl FileIndex {
    pub const fn new() -> Self {
        FileIndex {
            start: [0; MAX_LINES],
            len: [0; MAX_LINES],
            n: 0,
        }
    }

    /// Forget the file (no items).
    pub fn clear(&mut self) {
        self.n = 0;
    }

    /// Items (non-blank, non-comment lines).
    pub fn lines(&self) -> usize {
        self.n
    }

    /// Check `data` and index it. On error the index is left empty.
    pub fn build(&mut self, data: &[u8]) -> Result<usize, FileError> {
        self.n = 0;
        let r = self.scan(data);
        if r.is_err() {
            self.n = 0;
        }
        r
    }

    fn scan(&mut self, data: &[u8]) -> Result<usize, FileError> {
        if data.len() > MAX_FILE {
            return Err(FileError::TooBig);
        }
        // A UTF-8 byte order mark at the start is allowed and skipped.
        let skip = if data.starts_with(&[0xEF, 0xBB, 0xBF]) {
            3
        } else {
            0
        };
        let mut at = skip;
        let mut line_no = 0u32;
        while at < data.len() {
            line_no += 1;
            let rest = data.get(at..).unwrap_or(&[]);
            let end = rest.iter().position(|&b| b == b'\n').unwrap_or(rest.len());
            let raw = rest.get(..end).unwrap_or(&[]);
            let line_start = at;
            at += end + 1;
            // Trim spaces, tabs and a CR.
            let lead = raw.iter().take_while(|b| matches!(b, b' ' | b'\t')).count();
            let trail = raw
                .iter()
                .rev()
                .take_while(|b| matches!(b, b' ' | b'\t' | b'\r'))
                .count();
            if lead + trail >= raw.len() {
                continue; // blank
            }
            let body = raw.get(lead..raw.len() - trail).unwrap_or(&[]);
            if body.first() == Some(&b'#') {
                continue;
            }
            check_line(body, line_no, lead as u32)?;
            if body.len() > MAX_LINE {
                return Err(FileError::LineTooLong { line: line_no });
            }
            if self.n >= MAX_LINES {
                return Err(FileError::TooManyLines);
            }
            if let (Some(s), Some(l)) = (self.start.get_mut(self.n), self.len.get_mut(self.n)) {
                *s = (line_start + lead) as u16;
                *l = body.len() as u8;
                self.n += 1;
            }
        }
        if self.n == 0 {
            return Err(FileError::Empty);
        }
        Ok(self.n)
    }

    /// Item `i` of `data` (the same bytes the index was built from).
    pub fn item<'a>(&self, data: &'a [u8], i: usize) -> Option<&'a str> {
        if i >= self.n {
            return None;
        }
        let s = *self.start.get(i)? as usize;
        let l = *self.len.get(i)? as usize;
        core::str::from_utf8(data.get(s..s + l)?).ok()
    }
}

fn check_line(body: &[u8], line: u32, lead: u32) -> Result<(), FileError> {
    let mut i = 0;
    while let Some(&b) = body.get(i) {
        let col = lead + i as u32 + 1;
        if b == b'\t' {
            i += 1;
            continue;
        }
        if !(0x20..0x7F).contains(&b) {
            return Err(FileError::NotText { line, col });
        }
        if b == b'<' {
            let rest = body.get(i + 1..).unwrap_or(&[]);
            let end = rest.iter().position(|&c| c == b'>');
            let name = end.and_then(|e| rest.get(..e)).unwrap_or(&[]);
            let ok = end.is_some_and(|e| e <= 4)
                && core::str::from_utf8(name)
                    .ok()
                    .and_then(cw::morse::prosign)
                    .is_some();
            if !ok {
                return Err(FileError::BadProsign { line, col });
            }
            i += name.len() + 2;
            continue;
        }
        if b != b' ' && !crate::chars::sendable(b) {
            return Err(FileError::Unsendable { line, col });
        }
        i += 1;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::util::Rng;

    #[test]
    fn reads_items_skipping_blanks_and_comments() {
        let f = b"\xEF\xBB\xBF# my calls\r\n  k1abc \r\n\r\n\tN0CALL\nCQ CQ DE K1ABC <AR>\n# end";
        let mut ix = FileIndex::new();
        assert_eq!(ix.build(f), Ok(3));
        assert_eq!(ix.item(f, 0), Some("k1abc"));
        assert_eq!(ix.item(f, 1), Some("N0CALL"));
        assert_eq!(ix.item(f, 2), Some("CQ CQ DE K1ABC <AR>"));
        assert_eq!(ix.item(f, 3), None);
    }

    #[test]
    fn refuses_bad_files_with_where() {
        let mut ix = FileIndex::new();
        assert_eq!(ix.build(b""), Err(FileError::Empty));
        assert_eq!(ix.build(b"# only\n\n  \n"), Err(FileError::Empty));
        assert_eq!(
            ix.build(b"ABC\nA#B"),
            Err(FileError::Unsendable { line: 2, col: 2 })
        );
        assert_eq!(
            ix.build(b"OK\n caf\xC3\xA9"),
            Err(FileError::NotText { line: 2, col: 5 })
        );
        assert_eq!(
            ix.build(b"A\0B"),
            Err(FileError::NotText { line: 1, col: 2 })
        );
        assert_eq!(
            ix.build(b"<XX> A"),
            Err(FileError::BadProsign { line: 1, col: 1 })
        );
        assert_eq!(
            ix.build(b"A <SK"),
            Err(FileError::BadProsign { line: 1, col: 3 })
        );
        assert_eq!(ix.lines(), 0, "an error leaves nothing indexed");
        let long = vec![b'E'; MAX_LINE + 1];
        assert_eq!(ix.build(&long), Err(FileError::LineTooLong { line: 1 }));
        let big = vec![b'E'; MAX_FILE + 1];
        assert_eq!(ix.build(&big), Err(FileError::TooBig));
        let many = "E\n".repeat(MAX_LINES + 1);
        assert_eq!(ix.build(many.as_bytes()), Err(FileError::TooManyLines));
        let full = "E\n".repeat(MAX_LINES);
        assert_eq!(ix.build(full.as_bytes()), Ok(MAX_LINES));
        assert!(!FileError::TooBig.message().is_empty());
    }

    #[test]
    fn random_bytes_never_panic() {
        let mut r = Rng::new(99);
        let mut ix = FileIndex::new();
        let mut ok = 0;
        for round in 0..3000 {
            let n = r.below(if round % 10 == 0 { 40_000 } else { 400 }) as usize;
            let alphabet = b"AZ09 <>\n\r#\t?/SKAR.\xC3\x00\xff";
            let data: Vec<u8> = (0..n)
                .map(|_| {
                    if r.below(4) == 0 {
                        r.next_u32() as u8
                    } else {
                        alphabet[r.below(alphabet.len() as u32) as usize]
                    }
                })
                .collect();
            if let Ok(k) = ix.build(&data) {
                ok += 1;
                for i in 0..k {
                    let item = ix.item(&data, i).unwrap();
                    assert!(!item.is_empty() && item.len() <= MAX_LINE);
                }
            }
        }
        // Some random files are valid (mostly the short ones).
        assert!(ok > 0);
    }
}
