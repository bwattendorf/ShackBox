//! The reframer: a fixed FIFO of canonical voice frames that accepts a
//! source mode's frames and emits them regrouped for a destination mode,
//! gated by vocoder compatibility, with the metadata mapped once.
//!
//! It never looks inside a voice frame, so a frame comes out of the
//! destination byte-identical to the source. It does not build on-air
//! bursts or network packets (sync, FEC on the non-voice fields,
//! interleave, scrambling): that stays with each mode's own packetizer.
//! Here a "group" is just the destination's `frames_per_group` voice
//! frames in order, ready for that packetizer.

use crate::meta::{map_meta, Meta, MetaLoss};
use crate::{Codec, Error, Mode, Relation, VoiceFrame};

/// Voice frames the FIFO holds (640 ms at 20 ms a frame; comfortably more
/// than any one mode's superframe).
pub const RING: usize = 32;

// placeholder used only to initialise the ring; overwritten before use
const EMPTY_FRAME: VoiceFrame = VoiceFrame::placeholder();

/// Bridges voice frames from a source mode to a destination mode by
/// reframing only. Build it with [`Reframer::new`]; it refuses a pair that
/// would need transcoding.
pub struct Reframer {
    src: Mode,
    dst: Mode,
    codec: Codec,
    ring: [VoiceFrame; RING],
    head: usize,
    count: usize,
    dropped: u32,
    meta: Meta,
    loss: MetaLoss,
}

impl Reframer {
    /// Open a reframer from `src` to `dst`. Returns `NeedsTranscode` when
    /// the two modes do not share a vocoder.
    pub fn new(src: Mode, dst: Mode) -> Result<Reframer, Error> {
        if crate::relationship(src, dst) != Relation::ReframeOnly {
            return Err(Error::NeedsTranscode);
        }
        Ok(Reframer {
            src,
            dst,
            codec: src.codec(),
            ring: [EMPTY_FRAME; RING],
            head: 0,
            count: 0,
            dropped: 0,
            meta: Meta::default(),
            loss: MetaLoss::default(),
        })
    }

    /// The source mode.
    pub const fn src(&self) -> Mode {
        self.src
    }

    /// The destination mode.
    pub const fn dst(&self) -> Mode {
        self.dst
    }

    /// Give the reframer the source stream's metadata; it maps it once to
    /// the destination mode and keeps it. Read it back with [`Self::meta`]
    /// and [`Self::loss`].
    pub fn push_meta(&mut self, src_meta: &Meta) {
        let (m, l) = map_meta(self.src, self.dst, src_meta);
        self.meta = m;
        self.loss = l;
    }

    /// The destination-mode metadata from the last [`Self::push_meta`].
    pub const fn meta(&self) -> &Meta {
        &self.meta
    }

    /// What the last [`Self::push_meta`] could not carry across.
    pub const fn loss(&self) -> &MetaLoss {
        &self.loss
    }

    /// Add one source voice frame. Its vocoder must be the source mode's,
    /// or `CodecMismatch`. If the FIFO is full the oldest frame is dropped
    /// (counted in [`Self::dropped`]) so a run-away caller stays bounded.
    pub fn push(&mut self, f: &VoiceFrame) -> Result<(), Error> {
        if f.codec() != self.codec {
            return Err(Error::CodecMismatch);
        }
        if self.count == RING {
            // drop oldest
            self.head = (self.head + 1) % RING;
            self.count -= 1;
            self.dropped = self.dropped.saturating_add(1);
        }
        let tail = (self.head + self.count) % RING;
        if let Some(slot) = self.ring.get_mut(tail) {
            *slot = *f;
            self.count += 1;
            Ok(())
        } else {
            // unreachable (tail < RING), but no panic path
            Err(Error::OutputTooSmall)
        }
    }

    /// Frames waiting in the FIFO.
    pub const fn pending(&self) -> usize {
        self.count
    }

    /// Frames dropped because the FIFO was full.
    pub const fn dropped(&self) -> u32 {
        self.dropped
    }

    /// Frames in one destination group.
    pub const fn group_len(&self) -> usize {
        self.dst.frames_per_group()
    }

    /// If a whole destination group is ready, move it into `out` (oldest
    /// first) and return how many frames. Returns 0 if not enough frames
    /// are waiting; `OutputTooSmall` if `out` cannot hold a group.
    pub fn take_group(&mut self, out: &mut [VoiceFrame]) -> Result<usize, Error> {
        let g = self.dst.frames_per_group();
        if out.len() < g {
            return Err(Error::OutputTooSmall);
        }
        if self.count < g {
            return Ok(0);
        }
        self.drain(g, out);
        Ok(g)
    }

    /// Move every waiting frame into `out` (a short final group at the end
    /// of a stream), oldest first. Returns how many; `OutputTooSmall` if
    /// `out` cannot hold them all.
    pub fn flush(&mut self, out: &mut [VoiceFrame]) -> Result<usize, Error> {
        let n = self.count;
        if out.len() < n {
            return Err(Error::OutputTooSmall);
        }
        self.drain(n, out);
        Ok(n)
    }

    /// Move `n` frames (n <= count, n <= out.len()) from the front into
    /// `out`.
    fn drain(&mut self, n: usize, out: &mut [VoiceFrame]) {
        for slot in out.iter_mut().take(n) {
            let idx = self.head;
            if let Some(f) = self.ring.get(idx) {
                *slot = *f;
            }
            self.head = (self.head + 1) % RING;
            self.count -= 1;
        }
    }
}
