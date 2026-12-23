//! Small building blocks: a fixed-size text buffer, CRC-32 and a seeded
//! random number generator. No allocation.

/// ASCII text in a fixed buffer of `N` bytes. Pushing past the end is
/// refused (returns false) rather than truncating silently.
#[derive(Clone, Copy)]
pub struct Text<const N: usize> {
    buf: [u8; N],
    len: usize,
}

/// Equal when the text is equal (bytes past the end do not count).
impl<const N: usize> PartialEq for Text<N> {
    fn eq(&self, other: &Self) -> bool {
        self.as_bytes() == other.as_bytes()
    }
}

impl<const N: usize> Eq for Text<N> {}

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

    /// Text from a string; None when it does not fit or is not ASCII.
    pub fn of(s: &str) -> Option<Self> {
        let mut t = Self::new();
        t.push_str(s).then_some(t)
    }

    pub fn clear(&mut self) {
        self.len = 0;
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// Room left, bytes.
    pub fn room(&self) -> usize {
        N - self.len
    }

    pub fn as_str(&self) -> &str {
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.buf.get(..self.len).unwrap_or(&[])
    }

    /// Add one ASCII byte; false (nothing added) when full or not ASCII.
    pub fn push(&mut self, b: u8) -> bool {
        if !b.is_ascii() {
            return false;
        }
        match self.buf.get_mut(self.len) {
            Some(slot) => {
                *slot = b;
                self.len += 1;
                true
            }
            None => false,
        }
    }

    /// Add a string; all or nothing.
    pub fn push_str(&mut self, s: &str) -> bool {
        if s.len() > self.room() || !s.is_ascii() {
            return false;
        }
        s.bytes().all(|b| self.push(b))
    }

    /// Add a space before `s` unless this is empty; all or nothing.
    pub fn push_word(&mut self, s: &str) -> bool {
        let need = s.len() + usize::from(!self.is_empty());
        if need > self.room() {
            return false;
        }
        if !self.is_empty() {
            self.push(b' ');
        }
        self.push_str(s)
    }

    /// Add a number in decimal, at least `width` digits (leading zeros).
    pub fn push_num(&mut self, n: u32, width: usize) -> bool {
        let mut d = [0u8; 10];
        let mut i = d.len();
        let mut v = n;
        loop {
            i -= 1;
            if let Some(slot) = d.get_mut(i) {
                *slot = b'0' + (v % 10) as u8;
            }
            v /= 10;
            if v == 0 || i == 0 {
                break;
            }
        }
        let digits = d.len() - i;
        for _ in digits..width {
            if !self.push(b'0') {
                return false;
            }
        }
        d.get(i..).unwrap_or(&[]).iter().all(|&b| self.push(b))
    }

    /// Drop bytes from the end down to `len`.
    pub fn truncate(&mut self, len: usize) {
        self.len = self.len.min(len);
    }
}

/// CRC-32 (IEEE 802.3, reflected 0xEDB88320, start and final XOR all ones),
/// the same as zlib's `crc32`.
pub fn crc32(data: &[u8]) -> u32 {
    let mut c = 0xFFFF_FFFFu32;
    for &b in data {
        c ^= b as u32;
        for _ in 0..8 {
            c = if c & 1 != 0 {
                (c >> 1) ^ 0xEDB8_8320
            } else {
                c >> 1
            };
        }
    }
    !c
}

/// Seeded random numbers (xorshift32 after a splitmix step of the seed):
/// the same seed always gives the same sequence. Not for anything secret.
#[derive(Clone, Copy, Debug)]
pub struct Rng(u32);

impl Rng {
    pub fn new(seed: u32) -> Self {
        let mut z = (seed as u64).wrapping_add(0x9E37_79B9_7F4A_7C15);
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        z ^= z >> 31;
        let s = (z as u32) ^ ((z >> 32) as u32);
        Rng(if s == 0 { 0x1234_5678 } else { s })
    }

