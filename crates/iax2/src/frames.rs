//! IAX2 frame formats (RFC 5456 sections 8.1-8.4): the full frame, the
//! mini frame, and enough of the meta frames to tell them apart. Parsing
//! borrows the datagram and never allocates; building writes into a
//! caller's buffer.

use crate::{Error, Result};

/// The full-frame header is 12 bytes (RFC 5456 section 8.1).
pub const FULL_HEADER_LEN: usize = 12;
/// The mini-frame header is 4 bytes (RFC 5456 section 8.2).
pub const MINI_HEADER_LEN: usize = 4;

/// Frame types (RFC 5456 section 8.4). These live in byte 10 of a full
/// frame; a mini frame has no type (it is always voice).
pub mod frametype {
    /// DTMF digit.
    pub const DTMF: u8 = 0x01;
    /// Voice media.
    pub const VOICE: u8 = 0x02;
    /// Video media.
    pub const VIDEO: u8 = 0x03;
    /// Mid-call control (ring, answer, busy, hold ...): see
    /// [`super::control`].
    pub const CONTROL: u8 = 0x04;
    /// A full frame carrying nothing (used only to carry seqno/timestamp).
    pub const NULL: u8 = 0x05;
    /// IAX protocol control (NEW, ACK, PING ...): see [`super::iax`].
    pub const IAX: u8 = 0x06;
    /// Text.
    pub const TEXT: u8 = 0x07;
    /// Image.
    pub const IMAGE: u8 = 0x08;
    /// HTML.
    pub const HTML: u8 = 0x09;
    /// Comfort noise (the subclass is the level in -dBov).
    pub const COMFORT_NOISE: u8 = 0x0A;
}

/// IAX protocol subclasses (frame type [`frametype::IAX`], RFC 5456
/// section 8.4.1). Only the ones a node uses are named here; others pass
/// through as their raw number.
pub mod iax {
    /// Initiate a call.
    pub const NEW: u8 = 0x01;
    /// Are you there?
    pub const PING: u8 = 0x02;
    /// I am here (reply to PING or POKE).
    pub const PONG: u8 = 0x03;
    /// Acknowledge a full frame.
    pub const ACK: u8 = 0x04;
    /// Initiate a hang-up.
    pub const HANGUP: u8 = 0x05;
    /// Reject a call or a registration.
    pub const REJECT: u8 = 0x06;
    /// Accept a call.
    pub const ACCEPT: u8 = 0x07;
    /// Authentication required (challenge).
    pub const AUTHREQ: u8 = 0x08;
    /// Authentication reply (challenge response).
    pub const AUTHREP: u8 = 0x09;
    /// Invalid call number (no such call here).
    pub const INVAL: u8 = 0x0A;
    /// Lag request (round-trip measurement).
    pub const LAGRQ: u8 = 0x0B;
    /// Lag reply.
    pub const LAGRP: u8 = 0x0C;
    /// Register a location.
    pub const REGREQ: u8 = 0x0D;
    /// Registration challenge.
    pub const REGAUTH: u8 = 0x0E;
    /// Registration accepted.
    pub const REGACK: u8 = 0x0F;
    /// Registration rejected.
    pub const REGREJ: u8 = 0x10;
    /// Release (unregister).
    pub const REGREL: u8 = 0x11;
    /// Retransmit a lost full frame (gap).
    pub const VNAK: u8 = 0x12;
    /// Poke: is this host alive? (no call set up).
    pub const POKE: u8 = 0x1E;
    /// This command is not supported here.
    pub const UNSUPPORT: u8 = 0x21;
    /// The far end asks for the first request again, with this token.
    pub const CALLTOKEN: u8 = 0x28;
}

/// Mid-call control subclasses (frame type [`frametype::CONTROL`], RFC 5456
/// section 8.4.2).
pub mod control {
    /// Hang up the line.
    pub const HANGUP: u8 = 0x01;
    /// Ring the far end.
    pub const RINGING: u8 = 0x03;
    /// Answer.
    pub const ANSWER: u8 = 0x04;
    /// Busy.
    pub const BUSY: u8 = 0x05;
    /// Congestion.
    pub const CONGESTION: u8 = 0x08;
    /// Call progress.
    pub const PROGRESS: u8 = 0x0E;
    /// Proceeding.
    pub const PROCEEDING: u8 = 0x0F;
    /// Put the call on hold.
    pub const HOLD: u8 = 0x10;
    /// Take the call off hold.
    pub const UNHOLD: u8 = 0x11;
}

/// A decoded full-frame header (the 12 bytes before the payload). Call
/// numbers are already masked to 15 bits.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct FullHeader {
    /// The sender's call number (1..=32767).
    pub source_call: u16,
    /// The call number at the receiver (0 only in the very first `NEW`).
    pub dest_call: u16,
    /// Set when this is a retransmission of a frame already sent.
    pub retransmit: bool,
    /// Milliseconds since the call began.
    pub timestamp: u32,
    /// This frame's outbound sequence number.
    pub oseqno: u8,
    /// The next inbound sequence number the sender expects.
    pub iseqno: u8,
    /// The frame type (see [`frametype`]).
    pub frametype: u8,
    /// When set, the subclass is `1 << subclass` rather than `subclass`
    /// (so a media format bit above 127 still fits the 7-bit field).
    pub subclass_power: bool,
    /// The raw 7-bit subclass.
    pub subclass: u8,
}

