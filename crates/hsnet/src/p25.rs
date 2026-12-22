//! P25 reflector network framing (UDP 41000).
//!
//! The client logs in by sending a poll, the reflector echoes it back (the
//! accept), and voice/data frames are relayed to the other linked clients
//! verbatim. The firmware owns the socket and the IMBE/LDU frame contents;
//! this module builds the poll and unlink, reads the reflector's answers,
//! and runs the link through [`crate::link`].
//!
//! Packet layout, from the published Vexillum P25 reference
//! (<https://vexdv.io/reference/p25/>, read 2026-12-22) and the port from
//! the N6JET Digital Voice Modes Ports Guide
//! (<https://www.n6jet.com/dv-ports-guide.html>, read 2026-12-22):
//! - Poll / login, 11 bytes: `0xF0` then the callsign, 10 bytes, space
//!   padded. The reflector answers with `0xF0` and the callsign echoed; a
//!   datagram that starts with `0xF0` but is shorter than 11 bytes is not a
//!   poll.
//! - Unlink: a single `0xF1`.
//! - Voice/data: any other datagram of 1..=200 bytes, relayed byte for
//!   byte; over 200 bytes is rejected. Only byte 0 is meaningful to the
//!   network: `0x80` marks the end of a stream, and an LDU1 record `0x66`
//!   carries the 24-bit source unit id in bytes 1..=3 (big-endian), used
//!   only to credit the talker. Everything else in a data frame is opaque
//!   to the network and is the firmware's.
//! - No password or token; the reflector authenticates by callsign alone.
//!
//! The reference is explicit that it describes the Vexillum server's
//! protocol, not the P25 air interface; the frame internals past byte 0 are
//! not parsed here.

use crate::link::{Action, Link, Timers};
use crate::{call10, CallError};

/// The P25 reflector UDP port.
pub const PORT: u16 = 41000;
/// First byte of a poll / login (and of the reflector's accept echo).
pub const POLL: u8 = 0xF0;
/// A single-byte unlink.
pub const UNLINK: u8 = 0xF1;
/// Byte 0 of a data frame that ends a stream.
pub const STREAM_END: u8 = 0x80;
/// Byte 0 of an LDU1 record carrying the source unit id.
pub const LDU1: u8 = 0x66;
/// Length of a poll packet.
pub const POLL_LEN: usize = 11;
/// Largest data frame the reflector relays.
pub const MAX_FRAME: usize = 200;

/// What an incoming datagram is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Incoming {
    /// The reflector accepted our poll (echoed our callsign).
    Accept,
    /// A relayed voice/data frame.
    Data {
        /// This frame ends the stream (`byte 0 == 0x80`).
        end: bool,
        /// The 24-bit source unit id, if this is an LDU1 (`0x66`) record.
        source_id: Option<u32>,
    },
    /// Nothing we recognise.
    Junk,
}

/// Build the 11-byte poll into `out` from a 10-byte callsign field (made
/// with [`call10`]).
pub fn poll_packet(out: &mut [u8; POLL_LEN], call: &[u8; 10]) {
    out[0] = POLL;
    out[1..11].copy_from_slice(call);
}

/// A datagram from the reflector. `my_call` is the 10-byte field we polled
/// with, so an echo of a different callsign is not taken as our accept.
pub fn parse(p: &[u8], my_call: &[u8; 10]) -> Incoming {
    match p.first() {
        None => Incoming::Junk,
        Some(&POLL) => {
            if p.len() >= POLL_LEN && &p[1..11] == my_call {
                Incoming::Accept
            } else {
                // A short 0xF0, or an echo of someone else's callsign.
                Incoming::Junk
            }
        }
        Some(&b) => {
            if p.len() > MAX_FRAME {
                return Incoming::Junk;
            }
            let source_id = if b == LDU1 && p.len() >= 4 {
                Some((u32::from(p[1]) << 16) | (u32::from(p[2]) << 8) | u32::from(p[3]))
            } else {
                None
            };
            Incoming::Data {
                end: b == STREAM_END,
                source_id,
            }
        }
    }
}

/// A P25 reflector link: the callsign field and the link state machine. The
/// firmware calls [`Session::step`] each tick and [`Session::on_packet`] for
/// each datagram.
#[derive(Debug, Clone)]
pub struct Session {
    call: [u8; 10],
    link: Link,
}

impl Session {
    /// A session for `call`, off until [`Session::want`]`(true)`.
    pub fn new(call: &str, timers: Timers) -> Result<Self, CallError> {
        let mut c = [0u8; 10];
        call10(call, &mut c)?;
        Ok(Session {
            call: c,
            link: Link::new(timers),
        })
    }

    /// The link, for its state and counters.
    pub fn link(&self) -> &Link {
        &self.link
    }

