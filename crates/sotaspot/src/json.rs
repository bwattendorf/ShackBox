//! A small JSON reader over a byte slice: just enough for the spot list.
//!
//! Every step moves forward through the input or stops with an error, so
//! no input can make it loop forever; nesting is limited to [`MAX_DEPTH`].
//! Text is handed out as printable ASCII: an escaped or raw non-ASCII
//! character becomes one `?`.

/// Deepest nesting skipped.
pub const MAX_DEPTH: u32 = 64;

/// Why reading stopped.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum JsonError {
    /// The input ended inside a value.
    Eof,
    /// A byte that cannot be here, at this offset.
    Unexpected(usize),
    /// Nested deeper than [`MAX_DEPTH`].
    TooDeep,
}

/// Reader position in the input.
pub struct Reader<'a> {
    b: &'a [u8],
    pos: usize,
}

fn hex(b: u8) -> Option<u32> {
    match b {
        b'0'..=b'9' => Some(u32::from(b - b'0')),
        b'a'..=b'f' => Some(u32::from(b - b'a' + 10)),
        b'A'..=b'F' => Some(u32::from(b - b'A' + 10)),
        _ => None,
    }
}

impl<'a> Reader<'a> {
    /// Start at the beginning of `b`.
    pub fn new(b: &'a [u8]) -> Self {
        Self { b, pos: 0 }
    }

    /// Offset reached.
    pub fn pos(&self) -> usize {
        self.pos
    }

    fn ws(&mut self) {
        while matches!(self.b.get(self.pos), Some(b' ' | b'\t' | b'\r' | b'\n')) {
            self.pos += 1;
        }
    }

    /// The next byte that is not white space (not taken).
    pub fn peek(&mut self) -> Option<u8> {
        self.ws();
        self.b.get(self.pos).copied()
    }

    /// Take `c` if it is next.
    pub fn eat(&mut self, c: u8) -> bool {
        if self.peek() == Some(c) {
            self.pos += 1;
            true
        } else {
            false
        }
    }

    /// Require `c` next.
    pub fn expect(&mut self, c: u8) -> Result<(), JsonError> {
        match self.peek() {
            Some(x) if x == c => {
                self.pos += 1;
                Ok(())
            }
            Some(_) => Err(JsonError::Unexpected(self.pos)),
            None => Err(JsonError::Eof),
        }
    }

    fn next_byte(&mut self) -> Result<u8, JsonError> {
        let c = self.b.get(self.pos).copied().ok_or(JsonError::Eof)?;
        self.pos += 1;
        Ok(c)
    }

    /// Read a string (the next value must be one), giving its characters
    /// to `sink` as printable ASCII.
    pub fn string(&mut self, sink: &mut dyn FnMut(u8)) -> Result<(), JsonError> {
        self.expect(b'"')?;
        loop {
            let at = self.pos;
            let c = self.next_byte()?;
            match c {
                b'"' => return Ok(()),
                b'\\' => {
                    let e = self.next_byte()?;
                    match e {
                        b'"' | b'\\' | b'/' => sink(e),
                        b'b' | b'f' | b'n' | b'r' | b't' => sink(b' '),
                        b'u' => {
                            let mut cp = 0u32;
                            for _ in 0..4 {
                                let h = self.next_byte()?;
                                cp = cp * 16 + hex(h).ok_or(JsonError::Unexpected(self.pos - 1))?;
                            }
                            if (0x20..0x7F).contains(&cp) {
                                sink(cp as u8);
                            } else if cp < 0x20 {
                                sink(b' ');
                            } else if !(0xDC00..=0xDFFF).contains(&cp) {
                                // A low surrogate follows a high one that
                                // already gave its '?'.
                                sink(b'?');
                            }
                        }
                        _ => return Err(JsonError::Unexpected(self.pos - 1)),
                    }
                }
                0x00..=0x1F => return Err(JsonError::Unexpected(at)),
                0x80..=0xBF => {} // UTF-8 continuation: its lead gave the '?'
                0xC0..=0xFF => sink(b'?'),
                _ => sink(c),
            }
        }
    }

    /// Read a bare value (number, `true`, `false`, `null`) as its bytes.
    pub fn scalar(&mut self) -> Result<&'a [u8], JsonError> {
        self.ws();
        let start = self.pos;
        while let Some(&c) = self.b.get(self.pos) {
            if matches!(
                c,
                b',' | b']' | b'}' | b':' | b'"' | b'[' | b'{' | b' ' | b'\t' | b'\r' | b'\n'
            ) {
                break;
            }
            self.pos += 1;
        }
        if self.pos == start {
            return Err(if start >= self.b.len() {
                JsonError::Eof
            } else {
                JsonError::Unexpected(start)
            });
        }
        Ok(self.b.get(start..self.pos).unwrap_or(&[]))
    }

    /// Skip one value of any kind (bounded by [`MAX_DEPTH`]).
    pub fn skip(&mut self) -> Result<(), JsonError> {
        let mut depth = 0u32;
        loop {
            let at = self.pos;
            match self.peek() {
                None => return Err(JsonError::Eof),
                Some(b'"') => self.string(&mut |_| {})?,
                Some(b'{' | b'[') => {
                    depth += 1;
                    if depth > MAX_DEPTH {
                        return Err(JsonError::TooDeep);
                    }
                    self.pos += 1;
                }
                Some(b'}' | b']') => {
                    if depth == 0 {
                        return Err(JsonError::Unexpected(self.pos));
                    }
                    depth -= 1;
                    self.pos += 1;
                }
                Some(b',' | b':') => {
                    if depth == 0 {
                        return Err(JsonError::Unexpected(self.pos));
                    }
                    self.pos += 1;
                }
                Some(_) => {
                    self.scalar()?;
                }
            }
            if self.pos <= at {
                // Cannot happen (each arm moves or returns); stop rather
                // than spin if it ever did.
                return Err(JsonError::Unexpected(at));
            }
            if depth == 0 {
                return Ok(());
            }
        }
    }
}
