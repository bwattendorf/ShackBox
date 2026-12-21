//! Clearing memory that held a secret (the account password, the
//! secure-login answer, the MD5 state that hashed them).
//!
//! A plain `buf.fill(0)` just before a buffer goes out of scope is a dead
//! store the compiler may remove. These writes are volatile, followed by a
//! compiler fence, so they always happen.

use core::sync::atomic::{compiler_fence, Ordering};

/// Set every byte of `buf` to zero, in a way the optimiser keeps.
pub fn wipe(buf: &mut [u8]) {
    for b in buf.iter_mut() {
        // SAFETY: `b` is a valid, aligned, exclusive reference to a u8.
        unsafe { core::ptr::write_volatile(b, 0) };
    }
    compiler_fence(Ordering::SeqCst);
}

/// The same for 32-bit words.
pub fn wipe_u32(buf: &mut [u32]) {
    for w in buf.iter_mut() {
        // SAFETY: as above, for a u32.
        unsafe { core::ptr::write_volatile(w, 0) };
    }
    compiler_fence(Ordering::SeqCst);
}

/// A fixed buffer for a lent secret that clears itself when dropped, on
/// every path out of the function that holds it (early returns included).
#[repr(C)]
pub struct Secret<const N: usize> {
    buf: [u8; N],
    len: usize,
}

impl<const N: usize> Secret<N> {
    pub const fn new() -> Self {
        Secret {
            buf: [0; N],
            len: 0,
        }
    }

    /// The whole buffer, to be filled by a lender; then call [`Self::set_len`].
    pub fn space(&mut self) -> &mut [u8] {
        &mut self.buf
    }

    pub fn set_len(&mut self, n: usize) {
        self.len = n.min(N);
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.buf.get(..self.len).unwrap_or(&[])
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }
}

impl<const N: usize> Default for Secret<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Drop for Secret<N> {
    fn drop(&mut self) {
        wipe(&mut self.buf);
        self.len = 0;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn wipes() {
        let mut a = *b"test-not-a-password";
        wipe(&mut a);
        assert!(a.iter().all(|&b| b == 0));
        let mut w = [0xdead_beef_u32; 5];
        wipe_u32(&mut w);
        assert_eq!(w, [0; 5]);
    }

    #[test]
    fn secret_len_is_capped() {
        let mut s = Secret::<4>::new();
        s.space().copy_from_slice(b"abcd");
        s.set_len(99);
        assert_eq!(s.as_bytes(), b"abcd");
        assert!(!s.is_empty());
    }
}
