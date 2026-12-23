//! 9600 baud G3RUH discriminator samples to AX.25 frames.
//!
//! [`Slicer`](crate::slicer::Slicer) points, their signs as levels, the
//! G3RUH descrambler, NRZI decoding and `aprs::hdlc`; frames with a good
//! FCS wait in a small queue. The discriminator's polarity does not
//! matter (see [`scramble`](crate::scramble)). Receive only.

use crate::scramble::{Descrambler, NrziDecoder};
use crate::slicer::{Config, Slicer};
use aprs::hdlc;

/// Frames that can wait to be read.
pub const QUEUE: usize = 4;
/// Longest frame, FCS removed.
pub const FRAME_MAX: usize = hdlc::RX_MAX;

/// Counts for a status display.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    /// Bits decided.
    pub bits: u32,
    /// Frames with a good FCS.
    pub frames: u32,
    /// Good frames dropped because the queue was full.
    pub dropped: u32,
}

#[derive(Clone, Copy)]
struct Slot {
    len: usize,
    buf: [u8; FRAME_MAX],
}

/// The receiver. About 2 kB.
pub struct Receiver {
    slicer: Slicer,
    desc: Descrambler,
    nrzi: NrziDecoder,
    hdlc: hdlc::Receiver,
    q: [Slot; QUEUE],
    q_head: usize,
    q_n: usize,
    counts: Counts,
}

impl Receiver {
    /// A receiver for discriminator samples at `rate` Hz (24000 or more:
    /// at least 2.5 points a bit). `None` if refused.
    pub fn new(rate: u32) -> Option<Self> {
        if rate < 24_000 {
            return None;
        }
        Some(Receiver {
            slicer: Slicer::new(Config::g3ruh(rate))?,
            desc: Descrambler::new(),
            nrzi: NrziDecoder::new(),
            hdlc: hdlc::Receiver::new(),
            q: [Slot {
                len: 0,
                buf: [0; FRAME_MAX],
            }; QUEUE],
            q_head: 0,
            q_n: 0,
            counts: Counts::default(),
        })
    }

    /// Start again (queue and loops cleared).
    pub fn reset(&mut self) {
        self.slicer.reset();
        self.desc = Descrambler::new();
        self.nrzi = NrziDecoder::new();
        self.hdlc.reset();
        self.q_n = 0;
        self.counts = Counts::default();
    }

    /// The slicer (eye, data carrier detect, clock correction, DC).
    pub fn slicer(&self) -> &Slicer {
        &self.slicer
    }

    /// Counts so far.
    pub fn counts(&self) -> Counts {
        self.counts
    }

    /// Frames waiting to be read.
    pub fn frames_waiting(&self) -> usize {
        self.q_n
    }

    /// Copy the oldest waiting frame (address field first, FCS removed)
    /// into `out` and return its length; `None` if none waits. A longer
    /// frame is cut to fit.
    pub fn read_frame(&mut self, out: &mut [u8]) -> Option<usize> {
        if self.q_n == 0 {
            return None;
        }
        let slot = self.q.get(self.q_head)?;
        let n = slot.len.min(out.len());
        out.get_mut(..n)?.copy_from_slice(slot.buf.get(..n)?);
        self.q_head = (self.q_head + 1) % QUEUE;
        self.q_n -= 1;
        Some(n)
    }

    /// Discriminator samples in (signed 16-bit; any scale, either polarity).
    pub fn push(&mut self, x: &[i16]) {
        for &s in x {
            if let Some(y) = self.slicer.push(s as f32) {
                self.bit(y);
            }
        }
    }

    fn bit(&mut self, y: f32) {
        self.counts.bits = self.counts.bits.wrapping_add(1);
        let level = (y > 0.0) as u8;
        let bit = self.nrzi.push(self.desc.push(level));
        if let Some(n) = self.hdlc.push(bit) {
            self.counts.frames = self.counts.frames.wrapping_add(1);
            if self.q_n >= QUEUE {
                self.counts.dropped = self.counts.dropped.wrapping_add(1);
                return;
            }
            let at = (self.q_head + self.q_n) % QUEUE;
            if let (Some(slot), Some(src)) = (self.q.get_mut(at), self.hdlc.frame().get(..n)) {
                if let Some(dst) = slot.buf.get_mut(..n) {
                    dst.copy_from_slice(src);
                    slot.len = n;
                    self.q_n += 1;
                }
            }
        }
    }
}
