//! YSF (System Fusion) reflector network framing (UDP 42000), and FCS room
//! names (FCS rooms are UDP 42001).
//!
//! The client logs in with a tagged poll carrying its callsign; the
//! reflector answers with a poll tag of its own carrying its room name (the
//! accept). Voice/data frames are relayed; a status query returns the room's
//! name, description and listener count. The firmware owns the socket and
//! the C4FM/FICH frame contents.
//!
//! Packet layout, from the published Vexillum YSF reference
//! (<https://vexdv.io/reference/ysf/>, read 2026-12-22) and the ports from
//! the N6JET Digital Voice Modes Ports Guide
//! (<https://www.n6jet.com/dv-ports-guide.html>, read 2026-12-22):
//! - Poll `YSFP` and unlink `YSFU`, 14 bytes each: the 4-byte tag then the
//!   callsign, 10 bytes space padded.
//! - The accept is a `YSFP` whose callsign field holds the reflector's room
//!   name, not ours.
//! - Status query `YSFS` (just the 4-byte tag); the reply is 42 bytes: the
//!   tag, a 5-character designator (`A`-`Z`, `0`-`9`), the room name upper
//!   cased and space padded to 16, a description space padded to 14, and the
//!   listener count as 3 ASCII digits.
//! - Data `YSFD`, 5..=200 bytes: the tag then the payload; a stream ends
//!   when the frame is at least 35 bytes and `frame[34] & 0x01` is set (the
//!   YSF FICH end-of-transmission bit position).
//! - No password or token.
//!
//! The reference is a YSFReflector-style server and is explicit that it is
//! not a complete YSF or FCS implementation; the `YSFD` payload past the
//! FICH bit is opaque here and belongs to the firmware.
//!
//! FCS rooms use a different native protocol on UDP 42001 whose connect and
//! ping byte layout is **not built here**: no citable non-GPL byte-level
//! description was available when this was written. What this module does
//! offer for FCS is room-name validation and parsing ([`fcs`]); see the
//! crate's `docs/cloud/hotspot-nets.md` note.

use crate::link::{Action, Link, Timers};
use crate::{call10, CallError};

/// The YSF reflector UDP port.
pub const PORT: u16 = 42000;
/// Poll / login tag (and the accept, carrying the room name).
pub const POLL: &[u8; 4] = b"YSFP";
/// Unlink tag.
pub const UNLINK: &[u8; 4] = b"YSFU";
/// Data / voice tag.
pub const DATA: &[u8; 4] = b"YSFD";
/// Status-query tag; the reply carries the room's name and listener count.
pub const STATUS: &[u8; 4] = b"YSFS";
/// Length of a poll or unlink packet.
pub const POLL_LEN: usize = 14;
/// Length of a status reply.
pub const STATUS_LEN: usize = 42;
/// Smallest and largest data frame.
pub const DATA_MIN: usize = 5;
pub const DATA_MAX: usize = 200;

/// A reflector's status reply.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Status {
    /// The 5-character designator (`A`-`Z`, `0`-`9`).
    pub designator: [u8; 5],
    /// The room name, upper case, space padded to 16.
    pub name: [u8; 16],
    /// The description, space padded to 14.
    pub description: [u8; 14],
    /// Listeners (the 3 ASCII digits read as a number, 0..=999).
    pub listeners: u16,
}

/// What an incoming datagram is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Incoming {
    /// The reflector accepted our poll; the room name it sent back.
    Accept {
        /// The reflector's room-name field (10 bytes, space padded).
        room: [u8; 10],
    },
    /// A relayed voice/data frame.
    Data {
        /// This frame ends the stream (`len >= 35 && frame[34] & 0x01`).
        end: bool,
    },
    /// A status reply.
    StatusReply(Status),
    /// Nothing we recognise (includes `YSFO`/`YSFI`, which are ignored).
    Junk,
}

fn tagged(out: &mut [u8; POLL_LEN], tag: &[u8; 4], call: &[u8; 10]) {
    out[0..4].copy_from_slice(tag);
    out[4..14].copy_from_slice(call);
}

/// Build the poll / login packet.
pub fn poll_packet(out: &mut [u8; POLL_LEN], call: &[u8; 10]) {
    tagged(out, POLL, call);
}

/// Build the unlink packet.
pub fn unlink_packet(out: &mut [u8; POLL_LEN], call: &[u8; 10]) {
    tagged(out, UNLINK, call);
}

/// Build the 4-byte status query.
pub fn status_query(out: &mut [u8; 4]) {
    out.copy_from_slice(STATUS);
}

