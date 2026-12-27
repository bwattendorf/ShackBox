//! Short text without the size of `core::fmt`. What does not fit is cut.

/// Up to `N - 1` characters, ended with 0 for the SDK.
#[derive(Clone, Copy)]
pub struct Text<const N: usize> {
    b: [u8; N],
    n: usize,
}

impl<const N: usize> Default for Text<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Text<N> {
    pub const fn new() -> Self {
        Text { b: [0; N], n: 0 }
    }
    pub fn clear(&mut self) {
        self.n = 0;
        self.b = [0; N];
    }
    pub fn len(&self) -> usize {
        self.n
    }
    pub fn is_empty(&self) -> bool {
        self.n == 0
    }
    pub fn byte(&mut self, c: u8) -> &mut Self {
        if self.n + 1 < N {
            if let Some(b) = self.b.get_mut(self.n) {
                *b = if (32..127).contains(&c) || c == b'\r' || c == b'\n' {
                    c
                } else {
                    b'?'
                };
                self.n += 1;
            }
        }
        self
    }
    pub fn put(&mut self, s: &str) -> &mut Self {
        for &c in s.as_bytes() {
            self.byte(c);
        }
        self
    }
    /// `v` in at least `width` places, `pad` before it.
    fn uint(&mut self, mut v: u32, width: usize, pad: u8, neg: bool) -> &mut Self {
        let mut d = [0u8; 10];
        let mut n = 0;
        for x in d.iter_mut() {
            *x = b'0' + (v % 10) as u8;
            v /= 10;
            n += 1;
            if v == 0 {
                break;
            }
        }
        let used = n + neg as usize;
        if pad == b'0' && neg {
            self.byte(b'-');
        }
        for _ in used..width {
            self.byte(pad);
        }
        if pad != b'0' && neg {
            self.byte(b'-');
        }
        for &x in d.iter().take(n).rev() {
            self.byte(x);
        }
        self
    }
    pub fn num(&mut self, v: i32) -> &mut Self {
        self.uint(v.unsigned_abs(), 0, b' ', v < 0)
    }
    /// Right-aligned in `width`.
    pub fn right(&mut self, v: i32, width: usize) -> &mut Self {
        self.uint(v.unsigned_abs(), width, b' ', v < 0)
    }
    /// With zeros before it: `two(7)` is "07".
    pub fn two(&mut self, v: u32) -> &mut Self {
        self.uint(v, 2, b'0', false)
    }
    pub fn zeros(&mut self, v: u32, width: usize) -> &mut Self {
        self.uint(v, width, b'0', false)
    }
    /// Tenths: `tenths(-32)` is "-3.2".
    pub fn tenths(&mut self, v: i32) -> &mut Self {
        if v < 0 {
            self.byte(b'-');
        }
        let u = v.unsigned_abs();
        self.uint(u / 10, 0, b' ', false).byte(b'.');
        self.byte(b'0' + (u % 10) as u8)
    }
    /// A frequency as the radio shows it: 14.078.00.
    pub fn freq(&mut self, hz: u32) -> &mut Self {
        self.uint(hz / 1_000_000, 0, b' ', false).byte(b'.');
        self.zeros(hz / 1000 % 1000, 3).byte(b'.');
        self.two(hz / 10 % 100)
    }
    /// Blanks up to `width` characters.
    pub fn pad(&mut self, width: usize) -> &mut Self {
        while self.n < width && self.n + 1 < N {
            self.byte(b' ');
        }
        self
    }
    pub fn as_bytes(&self) -> &[u8] {
        self.b.get(..self.n).unwrap_or(&[])
    }
    pub fn as_str(&self) -> &str {
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }
    /// With the 0 the SDK wants at the end.
    pub fn with_nul(&self) -> &[u8] {
        self.b.get(..self.n + 1).unwrap_or(&[0])
    }
}

impl<const N: usize> PartialEq for Text<N> {
    fn eq(&self, o: &Self) -> bool {
        self.as_bytes() == o.as_bytes()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn numbers() {
        let mut t = Text::<64>::new();
        t.num(-7).byte(b' ').right(-7, 4).byte(b' ').two(7);
        t.byte(b' ').tenths(-32).byte(b' ').tenths(5);
        t.byte(b' ').freq(14_078_000).byte(b' ').freq(10_000_050);
        t.byte(b' ').num(i32::MIN);
        assert_eq!(
            t.as_str(),
            "-7   -7 07 -3.2 0.5 14.078.00 10.000.05 -2147483648"
        );
    }

    #[test]
    fn too_long_is_cut_and_still_ended() {
        let mut t = Text::<5>::new();
        t.put("ABCDEFG");
        assert_eq!(t.as_str(), "ABCD");
        assert_eq!(t.with_nul(), b"ABCD\0");
        t.clear();
        t.put("a\x01\u{e9}");
        assert_eq!(t.as_str(), "a???");
    }
}
