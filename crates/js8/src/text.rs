//! A fixed-capacity byte string (ASCII text), for a `no_std` message layer.

/// Up to `N` bytes of text. Pushing past the end is refused (`false`), and
/// the text keeps what fitted.
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct Text<const N: usize> {
    buf: [u8; N],
    len: usize,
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
    pub const fn new() -> Self {
        Text {
            buf: [0; N],
            len: 0,
        }
    }

    /// The text of `s`, if it fits.
    pub fn from(s: &[u8]) -> Option<Self> {
        let mut t = Self::new();
        if t.push_bytes(s) {
            Some(t)
        } else {
            None
        }
    }

    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.len]
    }

    /// The text as a `str` (it is ASCII by construction; anything else
    /// reads as empty).
    pub fn as_str(&self) -> &str {
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn clear(&mut self) {
        self.len = 0;
    }

    pub fn push(&mut self, c: u8) -> bool {
        if self.len == N {
            return false;
        }
        self.buf[self.len] = c;
        self.len += 1;
        true
    }

    pub fn push_bytes(&mut self, s: &[u8]) -> bool {
        if self.len + s.len() > N {
            return false;
        }
        self.buf[self.len..self.len + s.len()].copy_from_slice(s);
        self.len += s.len();
        true
    }

    pub fn push_str(&mut self, s: &str) -> bool {
        self.push_bytes(s.as_bytes())
    }

    /// A signed number in decimal.
    pub fn push_int(&mut self, v: i32) -> bool {
        let mut d = [0u8; 11];
        let mut n = 0;
        let neg = v < 0;
        let mut u = v.unsigned_abs();
        loop {
            d[n] = b'0' + (u % 10) as u8;
            n += 1;
            u /= 10;
            if u == 0 {
                break;
            }
        }
        if neg && !self.push(b'-') {
            return false;
        }
        while n > 0 {
            n -= 1;
            if !self.push(d[n]) {
                return false;
            }
        }
        true
    }

    /// Keep the first `n` bytes.
    pub fn truncate(&mut self, n: usize) {
        self.len = self.len.min(n);
    }

    /// Drop the first `n` bytes.
    pub fn drop_front(&mut self, n: usize) {
        let n = n.min(self.len);
        self.buf.copy_within(n..self.len, 0);
        self.len -= n;
    }

    /// Put `s` in front, if it fits.
    pub fn prepend(&mut self, s: &[u8]) -> bool {
        if self.len + s.len() > N {
            return false;
        }
        self.buf.copy_within(0..self.len, s.len());
        self.buf[..s.len()].copy_from_slice(s);
        self.len += s.len();
        true
    }

    /// Insert one byte at `at` (at most the length), if it fits.
    pub fn insert(&mut self, at: usize, c: u8) -> bool {
        if self.len == N || at > self.len {
            return false;
        }
        self.buf.copy_within(at..self.len, at + 1);
        self.buf[at] = c;
        self.len += 1;
        true
    }

    /// Remove the byte at `at`.
    pub fn remove(&mut self, at: usize) {
        if at < self.len {
            self.buf.copy_within(at + 1..self.len, at);
            self.len -= 1;
        }
    }
}

/// Is `c` white space (as C's `isspace` in the "C" locale)?
pub fn is_space(c: u8) -> bool {
    matches!(c, b' ' | b'\t' | b'\n' | b'\r' | 0x0B | 0x0C)
}

/// `s` without white space in front.
pub fn trim_left(s: &[u8]) -> &[u8] {
    let n = s.iter().take_while(|&&c| is_space(c)).count();
    &s[n..]
}

/// `s` without white space at the end.
pub fn trim_right(s: &[u8]) -> &[u8] {
    let n = s.iter().rev().take_while(|&&c| is_space(c)).count();
    &s[..s.len() - n]
}

pub fn trim(s: &[u8]) -> &[u8] {
    trim_left(trim_right(s))
}

/// Does `s` start with `p`?
pub fn starts_with(s: &[u8], p: &[u8]) -> bool {
    s.len() >= p.len() && &s[..p.len()] == p
}

/// Does `s` contain `p`?
pub fn contains(s: &[u8], p: &[u8]) -> bool {
    if p.is_empty() {
        return true;
    }
    s.windows(p.len()).any(|w| w == p)
}
