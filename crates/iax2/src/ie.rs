//! IAX2 information elements (RFC 5456 section 8.6). Each element is a type
//! byte, a length byte, then that many data bytes; a full frame's payload
//! is a run of them. Reading borrows the datagram; writing appends into a
//! caller's buffer.

use crate::{Error, Result};

/// Information element type numbers (RFC 5456 section 8.6). Only the ones a
/// node uses are named; others read and write as their raw number.
pub mod id {
    /// The number being called.
    pub const CALLED_NUMBER: u8 = 0x01;
    /// The calling party's number.
    pub const CALLING_NUMBER: u8 = 0x02;
    /// The calling party's name.
    pub const CALLING_NAME: u8 = 0x04;
    /// The context (dial plan) being called.
    pub const CALLED_CONTEXT: u8 = 0x05;
    /// The login name.
    pub const USERNAME: u8 = 0x06;
    /// A plain-text password (avoid; use the MD5 challenge instead).
    pub const PASSWORD: u8 = 0x07;
    /// Media formats the sender can handle (a 32-bit bitmask).
    pub const CAPABILITY: u8 = 0x08;
    /// The chosen media format (a 32-bit bitmask with one bit set).
    pub const FORMAT: u8 = 0x09;
    /// The IAX protocol version (a 16-bit number, 2).
    pub const VERSION: u8 = 0x0B;
    /// How many seconds a registration should last.
    pub const REFRESH: u8 = 0x13;
    /// The authentication methods offered (a 16-bit `AUTHMETHODS` mask).
    pub const AUTHMETHODS: u8 = 0x0E;
    /// The challenge string for MD5 or RSA authentication.
    pub const CHALLENGE: u8 = 0x0F;
    /// The MD5 challenge response (32 lower-case hex characters).
    pub const MD5_RESULT: u8 = 0x10;
    /// The sender's apparent address, as the far end sees it.
    pub const APPARENT_ADDR: u8 = 0x12;
    /// A hang-up or rejection cause string.
    pub const CAUSE: u8 = 0x16;
    /// The IAX command that was not understood.
    pub const IAX_UNKNOWN: u8 = 0x17;
    /// A numeric cause code.
    pub const CAUSECODE: u8 = 0x2E;
    /// Call token (IANA iax-parameters; Asterisk "IAX2 Security").
    pub const CALLTOKEN: u8 = 0x36;
}

/// A borrowed information element: its type and its data bytes.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Element<'a> {
    /// The element type (see [`id`]).
    pub kind: u8,
    /// The element's data (0..=255 bytes).
    pub data: &'a [u8],
}

impl Element<'_> {
    /// The data as a big-endian `u16`, or `None` if it is not exactly two
    /// bytes. Used for `VERSION`, `AUTHMETHODS` and `REFRESH`.
    pub fn as_u16(&self) -> Option<u16> {
        match self.data {
            [a, b] => Some(u16::from_be_bytes([*a, *b])),
            _ => None,
        }
    }

    /// The data as a big-endian `u32`, or `None` if it is not exactly four
    /// bytes. Used for the `CAPABILITY` and `FORMAT` format bitmasks.
    pub fn as_u32(&self) -> Option<u32> {
        match self.data {
            [a, b, c, d] => Some(u32::from_be_bytes([*a, *b, *c, *d])),
            _ => None,
        }
    }
}

/// Walk the information elements in a full-frame payload. Stops with
/// [`Error::TruncatedIe`] if an element's length runs past the end.
///
/// The iterator yields `Result<Element>`; the first error ends it.
pub struct Elements<'a> {
    rest: &'a [u8],
    done: bool,
}

impl<'a> Elements<'a> {
    /// Start iterating over `payload`.
    pub fn new(payload: &'a [u8]) -> Self {
        Elements {
            rest: payload,
            done: false,
        }
    }

    /// Find the first element of type `kind`, if any. Returns the first
    /// error encountered on the way.
    pub fn find(payload: &'a [u8], kind: u8) -> Result<Option<Element<'a>>> {
        for el in Elements::new(payload) {
            let el = el?;
            if el.kind == kind {
                return Ok(Some(el));
            }
        }
        Ok(None)
    }
}

impl<'a> Iterator for Elements<'a> {
    type Item = Result<Element<'a>>;

    fn next(&mut self) -> Option<Self::Item> {
        if self.done || self.rest.is_empty() {
            return None;
        }
        if self.rest.len() < 2 {
            self.done = true;
            return Some(Err(Error::TruncatedIe));
        }
        let kind = self.rest[0];
        let len = self.rest[1] as usize;
        let end = 2 + len;
        if self.rest.len() < end {
            self.done = true;
            return Some(Err(Error::TruncatedIe));
        }
        let data = &self.rest[2..end];
        self.rest = &self.rest[end..];
        Some(Ok(Element { kind, data }))
    }
}

/// Append information elements into a fixed buffer. Never allocates; every
/// call checks the room first and reports [`Error::Overflow`] rather than
/// writing a partial element.
pub struct Writer<'a> {
    buf: &'a mut [u8],
    used: usize,
}

impl<'a> Writer<'a> {
    /// Start writing into `buf`.
    pub fn new(buf: &'a mut [u8]) -> Self {
        Writer { buf, used: 0 }
    }

    /// Bytes written so far.
    pub fn len(&self) -> usize {
        self.used
    }

    /// Whether nothing has been written yet.
    pub fn is_empty(&self) -> bool {
        self.used == 0
    }

    /// The bytes written so far, to copy into a frame payload.
    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.used]
    }

    /// Append one element. `data` must be at most 255 bytes.
    pub fn put(&mut self, kind: u8, data: &[u8]) -> Result<()> {
        if data.len() > 255 {
            return Err(Error::Overflow);
        }
        let need = 2 + data.len();
        if self.used + need > self.buf.len() {
            return Err(Error::Overflow);
        }
        self.buf[self.used] = kind;
        self.buf[self.used + 1] = data.len() as u8;
        self.buf[self.used + 2..self.used + need].copy_from_slice(data);
        self.used += need;
        Ok(())
    }

    /// Append a two-byte (big-endian) element: `VERSION`, `AUTHMETHODS`,
    /// `REFRESH`.
    pub fn put_u16(&mut self, kind: u8, value: u16) -> Result<()> {
        self.put(kind, &value.to_be_bytes())
    }

    /// Append a four-byte (big-endian) element: `CAPABILITY`, `FORMAT`.
    pub fn put_u32(&mut self, kind: u8, value: u32) -> Result<()> {
        self.put(kind, &value.to_be_bytes())
    }

    /// Append an element with no data (a bare flag).
    pub fn put_empty(&mut self, kind: u8) -> Result<()> {
        self.put(kind, &[])
    }
}