    /// The generator's state, to save a game in progress.
    pub fn state(&self) -> u32 {
        self.0
    }

    /// A generator that continues from a saved [`Rng::state`]. A state of
    /// 0 (which xorshift cannot leave) is replaced, so it never sticks.
    pub fn from_state(state: u32) -> Self {
        Rng(if state == 0 { 0x1234_5678 } else { state })
    }

    pub fn next_u32(&mut self) -> u32 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        self.0 = x;
        x
    }

    /// 0..n (0 when n is 0), without the modulo bias of large n.
    pub fn below(&mut self, n: u32) -> u32 {
        if n == 0 {
            return 0;
        }
        ((self.next_u32() as u64 * n as u64) >> 32) as u32
    }

    /// lo..=hi.
    pub fn range(&mut self, lo: u32, hi: u32) -> u32 {
        if hi <= lo {
            return lo;
        }
        lo + self.below(hi - lo + 1)
    }

    /// An element of a slice, or None when empty.
    pub fn pick<'a, T>(&mut self, items: &'a [T]) -> Option<&'a T> {
        items.get(self.below(items.len() as u32) as usize)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn crc_known_answer() {
        // The standard check value for "123456789".
        assert_eq!(crc32(b"123456789"), 0xCBF4_3926);
        assert_eq!(crc32(b""), 0);
    }

    #[test]
    fn text_refuses_overflow_and_non_ascii() {
        let mut t = Text::<5>::new();
        assert!(t.push_str("AB"));
        assert!(!t.push_str("CDEF"));
        assert_eq!(t.as_str(), "AB");
        assert!(t.push_word("CD"));
        assert_eq!(t.as_str(), "AB CD");
        assert!(!t.push(b'X'));
        let mut u = Text::<8>::new();
        assert!(!u.push_str("é"));
        assert!(u.push_num(7, 3));
        assert_eq!(u.as_str(), "007");
        assert!(u.push_num(1234, 0));
        assert_eq!(u.as_str(), "0071234");
        assert!(!u.push_num(56, 0));
        // Equality ignores what is left past the end.
        let mut a = Text::<8>::of("ABCD").unwrap();
        a.truncate(2);
        assert_eq!(a, Text::<8>::of("AB").unwrap());
    }

    #[test]
    fn rng_restored_from_its_state_continues_the_same_sequence() {
        let mut a = Rng::new(7);
        for _ in 0..13 {
            a.next_u32();
        }
        let mut b = Rng::from_state(a.state());
        let va: Vec<u32> = (0..50).map(|_| a.next_u32()).collect();
        let vb: Vec<u32> = (0..50).map(|_| b.next_u32()).collect();
        assert_eq!(va, vb);
        // A zero state does not lock the generator at zero.
        let mut z = Rng::from_state(0);
        assert!((0..10).any(|_| z.next_u32() != 0));
    }

    #[test]
    fn rng_is_deterministic_and_spread() {
        let mut a = Rng::new(42);
        let mut b = Rng::new(42);
        let mut c = Rng::new(43);
        let va: Vec<u32> = (0..20).map(|_| a.next_u32()).collect();
        let vb: Vec<u32> = (0..20).map(|_| b.next_u32()).collect();
        let vc: Vec<u32> = (0..20).map(|_| c.next_u32()).collect();
        assert_eq!(va, vb);
        assert_ne!(va, vc);
        let mut r = Rng::new(0);
        let mut hist = [0u32; 10];
        for _ in 0..100_000 {
            hist[r.below(10) as usize] += 1;
        }
        for h in hist {
            assert!((9_500..10_500).contains(&h), "{hist:?}");
        }
        assert_eq!(r.below(0), 0);
        assert_eq!(r.range(5, 5), 5);
        for _ in 0..1000 {
            assert!((3..=6).contains(&r.range(3, 6)));
        }
    }
}
