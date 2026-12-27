//! A type that holds a secret (a passphrase, a PIN, or a private key's
//! bytes). It prints as `***`, so it cannot leak into the log or a `Debug`
//! line, and it is overwritten when it is dropped, so a used key does not
//! sit in RAM (docs/LOGGING_DESIGN.md B4.4, B5.7).
//!
//! Without `unsafe` the overwrite cannot be a volatile store (the crate
//! forbids `unsafe`), so a compiler could in theory leave it out; the bytes
//! are given to `black_box` after the loop, which it takes for a reader. On the
//! radio the firmware also drops the page's RAM after use (B5.7). Tested:
//! the bytes read back as zero after `wipe`, which is what a caller that
//! lends its own buffer can check.

use core::fmt;
use core::sync::atomic::{compiler_fence, Ordering};

/// A fixed-capacity secret of at most `N` bytes.
#[derive(Clone)]
pub struct Secret<const N: usize> {
    buf: [u8; N],
    len: usize,
}

impl<const N: usize> Secret<N> {
    /// An empty secret.
    pub const fn empty() -> Self {
        Secret {
            buf: [0u8; N],
            len: 0,
        }
    }

    /// Copy `bytes` into a new secret. Bytes past `N` are dropped and the
    /// result is marked truncated by returning `false` in the tuple's
    /// second field; callers that must not truncate check it.
    pub fn from_bytes(bytes: &[u8]) -> (Self, bool) {
        let mut s = Secret::empty();
        let n = bytes.len().min(N);
        if let (Some(dst), Some(src)) = (s.buf.get_mut(..n), bytes.get(..n)) {
            dst.copy_from_slice(src);
        }
        s.len = n;
        (s, bytes.len() <= N)
    }

    /// `len` zeros (at most `N`), to be written into.
    pub(crate) fn zeros(len: usize) -> Self {
        Secret {
            buf: [0u8; N],
            len: len.min(N),
        }
    }

    pub(crate) fn bytes_mut(&mut self) -> &mut [u8] {
        self.buf.get_mut(..self.len).unwrap_or(&mut [])
    }

    /// The secret's bytes. Kept inside the crate's own use: callers that
    /// need the material pass a `Secret` on, they do not read it out to
    /// print or store it.
    pub(crate) fn bytes(&self) -> &[u8] {
        self.buf.get(..self.len).unwrap_or(&[])
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// Overwrite the held bytes with zero now.
    pub fn wipe(&mut self) {
        for b in self.buf.iter_mut() {
            *b = 0;
        }
        self.len = 0;
        core::hint::black_box(&mut *self);
        compiler_fence(Ordering::SeqCst);
    }
}

impl<const N: usize> Drop for Secret<N> {
    fn drop(&mut self) {
        self.wipe();
    }
}

impl<const N: usize> fmt::Debug for Secret<N> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str("***")
    }
}

impl<const N: usize> fmt::Display for Secret<N> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str("***")
    }
}

impl<const N: usize> Default for Secret<N> {
    fn default() -> Self {
        Self::empty()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn prints_as_stars() {
        let (s, ok) = Secret::<32>::from_bytes(b"hunter2");
        assert!(ok);
        assert_eq!(format!("{s:?}"), "***");
        assert_eq!(format!("{s}"), "***");
    }

    #[test]
    fn holds_bytes() {
        let (s, ok) = Secret::<8>::from_bytes(b"abc");
        assert!(ok);
        assert_eq!(s.bytes(), b"abc");
        assert_eq!(s.len(), 3);
        assert!(!s.is_empty());
    }

    #[test]
    fn truncates_and_reports() {
        let (s, ok) = Secret::<4>::from_bytes(b"toolong");
        assert!(!ok);
        assert_eq!(s.bytes(), b"tool");
    }

    #[test]
    fn wipe_zeroes() {
        let (mut s, _) = Secret::<8>::from_bytes(b"secret");
        s.wipe();
        assert!(s.is_empty());
        assert_eq!(s.bytes(), b"");
        // The whole backing buffer is zero.
        assert_eq!(s.buf, [0u8; 8]);
    }
}
