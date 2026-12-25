//! The wire framing: a byte stream in, whole frames out.
//!
//! Every frame on the link has the same three-byte header followed by its
//! payload:
//!
//! ```text
//!   byte 0 : 0xE0            frame start
//!   byte 1 : length          total bytes in the frame, this header included
//!   byte 2 : type            which command or response
//!   byte 3.. : payload        length - 3 bytes
//! ```
//!
//! The length byte counts the whole frame (the frame-start and the length
//! byte too), so a frame with no payload has length 3. A single byte holds
//! the length, so a frame is at most 255 bytes.
//!
//! [`Framer`] turns a stream of bytes — split across reads however the USB
//! driver hands them over, with any amount of line noise or a cable pulled
//! mid-frame — into whole frames. It never allocates, never reads past its
//! fixed buffer, and never panics: a byte that cannot be part of a valid
//! frame is dropped and the framer resynchronises on the next frame start.

use crate::{Error, Result, MAX_FRAME};

/// The byte every frame begins with.
pub const FRAME_START: u8 = 0xE0;

/// The three bytes before the payload: frame-start, length, type.
pub const HEADER: usize = 3;

/// Reassembles whole frames from a byte stream.
///
/// Feed it bytes with [`Framer::push_byte`] (or a slice with
/// [`Framer::feed`]); each completed frame is handed back as the whole frame
/// including its header, ready for [`crate::msg`] to parse.
#[derive(Clone)]
pub struct Framer {
    /// The frame being assembled.
    buf: [u8; MAX_FRAME],
    /// How many bytes of `buf` are filled.
    have: usize,
    /// The frame's total length once the length byte is in; 0 until then.
    need: usize,
    /// The most recently completed frame, kept apart from `buf` so a caller
    /// can read it while the next frame is already being assembled.
    done: [u8; MAX_FRAME],
    /// How many bytes of `done` are the completed frame; 0 if none.
    done_len: usize,
}

impl Default for Framer {
    fn default() -> Framer {
        Framer::new()
    }
}

impl Framer {
    /// A fresh framer, hunting for a frame start.
    pub const fn new() -> Framer {
        Framer {
            buf: [0; MAX_FRAME],
            have: 0,
            need: 0,
            done: [0; MAX_FRAME],
            done_len: 0,
        }
    }

    /// Forget any half-assembled or completed frame and start hunting for a
    /// frame start again. Use it when the link is known to have dropped
    /// (the "cable pulled" case) so a later reconnect never splices onto a
    /// stale fragment.
    pub fn reset(&mut self) {
        self.have = 0;
        self.need = 0;
        self.done_len = 0;
    }

    /// Push one byte. Returns the length of a completed frame when this byte
    /// finishes one, with the frame in [`Framer::frame`]; otherwise `None`.
    ///
    /// Garbage between frames is dropped a byte at a time, so the framer
    /// resynchronises by itself on the next `0xE0`.
    pub fn push_byte(&mut self, b: u8) -> Option<usize> {
        // A completed frame is only kept until the next byte arrives, so the
        // caller must read it right after a `Some`.
        self.done_len = 0;

        match self.have {
            0 => {
                // Hunting for the frame start. Anything else is noise.
                if b == FRAME_START {
                    self.buf[0] = FRAME_START;
                    self.have = 1;
                    self.need = 0;
                }
                None
            }
            1 => {
                // This byte is the length. It must cover at least the header.
                if (b as usize) < HEADER {
                    // Not a valid length. The frame-start we saw was noise
                    // (or the stream is misframed); start hunting again. If
                    // this very byte is a frame start, begin a new frame on
                    // it so we do not miss a back-to-back frame.
                    self.have = 0;
                    if b == FRAME_START {
                        self.buf[0] = FRAME_START;
                        self.have = 1;
                    }
                    return None;
                }
                self.buf[1] = b;
                self.need = b as usize;
                self.have = 2;
                self.maybe_complete()
            }
            _ => {
                // Collecting the type byte and the payload. `need` is always
                // <= MAX_FRAME because it came from a single byte, so this
                // index is always in range, but guard anyway so no input can
                // ever reach past the buffer.
                if let Some(slot) = self.buf.get_mut(self.have) {
                    *slot = b;
                    self.have += 1;
                    self.maybe_complete()
                } else {
                    // Should be unreachable; recover rather than panic.
                    self.have = 0;
                    None
                }
            }
        }
    }

    /// If the assembly buffer now holds a whole frame, move it to `done` and
    /// report its length.
    fn maybe_complete(&mut self) -> Option<usize> {
        if self.need >= HEADER && self.have >= self.need {
            let n = self.need;
            // n <= MAX_FRAME always (single-byte length), and have == need
            // here, so both slices are in range.
            if let (Some(src), Some(dst)) = (self.buf.get(..n), self.done.get_mut(..n)) {
                dst.copy_from_slice(src);
                self.done_len = n;
                self.have = 0;
                self.need = 0;
                return Some(n);
            }
            // Defensive: drop and resync.
            self.have = 0;
            self.need = 0;
        }
        None
    }

    /// The most recently completed frame (whole frame, header included), or
    /// `None` if the last [`Framer::push_byte`] did not finish one.
    pub fn frame(&self) -> Option<&[u8]> {
        self.done
            .get(..self.done_len)
            .filter(|_| self.done_len != 0)
    }

    /// Feed a slice, calling `on_frame` once for every complete frame it
    /// finishes. Returns how many frames were delivered. Split frames,
    /// several frames in one slice, and leading/trailing garbage are all
    /// handled.
    pub fn feed(&mut self, data: &[u8], mut on_frame: impl FnMut(&[u8])) -> usize {
        let mut count = 0;
        for &b in data {
            if self.push_byte(b).is_some() {
                if let Some(f) = self.frame() {
                    on_frame(f);
                    count += 1;
                }
            }
        }
        count
    }
}

/// Build a frame of `ty` carrying `payload` into `out`. Returns the total
/// number of bytes written. Fails if the payload is too big for a single
/// byte of length, or `out` is too small.
pub fn build(ty: u8, payload: &[u8], out: &mut [u8]) -> Result<usize> {
    let total = HEADER + payload.len();
    if total > MAX_FRAME {
        return Err(Error::PayloadTooBig);
    }
    if out.len() < total {
        return Err(Error::TooLong);
    }
    out[0] = FRAME_START;
    out[1] = total as u8;
    out[2] = ty;
    // Both slices are exactly payload.len() long and inside their buffers.
    if let Some(dst) = out.get_mut(HEADER..total) {
        dst.copy_from_slice(payload);
    }
    Ok(total)
}

/// The type byte of a whole frame, or `None` if the frame is too short to
/// have one.
pub fn frame_type(frame: &[u8]) -> Option<u8> {
    frame.get(2).copied()
}

/// The payload of a whole frame (everything after the three header bytes).
/// Returns an empty slice for a header-only frame, `None` if the frame is
/// malformed (shorter than its own length byte claims, or than the header).
pub fn payload(frame: &[u8]) -> Option<&[u8]> {
    let len = *frame.get(1)? as usize;
    if len < HEADER || frame.len() < len {
        return None;
    }
    frame.get(HEADER..len)
}