fn parse_status(p: &[u8]) -> Option<Status> {
    if p.len() != STATUS_LEN || p.get(0..4) != Some(&STATUS[..]) {
        return None;
    }
    let mut designator = [0u8; 5];
    let mut name = [0u8; 16];
    let mut description = [0u8; 14];
    designator.copy_from_slice(p.get(4..9)?);
    name.copy_from_slice(p.get(9..25)?);
    description.copy_from_slice(p.get(25..39)?);
    let digits = p.get(39..42)?;
    let mut listeners = 0u16;
    for &d in digits {
        if !d.is_ascii_digit() {
            return None;
        }
        listeners = listeners
            .saturating_mul(10)
            .saturating_add(u16::from(d - b'0'));
    }
    Some(Status {
        designator,
        name,
        description,
        listeners,
    })
}

/// A datagram from the reflector.
pub fn parse(p: &[u8]) -> Incoming {
    let tag = match p.get(0..4) {
        Some(t) => t,
        None => return Incoming::Junk,
    };
    if tag == POLL && p.len() == POLL_LEN {
        let mut room = [0u8; 10];
        if let Some(r) = p.get(4..14) {
            room.copy_from_slice(r);
            return Incoming::Accept { room };
        }
        return Incoming::Junk;
    }
    if tag == STATUS {
        if let Some(s) = parse_status(p) {
            return Incoming::StatusReply(s);
        }
        return Incoming::Junk;
    }
    if tag == DATA && (DATA_MIN..=DATA_MAX).contains(&p.len()) {
        let end = p.len() >= 35 && p.get(34).map(|b| b & 0x01 != 0).unwrap_or(false);
        return Incoming::Data { end };
    }
    Incoming::Junk
}

/// A YSF reflector link: the callsign and the link state machine.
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

    /// Advance the link; write any packet into `out` and return its length,
    /// 0 for nothing.
    pub fn step(&mut self, now: u32, net: bool, out: &mut [u8; POLL_LEN]) -> usize {
        match self.link.poll(now, net) {
            Action::Connect | Action::KeepAlive => {
                poll_packet(out, &self.call);
                POLL_LEN
            }
            Action::Disconnect => {
                unlink_packet(out, &self.call);
                POLL_LEN
            }
            Action::None => 0,
        }
    }

    /// Feed a datagram from the reflector; returns what it was and updates
    /// the link.
    pub fn on_packet(&mut self, now: u32, p: &[u8]) -> Incoming {
        let what = parse(p);
        match what {
            Incoming::Accept { .. } => self.link.accepted(now),
            Incoming::Data { .. } | Incoming::StatusReply(_) => self.link.heard(now),
            Incoming::Junk => {}
        }
        what
    }
}

/// FCS room names (the rooms live on UDP 42001). Only the naming is handled
/// here; the native FCS connect/ping handshake is not built (see the module
/// docs).
pub mod fcs {
    /// The FCS reflector UDP port.
    pub const PORT: u16 = 42001;

    /// A server and room pulled from an FCS room name.
    #[derive(Debug, Clone, Copy, PartialEq, Eq)]
    pub struct Room {
        /// Server number (e.g. 4 from `FCS004...`).
        pub server: u16,
        /// Room number within that server.
        pub room: u16,
    }

    /// Parse an FCS room name. Two forms are accepted, from the N6JET
    /// description (<https://www.n6jet.com/ysf-ycs-fcs-reflectors.html>,
    /// read 2026-12-22):
    /// - `FCS` + a 3-digit server + a 2-digit room, e.g. `FCS00401`
    ///   (server 4, room 1).
    /// - `FCS` + a 3-digit server + `-` + a 2-digit room, e.g. `FCS222-41`
    ///   (server 222, room 41).
    ///
    /// Case is ignored; anything else returns `None`.
    pub fn parse(name: &str) -> Option<Room> {
        let b = name.as_bytes();
        // "FCS" prefix, case-insensitive.
        let pfx = b.get(0..3)?;
        if !pfx.eq_ignore_ascii_case(b"FCS") {
            return None;
        }
        let rest = b.get(3..)?;
        let (server_digits, room_digits): (&[u8], &[u8]) = match rest.len() {
            5 => (rest.get(0..3)?, rest.get(3..5)?),
            6 if rest.get(3) == Some(&b'-') => (rest.get(0..3)?, rest.get(4..6)?),
            _ => return None,
        };
        let server = digits_to_u16(server_digits)?;
        let room = digits_to_u16(room_digits)?;
        Some(Room { server, room })
    }

    /// True if `name` is a valid FCS room name.
    pub fn valid(name: &str) -> bool {
        parse(name).is_some()
    }

