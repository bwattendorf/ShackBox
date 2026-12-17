//! IL2P receive: sync word, header, payload blocks, optional CRC, back
//! to an AX.25 frame.
//!
//! Input is line bits (1 = mark tone or positive deviation; IL2P uses no
//! differential coding), one at a time. The sync word is accepted with up
//! to one wrong bit (the specification's recommendation; settable), and
//! also upside down, in which case the packet's bits are inverted (some FM
//! radios invert audio). [`Levels`] turns the NRZI-decoded bits the AX.25
//! demodulator gives back into line bits.
//!
//! A frame is given only when the header and every payload block decode
//! (and, when the trailing CRC is on, its CRC matches). Without the CRC a
//! wrong frame is possible but rare (see docs/cloud/il2p.md); with it,
//! both sides must have it on.

use crate::hamming::decode_crc;
use crate::header::{parse, FRAME_MAX, HEADER_LEN};
use crate::scramble::unscramble;
use crate::tx::{Blocks, BLOCK_PARITY, HEADER_PARITY, SYNC};
use aprs::crc::crc16_x25;
use fx25::rs::Rs;

/// Sync bits allowed wrong by default (the specification's
/// recommendation).
pub const DEFAULT_SYNC_ERRORS: u32 = 1;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// A frame (without FCS) of `len` bytes is in `frame()`.
    Frame {
        len: usize,
        /// Bytes the Reed-Solomon decoders changed (header and payload).
        corrected: u16,
        /// Type 1 (translated) header; else type 0.
        type1: bool,
        /// The packet came upside down.
        inverted: bool,
    },
    /// A good header, but a payload block could not be corrected or the
    /// CRC did not match.
    Failed,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    pub syncs: u32,
    /// Syncs whose header failed (most are false syncs in noise).
    pub bad_headers: u32,
    pub frames: u32,
    pub corrected_bytes: u32,
    pub bad_payloads: u32,
    pub bad_crcs: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum State {
    Hunt,
    Header,
    Payload,
    Crc,
}

const PAYLOAD_AIR_MAX: usize = 1023 + 5 * BLOCK_PARITY;

pub struct Receiver {
    state: State,
    reg: u32,
    seen: u8,
    invert: u8,
    acc: u8,
    nbits: u8,
    buf: [u8; PAYLOAD_AIR_MAX],
    n: usize,
    need: usize,
    frame: [u8; FRAME_MAX],
    ax25_len: usize,
    payload: usize,
    type1: bool,
    corrected: u16,
    crc_on: bool,
    max_sync_errors: u32,
    counts: Counts,
}

impl Receiver {
    pub const fn new() -> Self {
        Receiver {
            state: State::Hunt,
            reg: 0,
            seen: 0,
            invert: 0,
            acc: 0,
            nbits: 0,
            buf: [0; PAYLOAD_AIR_MAX],
            n: 0,
            need: 0,
            frame: [0; FRAME_MAX],
            ax25_len: 0,
            payload: 0,
            type1: false,
            corrected: 0,
            crc_on: false,
            max_sync_errors: DEFAULT_SYNC_ERRORS,
            counts: Counts {
                syncs: 0,
                bad_headers: 0,
                frames: 0,
                corrected_bytes: 0,
                bad_payloads: 0,
                bad_crcs: 0,
            },
        }
    }

    /// Forget any packet in progress and the counts; settings stay.
    pub fn reset(&mut self) {
        let (c, s) = (self.crc_on, self.max_sync_errors);
        *self = Receiver::new();
        self.crc_on = c;
        self.max_sync_errors = s;
    }

    /// Expect the trailing CRC after every packet (both sides must agree).
    pub fn set_trailing_crc(&mut self, on: bool) {
        self.crc_on = on;
    }

    /// Sync bits allowed wrong, 0..=3 (larger is taken as 3).
    pub fn set_sync_errors(&mut self, n: u32) {
        self.max_sync_errors = n.min(3);
    }

    pub fn counts(&self) -> Counts {
        self.counts
    }

    /// The frame of the last `Event::Frame`.
    pub fn frame(&self) -> &[u8] {
        &self.frame
    }

    fn hunt(&mut self) {
        self.state = State::Hunt;
        self.seen = 0;
    }

    fn collect(&mut self, state: State, need: usize) {
        self.state = state;
        self.need = need;
        self.n = 0;
        self.acc = 0;
        self.nbits = 0;
    }

