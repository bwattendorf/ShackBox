//! Short strings kept inline (no allocation), as printable ASCII.
//!
//! The screen's fonts are ASCII, so JSON strings are cleaned on the way
//! in: escapes are undone, any other character (UTF-8 or `\u` above 0x7E,
//! a degree sign say) becomes one `?`, control characters become a space,
//! and the text is cut at the size given.

use core::fmt;

/// Up to `N` (at most 255) bytes of printable ASCII.
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct Text<const N: usize> {
    len: u8,
    b: [u8; N],
}

impl<const N: usize> Default for Text<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> fmt::Debug for Text<N> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(
            f,
            "{:?}",
            core::str::from_utf8(self.as_bytes()).unwrap_or("?")
        )
    }
}

fn hex(b: &[u8]) -> Option<u32> {
    if b.len() != 4 {
        return None;
    }
    b.iter()
        .try_fold(0u32, |a, &c| Some(a * 16 + char::from(c).to_digit(16)?))
}

impl<const N: usize> Text<N> {
    pub const fn new() -> Self {
        Text { len: 0, b: [0; N] }
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.b.get(..usize::from(self.len)).unwrap_or(&[])
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// The capacity (`N`, or 255 if larger).
    pub const fn cap() -> usize {
        if N > 255 {
            255
        } else {
            N
        }
    }

    /// Add one byte; false when full.
    fn push(&mut self, c: u8) -> bool {
        let i = usize::from(self.len);
        if i >= Self::cap() {
            return false;
        }
        if let Some(s) = self.b.get_mut(i) {
            *s = c;
            self.len += 1;
            true
        } else {
            false
        }
    }

    fn push_char(&mut self, c: u32) -> bool {
        match c {
            0x20..=0x7e => self.push(c as u8),
            0..=0x1f | 0x7f => self.push(b' '),
            _ => self.push(b'?'),
        }
    }

    /// Plain bytes (not JSON), cleaned the same way.
    pub fn from_plain(s: &[u8]) -> Self {
        let mut t = Self::new();
        let mut i = 0;
        while let Some(&c) = s.get(i) {
            i += 1;
            let more = match c {
                0x80..=0xbf => continue, // a UTF-8 continuation byte
                0xc0..=0xff => t.push(b'?'),
                c => t.push_char(u32::from(c)),
            };
            if !more {
                break;
            }
        }
        t
    }

    /// A JSON string's raw text (between the quotes, escapes as written).
    /// A broken escape ends the text there.
    pub fn from_json(raw: &[u8]) -> Self {
        let mut t = Self::new();
        let mut i = 0;
        while let Some(&c) = raw.get(i) {
            let more = match c {
                b'\\' => {
                    let Some(&e) = raw.get(i + 1) else { break };
                    i += 2;
                    match e {
                        b'n' | b'r' | b't' | b'b' | b'f' => t.push(b' '),
                        b'u' => {
                            let Some(v) = raw.get(i..i + 4).and_then(hex) else {
                                break;
                            };
                            i += 4;
                            // A surrogate pair is one character: skip the low half.
                            if (0xd800..0xdc00).contains(&v)
                                && raw.get(i..i + 2) == Some(b"\\u")
                                && raw
                                    .get(i + 2..i + 6)
                                    .and_then(hex)
                                    .is_some_and(|l| (0xdc00..0xe000).contains(&l))
                            {
                                i += 6;
                            }
                            t.push_char(v)
                        }
                        e => t.push_char(u32::from(e)),
                    }
                }
                0x80..=0xbf => {
                    i += 1;
                    continue;
                }
                0xc0..=0xff => {
                    i += 1;
                    t.push(b'?')
                }
                c => {
                    i += 1;
                    t.push_char(u32::from(c))
                }
            };
            if !more {
                break;
            }
        }
        t
    }

    /// Copy into a C buffer of `n` bytes, NUL-terminated (cut to fit).
    pub fn copy_c(&self, out: &mut [u8]) {
        let Some(last) = out.len().checked_sub(1) else {
            return;
        };
        let s = self.as_bytes();
        let n = s.len().min(last);
        for (d, &c) in out.iter_mut().zip(s.iter().take(n)) {
            *d = c;
        }
        for d in out.iter_mut().skip(n) {
            *d = 0;
        }
    }

    /// Raw storage for the cache record: the length then `N` bytes.
    pub(crate) fn raw(&self) -> (u8, &[u8; N]) {
        (self.len, &self.b)
    }

    /// From the cache record; refuses a length past the capacity or bytes
    /// that are not printable ASCII.
    pub(crate) fn from_raw(len: u8, b: &[u8]) -> Option<Self> {
        let n = usize::from(len);
        if n > Self::cap() {
            return None;
        }
        let s = b.get(..n)?;
        if !s.iter().all(|c| (0x20..=0x7e).contains(c)) {
            return None;
        }
        let mut t = Self::new();
        for &c in s {
            t.push(c);
        }
        Some(t)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn escapes_and_utf8_are_cleaned() {
        let t: Text<40> =
            Text::from_json(br#"Snow \"heavy\"\nat 5\u00b0F \ud83c\udf28 caf\u00e9 \/ x"#);
        assert_eq!(t.as_bytes(), b"Snow \"heavy\" at 5?F ? caf? / x");
        let t: Text<40> = Text::from_plain("Dégel 3°".as_bytes());
        assert_eq!(t.as_bytes(), b"D?gel 3?");
    }

    #[test]
    fn cut_to_size_and_broken_escapes_stop() {
        let t: Text<4> = Text::from_json(b"abcdefgh");
        assert_eq!(t.as_bytes(), b"abcd");
        let t: Text<10> = Text::from_json(b"ab\\u12");
        assert_eq!(t.as_bytes(), b"ab");
        let t: Text<10> = Text::from_json(b"ab\\");
        assert_eq!(t.as_bytes(), b"ab");
        let mut c = [0xffu8; 3];
        Text::<10>::from_json(b"hello").copy_c(&mut c);
        assert_eq!(&c, b"he\0");
        Text::<10>::new().copy_c(&mut []);
    }

    #[test]
    fn raw_round_trip_refuses_bad_bytes() {
        let t: Text<8> = Text::from_plain(b"KBOS");
        let (l, b) = t.raw();
        assert_eq!(Text::<8>::from_raw(l, b), Some(t));
        assert_eq!(Text::<8>::from_raw(9, b), None);
        assert_eq!(Text::<8>::from_raw(2, &[b'a', 0]), None);
    }
}