    /// Ask for the link on or off.
    pub fn want(&mut self, on: bool) {
        self.link.want(on);
    }

    /// Advance the link. `net` is true while the socket can reach the
    /// reflector. Writes any packet to send into `out` and returns its
    /// length, or 0 for nothing this tick.
    pub fn step(&mut self, now: u32, net: bool, out: &mut [u8; POLL_LEN]) -> usize {
        match self.link.poll(now, net) {
            Action::Connect | Action::KeepAlive => {
                poll_packet(out, &self.call);
                POLL_LEN
            }
            Action::Disconnect => {
                out[0] = UNLINK;
                1
            }
            Action::None => 0,
        }
    }

    /// Feed a datagram from the reflector; returns what it was and updates
    /// the link.
    pub fn on_packet(&mut self, now: u32, p: &[u8]) -> Incoming {
        let what = parse(p, &self.call);
        match what {
            Incoming::Accept => self.link.accepted(now),
            Incoming::Data { .. } => self.link.heard(now),
            Incoming::Junk => {}
        }
        what
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::link::State;

    fn field(c: &str) -> [u8; 10] {
        let mut f = [0u8; 10];
        call10(c, &mut f).unwrap();
        f
    }

    #[test]
    fn poll_bytes() {
        let call = field("W1AW");
        let mut out = [0u8; POLL_LEN];
        poll_packet(&mut out, &call);
        assert_eq!(out[0], 0xF0);
        assert_eq!(&out[1..11], b"W1AW      ");
    }

    #[test]
    fn parse_accept_requires_our_callsign() {
        let me = field("W1AW");
        let mut echo = [0u8; POLL_LEN];
        poll_packet(&mut echo, &me);
        assert_eq!(parse(&echo, &me), Incoming::Accept);
        // Echo of a different callsign is not our accept.
        let other = field("K1ABC");
        let mut echo2 = [0u8; POLL_LEN];
        poll_packet(&mut echo2, &other);
        assert_eq!(parse(&echo2, &me), Incoming::Junk);
        // A short 0xF0 is not a poll.
        assert_eq!(parse(&[0xF0, b'W'], &me), Incoming::Junk);
    }

    #[test]
    fn parse_data_stream_end_and_source_id() {
        let me = field("W1AW");
        // LDU1 example frame from the reference: 0x66 then a u24 source id.
        let ldu1 = [0x66u8, 0x00, 0x12, 0x34, 0xAA];
        assert_eq!(
            parse(&ldu1, &me),
            Incoming::Data {
                end: false,
                source_id: Some(0x001234)
            }
        );
        // The reference's example data frame 0x65 00 00 01 AB CD.
        let d = [0x65u8, 0x00, 0x00, 0x01, 0xAB, 0xCD];
        assert_eq!(
            parse(&d, &me),
            Incoming::Data {
                end: false,
                source_id: None
            }
        );
        // Stream end.
        assert_eq!(
            parse(&[0x80u8, 0, 0], &me),
            Incoming::Data {
                end: true,
                source_id: None
            }
        );
    }

    #[test]
    fn parse_rejects_oversize_and_empty() {
        let me = field("W1AW");
        assert_eq!(parse(&[], &me), Incoming::Junk);
        let big = [0x65u8; MAX_FRAME + 1];
        assert_eq!(parse(&big, &me), Incoming::Junk);
        let ok = [0x65u8; MAX_FRAME];
        assert!(matches!(parse(&ok, &me), Incoming::Data { .. }));
    }

    #[test]
    fn session_connects_keepalives_unlinks() {
        let mut s = Session::new("w1aw", Timers::reflector_defaults()).unwrap();
        let mut out = [0u8; POLL_LEN];
        s.want(true);
        // First tick: send the poll.
        assert_eq!(s.step(0, true, &mut out), POLL_LEN);
        assert_eq!(out[0], 0xF0);
        // Reflector accepts.
        let me = field("W1AW");
        let mut echo = [0u8; POLL_LEN];
        poll_packet(&mut echo, &me);
        assert_eq!(s.on_packet(100, &echo), Incoming::Accept);
        assert_eq!(s.link().state(), State::Up);
        // A relayed data frame keeps it alive.
        s.on_packet(200, &[0x65, 0, 0, 1]);
        // Keep-alive after the interval re-sends the poll.
        assert_eq!(s.step(5200, true, &mut out), POLL_LEN);
        // Unlink on want(false).
        s.want(false);
        assert_eq!(s.step(5300, true, &mut out), 1);
        assert_eq!(out[0], 0xF1);
    }

    #[test]
    fn new_rejects_bad_callsign() {
        assert_eq!(
            Session::new("", Timers::reflector_defaults()).err(),
            Some(CallError::Empty)
        );
    }
}