    fn digits_to_u16(d: &[u8]) -> Option<u16> {
        if d.is_empty() {
            return None;
        }
        let mut v = 0u16;
        for &c in d {
            if !c.is_ascii_digit() {
                return None;
            }
            v = v.checked_mul(10)?.checked_add(u16::from(c - b'0'))?;
        }
        Some(v)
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
    fn poll_and_unlink_bytes() {
        let call = field("W1AW");
        let mut out = [0u8; POLL_LEN];
        poll_packet(&mut out, &call);
        assert_eq!(&out[0..4], b"YSFP");
        assert_eq!(&out[4..14], b"W1AW      ");
        unlink_packet(&mut out, &call);
        assert_eq!(&out[0..4], b"YSFU");
    }

    #[test]
    fn accept_carries_room_name() {
        // Reference example: the ack echoes the room name, e.g. "VEXGO".
        let room = field("VEXGO");
        let mut ack = [0u8; POLL_LEN];
        ack[0..4].copy_from_slice(b"YSFP");
        ack[4..14].copy_from_slice(&room);
        match parse(&ack) {
            Incoming::Accept { room: r } => assert_eq!(&r, b"VEXGO     "),
            other => panic!("expected accept, got {other:?}"),
        }
    }

    #[test]
    fn status_reply_fields() {
        let mut p = [b' '; STATUS_LEN];
        p[0..4].copy_from_slice(b"YSFS");
        p[4..9].copy_from_slice(b"AB123");
        p[9..14].copy_from_slice(b"MYROO"); // rest spaces
        p[25..29].copy_from_slice(b"desc"); // rest spaces
        p[39..42].copy_from_slice(b"042");
        match parse(&p) {
            Incoming::StatusReply(s) => {
                assert_eq!(&s.designator, b"AB123");
                assert_eq!(&s.name[0..5], b"MYROO");
                assert_eq!(&s.description[0..4], b"desc");
                assert_eq!(s.listeners, 42);
            }
            other => panic!("expected status, got {other:?}"),
        }
        // Non-digit listener count is junk.
        let mut bad = p;
        bad[40] = b'x';
        assert_eq!(parse(&bad), Incoming::Junk);
    }

    #[test]
    fn data_stream_end_bit() {
        let mut d = [0u8; 40];
        d[0..4].copy_from_slice(b"YSFD");
        assert_eq!(parse(&d), Incoming::Data { end: false });
        d[34] = 0x01;
        assert_eq!(parse(&d), Incoming::Data { end: true });
        // Too short to carry the FICH bit: not an end even if byte 34 would be set.
        let mut small = [0u8; DATA_MIN];
        small[0..4].copy_from_slice(b"YSFD");
        assert_eq!(parse(&small), Incoming::Data { end: false });
        // Oversize rejected.
        let mut big = [0u8; DATA_MAX + 1];
        big[0..4].copy_from_slice(b"YSFD");
        assert_eq!(parse(&big), Incoming::Junk);
    }

    #[test]
    fn ysfo_ysfi_ignored() {
        assert_eq!(parse(b"YSFO....."), Incoming::Junk);
        assert_eq!(parse(b"YSFI"), Incoming::Junk);
        assert_eq!(parse(b"junk"), Incoming::Junk);
        assert_eq!(parse(b""), Incoming::Junk);
    }

    #[test]
    fn session_round_trip() {
        let mut s = Session::new("w1aw", Timers::reflector_defaults()).unwrap();
        let mut out = [0u8; POLL_LEN];
        s.want(true);
        assert_eq!(s.step(0, true, &mut out), POLL_LEN);
        assert_eq!(&out[0..4], b"YSFP");
        // Reflector accepts with its room name.
        let room = field("VEXGO");
        let mut ack = [0u8; POLL_LEN];
        ack[0..4].copy_from_slice(b"YSFP");
        ack[4..14].copy_from_slice(&room);
        assert!(matches!(s.on_packet(10, &ack), Incoming::Accept { .. }));
        assert_eq!(s.link().state(), State::Up);
    }

    #[test]
    fn fcs_room_names() {
        assert_eq!(
            fcs::parse("FCS00401"),
            Some(fcs::Room { server: 4, room: 1 })
        );
        assert_eq!(
            fcs::parse("fcs00310"),
            Some(fcs::Room {
                server: 3,
                room: 10
            })
        );
        assert_eq!(
            fcs::parse("FCS222-41"),
            Some(fcs::Room {
                server: 222,
                room: 41
            })
        );
        assert!(fcs::valid("FCS00401"));
        assert!(!fcs::valid("FCS004"));
        assert!(!fcs::valid("XRF001"));
        assert!(!fcs::valid("FCS0040X"));
        assert!(!fcs::valid(""));
        assert_eq!(fcs::PORT, 42001);
    }
}
