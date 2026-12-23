//! A fixed-capacity UTF-8 string, cut at a character boundary when it is
//! full. Answers from the services fill these; nothing grows.

use core::fmt;

/// Up to `N` bytes of UTF-8.
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct Text<const N: usize> {
    buf: [u8; N],
    len: usize,
}

impl<const N: usize> Default for Text<N> {
    fn default() -> Self {
        Text {
            buf: [0; N],
            len: 0,
        }
    }
}

impl<const N: usize> Text<N> {
    pub const CAPACITY: usize = N;
    pub const EMPTY: Self = Text {
        buf: [0; N],
        len: 0,
    };

    pub fn new() -> Self {
        Self::default()
    }

    /// `s` as far as it fits (cut at a character boundary).
    pub fn from_str_lossy(s: &str) -> Self {
        let mut t = Self::new();
        t.push_str(s);
        t
    }

    pub fn as_str(&self) -> &str {
        // Only whole UTF-8 characters are ever stored.
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.buf.get(..self.len).unwrap_or(&[])
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn clear(&mut self) {
        self.buf = [0; N];
        self.len = 0;
    }

    /// Append one character if it fits whole; false if it did not.
    pub fn push(&mut self, c: char) -> bool {
        let mut tmp = [0u8; 4];
        let s = c.encode_utf8(&mut tmp);
        match self.buf.get_mut(self.len..self.len + s.len()) {
            Some(dst) => {
                dst.copy_from_slice(s.as_bytes());
                self.len += s.len();
                true
            }
            None => false,
        }
    }

    /// Append as much of `s` as fits; false if anything was cut.
    pub fn push_str(&mut self, s: &str) -> bool {
        for c in s.chars() {
            if !self.push(c) {
                return false;
            }
        }
        true
    }

    /// Remove white space at both ends.
    pub fn trim(&mut self) {
        let t = Self::from_str_lossy(self.as_str().trim());
        *self = t;
    }
}

impl<const N: usize> fmt::Debug for Text<N> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        fmt::Debug::fmt(self.as_str(), f)
    }
}

impl<const N: usize> fmt::Display for Text<N> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.as_str())
    }
}

/// A call sign as the services and the radio write it: letters, digits,
/// `/` and `-` (SSID), 3 to 12 characters, upper-cased; None otherwise.
pub fn call_sign(s: &str) -> Option<Text<12>> {
    let s = s.trim();
    if !(3..=12).contains(&s.len()) {
        return None;
    }
    let mut t = Text::new();
    let mut digit = false;
    for c in s.chars() {
        if !(c.is_ascii_alphanumeric() || c == '/' || c == '-') {
            return None;
        }
        digit |= c.is_ascii_digit();
        t.push(c.to_ascii_uppercase());
    }
    digit.then_some(t)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cut_at_a_character_boundary() {
        let t = Text::<5>::from_str_lossy("abcd\u{e9}f");
        assert_eq!(t.as_str(), "abcd");
        let t = Text::<6>::from_str_lossy("abcd\u{e9}f");
        assert_eq!(t.as_str(), "abcd\u{e9}");
        let mut t = Text::<4>::new();
        assert!(t.push_str("ab"));
        assert!(!t.push_str("cde"));
        assert_eq!(t.as_str(), "abcd");
    }

    #[test]
    fn trim_and_clear() {
        let mut t = Text::<16>::from_str_lossy("  N0CALL \n");
        t.trim();
        assert_eq!(t.as_str(), "N0CALL");
        t.clear();
        assert!(t.is_empty());
    }

    #[test]
    fn call_signs() {
        assert_eq!(call_sign(" k1abc "), Some(Text::from_str_lossy("K1ABC")));
        assert_eq!(call_sign("N0CALL-9").map(|t| t.len()), Some(8));
        assert_eq!(call_sign("VE3/K1ABC").map(|t| t.len()), Some(9));
        assert!(call_sign("AB").is_none());
        assert!(call_sign("ABCDEF").is_none(), "a call has a digit");
        assert!(call_sign("K1ABC;x").is_none());
        assert!(call_sign("K1ABC&p=1").is_none());
        assert!(call_sign("K1ABCDEFGHIJK").is_none());
    }
}
