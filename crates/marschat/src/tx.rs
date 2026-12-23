//! MarsChat beacon transmit: text to frames, and a frame to WSPR's 162
//! channel symbols.
//!
//! The frame layout is [`crate::frame`]'s, written the other way; the
//! symbols are WSPR's own ([`wspr::encode`]: convolutional code,
//! interleave, sync), so [`wspr::modulator::Modulator`] turns them into
//! frequency samples for Open705's transmit path, as for any WSPR
//! transmission.
//!
//! Only beacons (text to anyone listening) are built here: the two-way
//! chat's acknowledgements and repeats are not. The encrypted flag can
//! never be set (encryption is not allowed on amateur bands), and only the
//! characters with a code worked out from a rule (A-Z, 0-9, space; see
//! [`crate::text`]) can be sent.
//!
//! A MarsChat frame carries no callsign. The station must still identify
//! (47 CFR 97.119): the firmware hook that sends these frames has to key
//! the callsign in CW after them, as MarsChat stations do.
//!
//! Symbols only: nothing here keys a radio. Whether they ever go out is
//! the firmware's transmit check (SET > Function > Transmit, OFF by
//! default; the power ceiling, 1 % by default; the SWR trip; the
//! watchdog). Not tried against mcHF's MarsChat or on the air.

use crate::frame::{crc_of, Frame, FLAG_CYRILLIC, FLAG_ENCRYPTED, FLAG_MORE};
use crate::Kind;

/// Characters a beacon holds: eight frames of five, so the frames'
/// sequence numbers (0..=7) never come round to one already in it.
pub const MAX_TEXT: usize = 40;
/// Frames a beacon of [`MAX_TEXT`] characters takes.
pub const MAX_FRAMES: usize = MAX_TEXT / 5;

/// Why a frame or beacon cannot be built.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TxError {
    /// The encrypted flag: never sent.
    Encrypted,
    /// A field out of its range (sequence numbers 0..=7, payload 30 bits).
    Field,
    /// A character with no code here (only A-Z, 0-9 and space).
    Character(u8),
    /// No text, or more than [`MAX_TEXT`] characters.
    Length,
}

/// The 50 bits of `f`, CRC included, `b0` as bit 49 (as
/// [`crate::frame::classify`] takes them). Refused: the encrypted flag,
/// and fields out of range.
pub fn encode(f: &Frame) -> Result<u64, TxError> {
    if f.flags & FLAG_ENCRYPTED != 0 {
        return Err(TxError::Encrypted);
    }
    if f.seq > 7
        || f.ack > 7
        || f.payload > 0x3FFF_FFFF
        || f.flags & !(FLAG_MORE | FLAG_CYRILLIC) != 0
    {
        return Err(TxError::Field);
    }
    let mut v: u64 = 1; // the marker
    v = (v << 2) | u64::from(f.kind.bits());
    v = (v << 3) | u64::from(f.seq);
    v = (v << 3) | u64::from(f.ack);
    v <<= 1; // not encrypted
    v = (v << 1) | u64::from(f.flags & FLAG_MORE != 0);
    v = (v << 1) | u64::from(f.flags & FLAG_CYRILLIC != 0);
    v = (v << 30) | u64::from(f.payload);
    let v = v << 8;
    Ok(v | u64::from(crc_of(v)))
}

/// The 6-bit code of an ASCII character, lower case taken as upper; `None`
/// for one with no code here.
pub fn code_of(c: u8) -> Option<u8> {
    match c.to_ascii_uppercase() {
        c @ b'A'..=b'Z' => Some(c - b'A' + 1),
        c @ b'0'..=b'9' => Some(c - b'0' + 27),
        b' ' => Some(37),
        _ => None,
    }
}

/// WSPR's 162 channel symbols (0..=3) carrying the 50 bits `bits`.
pub fn symbols(bits: u64) -> [u8; wspr::SYMBOLS] {
    wspr::encode(wspr::Packed::from_bits(bits & ((1 << 50) - 1)))
}

/// A beacon's frames: the text five characters a frame, numbered on from
/// the first sequence number given, all but the last with "more
/// fragments follow"; the last padded with the end code.
#[derive(Clone, Debug)]
pub struct Beacon {
    codes: [u8; MAX_TEXT],
    len: usize,
    seq: u8,
    next: usize,
}

impl Beacon {
    /// `text` (ASCII; A-Z, 0-9, space) as a beacon whose first frame has
    /// sequence number `seq` (0..=7; the next unused one of the station's
    /// numbering, so a listener joins them as one message).
    pub fn new(text: &[u8], seq: u8) -> Result<Beacon, TxError> {
        if text.is_empty() || text.len() > MAX_TEXT {
            return Err(TxError::Length);
        }
        if seq > 7 {
            return Err(TxError::Field);
        }
        let mut codes = [0u8; MAX_TEXT];
        for (o, &c) in codes.iter_mut().zip(text) {
            *o = code_of(c).ok_or(TxError::Character(c))?;
        }
        Ok(Beacon {
            codes,
            len: text.len(),
            seq,
            next: 0,
        })
    }

    /// Frames in the beacon.
    pub fn frames(&self) -> usize {
        self.len.div_ceil(5)
    }

    /// Frames handed out so far.
    pub fn sent(&self) -> usize {
        self.next
    }

    /// The sequence number the station's next message should start from.
    pub fn next_seq(&self) -> u8 {
        (self.seq + (self.frames() as u8)) & 7
    }

    /// Frame `i` (0..frames) as a [`Frame`].
    pub fn frame(&self, i: usize) -> Option<Frame> {
        if i >= self.frames() {
            return None;
        }
        let mut payload = 0u32;
        for k in 0..5 {
            let c = if i * 5 + k < self.len {
                self.codes.get(i * 5 + k).copied().unwrap_or(0)
            } else {
                0
            };
            payload = (payload << 6) | u32::from(c);
        }
        Some(Frame {
            kind: Kind::Beacon,
            seq: (self.seq + i as u8) & 7,
            ack: 0,
            flags: if i + 1 < self.frames() { FLAG_MORE } else { 0 },
            payload,
        })
    }

    /// The next frame's 50 bits (one frame a two-minute WSPR slot), or
    /// `None` when all are out.
    pub fn next_bits(&mut self) -> Option<u64> {
        let f = self.frame(self.next)?;
        self.next += 1;
        encode(&f).ok()
    }
}
