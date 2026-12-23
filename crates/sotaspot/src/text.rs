//! Fixed-size text: printable ASCII only, cut at the capacity.

/// Up to `N` bytes of printable ASCII (0x20..=0x7E). Anything else that is
/// pushed becomes `?`; bytes past the capacity are dropped and counted in
/// [`Text::cut`].
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct Text<const N: usize> {
    buf: [u8; N],
    len: usize,
    cut: bool,
}

impl<const N: usize> Default for Text<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> core::fmt::Debug for Text<N> {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        write!(f, "{:?}", self.as_str())
    }
}

impl<const N: usize> Text<N> {
    /// Empty.
    pub const fn new() -> Self {
        Self {
            buf: [0; N],
            len: 0,
            cut: false,
        }
    }

    /// Built from `s` (see [`Text::push`]).
    pub fn from_bytes(s: &[u8]) -> Self {
        let mut t = Self::new();
        for &b in s {
            t.push(b);
        }
        t
    }

    /// Add one byte (`?` for a non-printable one). False if full.
    pub fn push(&mut self, b: u8) -> bool {
        let b = if (0x20..=0x7E).contains(&b) { b } else { b'?' };
        match self.buf.get_mut(self.len) {
            Some(slot) => {
                *slot = b;
                self.len += 1;
                true
            }
            None => {
                self.cut = true;
                false
            }
        }
    }

    /// The bytes.
    pub fn as_bytes(&self) -> &[u8] {
        self.buf.get(..self.len).unwrap_or(&[])
    }

    /// The text (always valid: printable ASCII only).
    pub fn as_str(&self) -> &str {
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    /// Bytes held.
    pub fn len(&self) -> usize {
        self.len
    }

    /// True when empty.
    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// True if something pushed did not fit.
    pub fn cut(&self) -> bool {
        self.cut
    }

    /// Empty it.
    pub fn clear(&mut self) {
        self.len = 0;
        self.cut = false;
    }
}

/// A writer into a caller's byte buffer that refuses (never cuts) when the
/// buffer is too small.
pub struct Out<'a> {
    buf: &'a mut [u8],
    pos: usize,
    full: bool,
}

impl<'a> Out<'a> {
    /// Write into `buf` from its start.
    pub fn new(buf: &'a mut [u8]) -> Self {
        Self {
            buf,
            pos: 0,
            full: false,
        }
    }

    /// Add bytes; marks the writer full if they do not all fit.
    pub fn put(&mut self, s: &[u8]) {
        for &b in s {
            self.byte(b);
        }
    }

    /// Add one byte.
    pub fn byte(&mut self, b: u8) {
        match self.buf.get_mut(self.pos) {
            Some(slot) if !self.full => {
                *slot = b;
                self.pos += 1;
            }
            _ => self.full = true,
        }
    }

    /// Add a decimal number.
    pub fn num(&mut self, mut v: u64) {
        let mut d = [0u8; 20];
        let mut n = 0;
        loop {
            if let Some(slot) = d.get_mut(n) {
                *slot = b'0' + (v % 10) as u8;
            }
            n += 1;
            v /= 10;
            if v == 0 || n >= d.len() {
                break;
            }
        }
        while n > 0 {
            n -= 1;
            self.byte(d.get(n).copied().unwrap_or(b'0'));
        }
    }

    /// Bytes written, or `None` if something did not fit.
    pub fn done(self) -> Option<usize> {
        if self.full {
            None
        } else {
            Some(self.pos)
        }
    }
}
