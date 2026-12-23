//! FX.25 receive: find a correlation tag in the bit stream, take the
//! codeblock, correct it, and pull the AX.25 frame out of it.
//!
//! Input is the received data bits after NRZI (what
//! `aprs::afsk::Demod::push` gives), one at a time. A frame is handed on
//! only when the Reed-Solomon decode succeeds AND the HDLC frame inside
//! has a good FCS, so a block with too many errors is reported as failed,
//! never as a wrong frame.
//!
//! [`Combined`] runs this next to a plain AX.25 (HDLC) receiver on the
//! same bits and gives each frame once: plain frames as before, FX.25
//! frames that the plain receiver missed, and no copy of a frame both
//! decoded.

use crate::rs::Rs;
use crate::tag::{match_tag, Code};
use aprs::crc::crc16_x25;
use aprs::hdlc;

/// Tag bits allowed wrong by default. The tags are at least 32 bits apart
/// (checked in the tests), so 8 can never confuse two of them; on random
/// bits a false start comes about once in 3 x 10^8 bits.
pub const DEFAULT_TAG_ERRORS: u32 = 8;
/// Longest frame an FX.25 block can carry (without FCS).
pub const FRAME_MAX: usize = 239;

/// What a call to `push` found.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// A frame (without FCS) of `len` bytes is in `frame()`.
    Frame {
        len: usize,
        /// Bytes the Reed-Solomon decoder changed.
        corrected: u8,
        tag: u8,
        /// Bits of the tag that were wrong.
        tag_errors: u8,
    },
    /// A tag was found but the block could not be corrected, or held no
    /// frame with a good FCS.
    Failed { tag: u8 },
}

/// Running counts.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    pub tags: u32,
    pub frames: u32,
    pub corrected_bytes: u32,
    pub uncorrectable: u32,
    pub no_frame: u32,
}

pub struct Receiver {
    reg: u64,
    seen: u8,
    code: Option<Code>,
    tag_errors: u8,
    block: [u8; 255],
    nbytes: usize,
    acc: u8,
    nbits: u8,
    max_tag_errors: u32,
    frame: [u8; FRAME_MAX],
    counts: Counts,
}

impl Receiver {
    pub const fn new() -> Self {
        Receiver {
            reg: 0,
            seen: 0,
            code: None,
            tag_errors: 0,
            block: [0; 255],
            nbytes: 0,
            acc: 0,
            nbits: 0,
            max_tag_errors: DEFAULT_TAG_ERRORS,
            frame: [0; FRAME_MAX],
            counts: Counts {
                tags: 0,
                frames: 0,
                corrected_bytes: 0,
                uncorrectable: 0,
                no_frame: 0,
            },
        }
    }

    pub fn reset(&mut self) {
        let t = self.max_tag_errors;
        *self = Receiver::new();
        self.max_tag_errors = t;
    }

    /// Tag bits allowed wrong (0..=12; larger values are taken as 12).
    pub fn set_tag_errors(&mut self, n: u32) {
        self.max_tag_errors = n.min(12);
    }

    pub fn counts(&self) -> Counts {
        self.counts
    }

    /// The frame of the last `Event::Frame`.
    pub fn frame(&self) -> &[u8] {
        &self.frame
    }

    /// One received bit (after NRZI).
    pub fn push(&mut self, bit: u8) -> Option<Event> {
        let bit = bit & 1;
        match self.code {
            None => {
                // Sent low byte first, LSB first: the first bit ends up as
                // bit 0 after 64 shifts.
                self.reg = (self.reg >> 1) | ((bit as u64) << 63);
                if self.seen < 64 {
                    self.seen += 1;
                    if self.seen < 64 {
                        return None;
                    }
                }
                if let Some((c, d)) = match_tag(self.reg, self.max_tag_errors) {
                    self.code = Some(*c);
                    self.tag_errors = d as u8;
                    self.nbytes = 0;
                    self.nbits = 0;
                    self.acc = 0;
                    self.counts.tags += 1;
                }
                None
            }
            Some(code) => {
                self.acc = (self.acc >> 1) | (bit << 7);
                self.nbits += 1;
                if self.nbits < 8 {
                    return None;
                }
                self.nbits = 0;
                self.block[self.nbytes] = self.acc;
                self.nbytes += 1;
                if self.nbytes < code.n as usize {
                    return None;
                }
                self.code = None;
                self.seen = 0;
                Some(self.finish(code))
            }
        }
    }

