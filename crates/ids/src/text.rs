//! A fixed-capacity, heap-free byte string, truncated at `N` bytes.

/// Up to `N` bytes of text. Copies silently drop anything past `N`.
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct Text<const N: usize> {
    buf: [u8; N],
    len: usize,
}

impl<const N: usize> Default for Text<N> {
    fn default() -> Text<N> {
        Text {
            buf: [0; N],
            len: 0,
        }
    }
}

impl<const N: usize> Text<N> {
    /// Capacity in bytes.
    pub const CAP: usize = N;

    /// The stored bytes.
    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.len]
    }

    /// The stored bytes as UTF-8 (`""` if they are not valid UTF-8).
    pub fn as_str(&self) -> &str {
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    /// Length in bytes.
    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// Replace the contents with `src`, truncated to `N` bytes.
    pub fn set(&mut self, src: &[u8]) {
        let n = src.len().min(N);
        self.buf[..n].copy_from_slice(&src[..n]);
        self.len = n;
    }

    /// Append `src`, truncated so the total does not exceed `N`.
    pub fn push(&mut self, src: &[u8]) {
        let room = N - self.len;
        let n = src.len().min(room);
        self.buf[self.len..self.len + n].copy_from_slice(&src[..n]);
        self.len += n;
    }
}

impl<const N: usize> core::fmt::Debug for Text<N> {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        write!(f, "{:?}", self.as_str())
    }
}
