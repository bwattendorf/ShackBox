//! A `core::fmt::Write` into a byte slice that refuses (and leaves
//! unchanged) any write that does not fit whole.

use core::fmt::Write;

/// Writes into `buf`; `len` bytes used so far. A write that does not fit
/// returns an error and writes nothing, and sets `full`.
pub struct SliceWriter<'a> {
    pub buf: &'a mut [u8],
    pub len: usize,
    /// A write was refused.
    pub full: bool,
}

impl<'a> SliceWriter<'a> {
    pub fn new(buf: &'a mut [u8]) -> Self {
        SliceWriter {
            buf,
            len: 0,
            full: false,
        }
    }

    /// The bytes written.
    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.len]
    }

    /// Append raw bytes whole, or nothing (sets `full`).
    pub fn put(&mut self, b: &[u8]) {
        match self.buf.get_mut(self.len..self.len + b.len()) {
            Some(dst) => {
                dst.copy_from_slice(b);
                self.len += b.len();
            }
            None => self.full = true,
        }
    }
}

impl Write for SliceWriter<'_> {
    fn write_str(&mut self, s: &str) -> core::fmt::Result {
        let len = self.len;
        self.put(s.as_bytes());
        if self.len == len && !s.is_empty() {
            Err(core::fmt::Error)
        } else {
            Ok(())
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_write_that_does_not_fit_writes_nothing() {
        let mut b = [0u8; 5];
        let mut w = SliceWriter::new(&mut b);
        assert!(w.write_str("abc").is_ok());
        assert!(w.write_str("def").is_err());
        assert_eq!(w.as_bytes(), b"abc");
        assert!(w.full);
        w.put(b"xy");
        assert_eq!(w.as_bytes(), b"abcxy");
    }
}