    /// One line bit (1 = mark / positive).
    pub fn push(&mut self, bit: u8) -> Option<Event> {
        let bit = bit & 1;
        if self.state == State::Hunt {
            self.reg = ((self.reg << 1) | bit as u32) & 0xFF_FFFF;
            if self.seen < 24 {
                self.seen += 1;
                return None;
            }
            let d = (self.reg ^ SYNC).count_ones();
            let di = (self.reg ^ (!SYNC & 0xFF_FFFF)).count_ones();
            if d <= self.max_sync_errors || di <= self.max_sync_errors {
                self.invert = (di < d) as u8;
                self.counts.syncs += 1;
                self.collect(State::Header, HEADER_LEN + HEADER_PARITY);
            }
            return None;
        }
        self.acc = (self.acc << 1) | (bit ^ self.invert);
        self.nbits += 1;
        if self.nbits < 8 {
            return None;
        }
        self.nbits = 0;
        self.buf[self.n] = self.acc;
        self.n += 1;
        if self.n < self.need {
            return None;
        }
        match self.state {
            State::Header => self.header(),
            State::Payload => self.payload(),
            State::Crc => self.crc(),
            State::Hunt => None,
        }
    }

    fn header(&mut self) -> Option<Event> {
        let rs = Rs::new(HEADER_PARITY, 0).ok()?;
        let fixed = match rs.decode(&mut self.buf[..HEADER_LEN + HEADER_PARITY]) {
            Ok(k) => k,
            Err(_) => {
                self.counts.bad_headers += 1;
                self.hunt();
                return None;
            }
        };
        let mut h = [0u8; HEADER_LEN];
        h.copy_from_slice(&self.buf[..HEADER_LEN]);
        unscramble(&mut h);
        let Ok(p) = parse(&h, &mut self.frame) else {
            self.counts.bad_headers += 1;
            self.hunt();
            return None;
        };
        self.type1 = p.type1;
        self.ax25_len = p.ax25_len;
        self.payload = p.payload;
        self.corrected = fixed as u16;
        if !p.type1 && p.payload < 15 {
            // Type 0 must carry at least an AX.25 address and control.
            self.counts.bad_headers += 1;
            self.hunt();
            return None;
        }
        if p.payload == 0 {
            return self.payload_done();
        }
        let air = Blocks::for_payload(p.payload).air_bytes();
        self.collect(State::Payload, air);
        None
    }

    fn payload(&mut self) -> Option<Event> {
        let blocks = Blocks::for_payload(self.payload);
        let Ok(rs) = Rs::new(BLOCK_PARITY, 0) else {
            self.hunt();
            return Some(Event::Failed);
        };
        let mut at = 0;
        let mut out = self.ax25_len;
        for i in 0..blocks.count {
            let n = blocks.size(i);
            match rs.decode(&mut self.buf[at..at + n + BLOCK_PARITY]) {
                Ok(k) => self.corrected += k as u16,
                Err(_) => {
                    self.counts.bad_payloads += 1;
                    self.hunt();
                    return Some(Event::Failed);
                }
            }
            unscramble(&mut self.buf[at..at + n]);
            self.frame[out..out + n].copy_from_slice(&self.buf[at..at + n]);
            out += n;
            at += n + BLOCK_PARITY;
        }
        self.payload_done()
    }

    fn payload_done(&mut self) -> Option<Event> {
        if self.crc_on {
            self.collect(State::Crc, 4);
            return None;
        }
        Some(self.give())
    }

    fn crc(&mut self) -> Option<Event> {
        let mut b = [0u8; 4];
        b.copy_from_slice(&self.buf[..4]);
        let len = self.ax25_len + self.payload;
        if decode_crc(&b) != crc16_x25(&self.frame[..len]) {
            self.counts.bad_crcs += 1;
            self.hunt();
            return Some(Event::Failed);
        }
        Some(self.give())
    }

    fn give(&mut self) -> Event {
        self.hunt();
        self.counts.frames += 1;
        self.counts.corrected_bytes += self.corrected as u32;
        Event::Frame {
            len: self.ax25_len + self.payload,
            corrected: self.corrected,
            type1: self.type1,
            inverted: self.invert == 1,
        }
    }
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

/// Line bits back from NRZI-decoded bits (1 = no tone change): what
/// `aprs::afsk::Demod` gives. The starting level is unknown, so the
/// packet may come out inverted; the receiver handles that.
#[derive(Clone, Copy, Debug, Default)]
pub struct Levels {
    level: u8,
}

impl Levels {
    pub const fn new() -> Self {
        Levels { level: 1 }
    }

    pub fn push(&mut self, nrzi_bit: u8) -> u8 {
        if nrzi_bit & 1 == 0 {
            self.level ^= 1;
        }
        self.level
    }
}
