//! Fixed-capacity text and a small writer into a caller's buffer.

/// Printable-ASCII text of at most `N` bytes. Unlike `logbook::Field`,
/// [`Text::try_set`] refuses text that is too long or not printable
/// instead of cutting it, so a form or file error is reported, not hidden.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Text<const N: usize> {
    buf: [u8; N],
    len: usize,
}

/// Why text was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum TextError {
    TooLong,
    NotPrintable,
}

impl<const N: usize> Text<N> {
    pub const fn new() -> Self {
        Text {
            buf: [0; N],
            len: 0,
        }
    }

    /// Set from `s`, refusing anything over `N` bytes or outside printable
    /// ASCII (0x20..=0x7E). On error the text is left unchanged.
    pub fn try_set(&mut self, s: &[u8]) -> Result<(), TextError> {
        if s.len() > N {
            return Err(TextError::TooLong);
        }
        if !s.iter().all(|b| (0x20..=0x7E).contains(b)) {
            return Err(TextError::NotPrintable);
        }
        self.buf[..s.len()].copy_from_slice(s);
        self.len = s.len();
        Ok(())
    }

    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.len]
    }

    pub fn as_str(&self) -> &str {
        // Only printable ASCII is ever stored.
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn len(&self) -> usize {
        self.len
    }
}

impl<const N: usize> Default for Text<N> {
    fn default() -> Self {
        Self::new()
    }
}

/// Strip spaces and tabs from both ends.
pub fn trim(mut s: &[u8]) -> &[u8] {
    while let [b' ' | b'\t', rest @ ..] = s {
        s = rest;
    }
    while let [rest @ .., b' ' | b'\t'] = s {
        s = rest;
    }
    s
}

/// A writer into a caller's buffer; running out of room is remembered.
pub struct Out<'a> {
    buf: &'a mut [u8],
    len: usize,
    full: bool,
}

impl<'a> Out<'a> {
    pub fn new(buf: &'a mut [u8]) -> Self {
        Out {
            buf,
            len: 0,
            full: false,
        }
    }

    pub fn bytes(&mut self, s: &[u8]) {
        let end = self.len + s.len();
        match self.buf.get_mut(self.len..end) {
            Some(d) if !self.full => {
                d.copy_from_slice(s);
                self.len = end;
            }
            _ => self.full = true,
        }
    }

    /// `n` in decimal with at least `min_digits` digits.
    pub fn number(&mut self, mut n: u32, min_digits: usize) {
        let mut d = [b'0'; 10];
        let mut i = d.len();
        while i > 0 && (n > 0 || d.len() - i < min_digits.max(1)) {
            i -= 1;
            d[i] = b'0' + (n % 10) as u8;
            n /= 10;
        }
        self.bytes(&d[i..]);
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// The length written, or `None` if anything did not fit.
    pub fn done(self) -> Option<usize> {
        (!self.full).then_some(self.len)
    }
}

/// Is `d` a real calendar date, YYYYMMDD (1900..2999)?
pub fn valid_date(d: u32) -> bool {
    let (y, m, day) = (d / 10_000, d / 100 % 100, d % 100);
    if !(1900..=2999).contains(&y) || !(1..=12).contains(&m) || day == 0 {
        return false;
    }
    let leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    let days = match m {
        2 if leap => 29,
        2 => 28,
        4 | 6 | 9 | 11 => 30,
        _ => 31,
    };
    day <= days
}

/// Is `t` a time of day, HHMMSS?
pub fn valid_hhmmss(t: u32) -> bool {
    t < 240_000 && t / 100 % 100 < 60 && t % 100 < 60
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn text_refuses_rather_than_cuts() {
        let mut t: Text<4> = Text::new();
        assert_eq!(t.try_set(b"ABCD"), Ok(()));
        assert_eq!(t.try_set(b"ABCDE"), Err(TextError::TooLong));
        assert_eq!(t.as_bytes(), b"ABCD", "unchanged after a refusal");
        assert_eq!(t.try_set(b"A\tB"), Err(TextError::NotPrintable));
        assert_eq!(t.as_str(), "ABCD");
    }

    #[test]
    fn writer_reports_overflow() {
        let mut b = [0u8; 4];
        let mut o = Out::new(&mut b);
        o.bytes(b"ab");
        o.number(7, 2);
        assert_eq!(o.done(), Some(4));
        assert_eq!(&b, b"ab07");
        let mut b = [0u8; 3];
        let mut o = Out::new(&mut b);
        o.bytes(b"ab");
        o.number(123, 1);
        o.bytes(b"c");
        assert_eq!(o.done(), None);
    }

    #[test]
    fn dates_and_times() {
        assert!(valid_date(20240229));
        assert!(!valid_date(20230229));
        assert!(!valid_date(20261231 + 1));
        assert!(valid_hhmmss(235959));
        assert!(!valid_hhmmss(240000));
        assert!(!valid_hhmmss(126000));
        assert_eq!(trim(b"  a b \t"), b"a b");
        assert_eq!(trim(b"   "), b"");
    }
}