    fn finish(&mut self, code: Code) -> Event {
        let n = code.n as usize;
        let k = code.k as usize;
        let failed = Event::Failed { tag: code.tag };
        let Ok(rs) = Rs::new(code.check_bytes(), 1) else {
            self.counts.uncorrectable += 1;
            return failed;
        };
        let Ok(fixed) = rs.decode(&mut self.block[..n]) else {
            self.counts.uncorrectable += 1;
            return failed;
        };
        let mut h = hdlc::Receiver::new();
        for &byte in &self.block[..k] {
            for i in 0..8 {
                if let Some(len) = h.push((byte >> i) & 1) {
                    if len <= FRAME_MAX {
                        self.frame[..len].copy_from_slice(&h.frame()[..len]);
                        self.counts.frames += 1;
                        self.counts.corrected_bytes += fixed as u32;
                        return Event::Frame {
                            len,
                            corrected: fixed as u8,
                            tag: code.tag,
                            tag_errors: self.tag_errors,
                        };
                    }
                }
            }
        }
        self.counts.no_frame += 1;
        failed
    }
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

/// What a call to `Combined::push` found.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CombinedEvent {
    /// A frame from the plain AX.25 receiver.
    Plain { len: usize },
    /// A frame only the FX.25 receiver got (or got first).
    Fx25 { len: usize, corrected: u8, tag: u8 },
    /// An FX.25 block that failed.
    Fx25Failed { tag: u8 },
}

/// A plain AX.25 receiver and an FX.25 receiver on the same bits, each
/// frame given once.
///
/// The plain receiver finds an FX.25 frame inside the codeblock, before
/// the FX.25 receiver has the whole block; so a frame the plain receiver
/// gave while that block was coming in is not given again when the block
/// is decoded. Frames sent twice (retries) are still given twice, as a
/// plain receiver would.
pub struct Combined {
    plain: hdlc::Receiver,
    fx: Receiver,
    /// CRC and length of frames the plain receiver gave during the FX.25
    /// block now coming in (the last two).
    inside: [Option<(u16, usize)>; 2],
    /// The last frame given, kept until the next one (the plain
    /// receiver's own buffer is overwritten by the bits that follow).
    out: [u8; hdlc::RX_MAX],
}

impl Combined {
    pub const fn new() -> Self {
        Combined {
            plain: hdlc::Receiver::new(),
            fx: Receiver::new(),
            inside: [None; 2],
            out: [0; hdlc::RX_MAX],
        }
    }

    pub fn reset(&mut self) {
        let t = self.fx.max_tag_errors;
        *self = Combined::new();
        self.fx.max_tag_errors = t;
    }

    pub fn fx25(&mut self) -> &mut Receiver {
        &mut self.fx
    }

    /// The frame of the last `Plain` or `Fx25` event; it stays until the
    /// next such event.
    pub fn frame(&self) -> &[u8] {
        &self.out
    }

    /// One received bit (after NRZI). At most one event a bit: when both
    /// receivers finish on the same bit (they cannot for one frame), the
    /// plain one is given and the FX.25 result is dropped.
    pub fn push(&mut self, bit: u8) -> Option<CombinedEvent> {
        let collecting = self.fx.code.is_some();
        let p = self.plain.push(bit);
        let f = self.fx.push(bit);
        if !collecting && f.is_none() {
            self.inside = [None; 2];
        }
        if let Some(len) = p {
            let fr = &self.plain.frame()[..len];
            if self.fx.code.is_some() {
                self.inside = [Some((crc16_x25(fr), len)), self.inside[0]];
            }
            self.out[..len].copy_from_slice(fr);
            return Some(CombinedEvent::Plain { len });
        }
        let ev = match f? {
            Event::Frame {
                len,
                corrected,
                tag,
                ..
            } => {
                let fr = &self.fx.frame()[..len];
                let key = Some((crc16_x25(fr), len));
                if self.inside.contains(&key) {
                    None
                } else {
                    self.out[..len].copy_from_slice(fr);
                    Some(CombinedEvent::Fx25 {
                        len,
                        corrected,
                        tag,
                    })
                }
            }
            Event::Failed { tag } => Some(CombinedEvent::Fx25Failed { tag }),
        };
        self.inside = [None; 2];
        ev
    }
}

impl Default for Combined {
    fn default() -> Self {
        Self::new()
    }
}