impl FullHeader {
    /// The subclass as its real value: `1 << subclass` when
    /// [`Self::subclass_power`] is set, else the raw number. Used for the
    /// voice format bitmask.
    pub fn subclass_value(&self) -> u32 {
        if self.subclass_power {
            1u32 << (self.subclass & 0x1F)
        } else {
            self.subclass as u32
        }
    }
}

/// A decoded mini-frame header (the 4 bytes before the audio).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct MiniHeader {
    /// The sender's call number.
    pub source_call: u16,
    /// The low 16 bits of the call timestamp (the rest is tracked from the
    /// last full frame).
    pub timestamp: u16,
}

/// What a datagram is, once its first bytes are looked at.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    /// A reliable control or media frame with a 12-byte header.
    Full,
    /// A best-effort voice frame with a 4-byte header.
    Mini,
    /// A meta trunk frame (first 16 bits zero): recognised, not decoded.
    MetaTrunk,
    /// A meta video frame (F set, source call zero): recognised, not
    /// decoded.
    MetaVideo,
}

/// Decide what a datagram is from its first two bytes, without decoding it.
/// Returns [`Error::TooShort`] if there are not even two bytes.
pub fn classify(buf: &[u8]) -> Result<Kind> {
    if buf.len() < 2 {
        return Err(Error::TooShort);
    }
    let first16 = u16::from_be_bytes([buf[0], buf[1]]);
    // The meta indicator is the whole first 16 bits zero, the 'V' bit after
    // it: 0x8000 is a full frame from call 0 (a CALLTOKEN).
    Ok(if first16 & 0x8000 != 0 {
        Kind::Full
    } else if first16 != 0 {
        Kind::Mini
    } else if buf.get(2).is_some_and(|b| b & 0x80 != 0) {
        Kind::MetaVideo
    } else {
        Kind::MetaTrunk
    })
}

/// Parse a full frame. Returns its header and the payload (the bytes after
/// the 12-byte header, which may be empty). Errors if the datagram is not a
/// full frame or is shorter than the header.
pub fn parse_full(buf: &[u8]) -> Result<(FullHeader, &[u8])> {
    if buf.len() < FULL_HEADER_LEN {
        return Err(Error::TooShort);
    }
    if classify(buf)? != Kind::Full {
        return Err(Error::Unsupported);
    }
    let w0 = u16::from_be_bytes([buf[0], buf[1]]);
    let w1 = u16::from_be_bytes([buf[2], buf[3]]);
    let header = FullHeader {
        source_call: w0 & 0x7FFF,
        dest_call: w1 & 0x7FFF,
        retransmit: w1 & 0x8000 != 0,
        timestamp: u32::from_be_bytes([buf[4], buf[5], buf[6], buf[7]]),
        oseqno: buf[8],
        iseqno: buf[9],
        frametype: buf[10],
        subclass_power: buf[11] & 0x80 != 0,
        subclass: buf[11] & 0x7F,
    };
    Ok((header, &buf[FULL_HEADER_LEN..]))
}

/// Build a full frame into `out`, returning the total length. The payload
/// (information elements, media, or nothing) is `payload`. Errors on a call
/// number over 15 bits or a buffer too small.
pub fn build_full(out: &mut [u8], header: &FullHeader, payload: &[u8]) -> Result<usize> {
    if header.source_call > crate::MAX_CALL_NO || header.dest_call > crate::MAX_CALL_NO {
        return Err(Error::Overflow);
    }
    let total = FULL_HEADER_LEN + payload.len();
    if out.len() < total {
        return Err(Error::Overflow);
    }
    let w0 = 0x8000 | (header.source_call & 0x7FFF);
    let mut w1 = header.dest_call & 0x7FFF;
    if header.retransmit {
        w1 |= 0x8000;
    }
    out[0..2].copy_from_slice(&w0.to_be_bytes());
    out[2..4].copy_from_slice(&w1.to_be_bytes());
    out[4..8].copy_from_slice(&header.timestamp.to_be_bytes());
    out[8] = header.oseqno;
    out[9] = header.iseqno;
    out[10] = header.frametype;
    out[11] = (header.subclass & 0x7F) | if header.subclass_power { 0x80 } else { 0 };
    out[FULL_HEADER_LEN..total].copy_from_slice(payload);
    Ok(total)
}

/// Parse a mini frame: its header and the audio payload.
pub fn parse_mini(buf: &[u8]) -> Result<(MiniHeader, &[u8])> {
    if buf.len() < MINI_HEADER_LEN {
        return Err(Error::TooShort);
    }
    if classify(buf)? != Kind::Mini {
        return Err(Error::Unsupported);
    }
    let header = MiniHeader {
        source_call: u16::from_be_bytes([buf[0], buf[1]]) & 0x7FFF,
        timestamp: u16::from_be_bytes([buf[2], buf[3]]),
    };
    Ok((header, &buf[MINI_HEADER_LEN..]))
}

/// Build a mini frame into `out`, returning the total length.
pub fn build_mini(out: &mut [u8], header: &MiniHeader, audio: &[u8]) -> Result<usize> {
    if header.source_call == 0 || header.source_call > crate::MAX_CALL_NO {
        return Err(Error::Overflow);
    }
    let total = MINI_HEADER_LEN + audio.len();
    if out.len() < total {
        return Err(Error::Overflow);
    }
    // Top bit clear = mini frame; source call is nonzero so this is never
    // mistaken for a meta trunk frame.
    out[0..2].copy_from_slice(&(header.source_call & 0x7FFF).to_be_bytes());
    out[2..4].copy_from_slice(&header.timestamp.to_be_bytes());
    out[MINI_HEADER_LEN..total].copy_from_slice(audio);
    Ok(total)
}
