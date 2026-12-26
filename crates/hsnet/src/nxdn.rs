//! NXDN reflector network framing (UDP 41400).
//!
//! The client logs in with a tagged poll carrying its callsign and a
//! talkgroup; the reflector echoes the poll to accept. Voice/data frames
//! carry source and destination ids and a flags byte; the firmware owns the
//! AMBE+2 contents.
//!
//! Packet layout, from the published Vexillum NXDN reference
//! (<https://vexdv.io/reference/nxdn/>, read 2026-12-22) and the port from
//! the N6JET Digital Voice Modes Ports Guide
//! (<https://www.n6jet.com/dv-ports-guide.html>, read 2026-12-22):
//! - Poll `NXDNP` and unlink `NXDNU`, 17 bytes each: the 5-byte ASCII tag,
//!   then the callsign 10 bytes space padded, then the talkgroup as a
//!   16-bit big-endian number. The reflector ignores a poll or unlink whose
//!   talkgroup is not the one it is configured for.
//! - The accept is an `NXDNP` with our callsign and talkgroup echoed.
//! - Data `NXDND`, 43 bytes: the tag, the 16-bit big-endian source id, the
//!   16-bit big-endian destination id (the talkgroup, which must match to be
//!   forwarded), a flags byte and the rest of the frame (bytes 9..=42)
//!   forwarded verbatim. Flags bit `0x01` is a group call (required, or the
//!   frame is dropped) and bit `0x08` ends the stream.
//! - No password or token.
//!
//! The reference states it is the Vexillum server's simplified protocol, not
//! the over-the-air NXDN format, and says nothing of the bytes past the
//! flags. No other source this project may use describes them (searched
//! 2026-12-25, docs/PROVENANCE.md), so where the voice is in the 33 bytes is
//! NOT known here: [`LAYOUT`] is `None` and no voice comes out. A capture
//! of real calls (tools/dv_capture.py, its `analyse`) gives the numbers for
//! that one line; everything after it is in place and tested with made-up
//! layouts.

use crate::link::{Action, Link, Timers};
use crate::voice::{copy_bits, Voice, VOICE_BYTES, VOICE_FRAMES};
use crate::{call10, CallError};

/// Where the voice is in a data frame.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Layout {
    /// Voice frames in a datagram, 1..=4.
    pub frames: u8,
    /// Bits in each: 49 (AMBE+2 without error correction) or 72 (with, as
    /// on the air).
    pub bits: u8,
    /// The bits of a byte are taken from its bottom one up.
    pub lsb_first: bool,
    /// Each frame's first bit, counted from the start of the datagram.
    pub first_bit: [u16; VOICE_FRAMES],
    /// A datagram has voice when byte `flag_at`, masked with `flag_mask`,
    /// is `flag_value` (mask 0, value 0: always).
    pub flag_at: u8,
    /// See `flag_at`.
    pub flag_mask: u8,
    /// See `flag_at`.
    pub flag_value: u8,
}

/// The voice's place: not known, so no voice is given. To be filled from
/// `dv_capture.py analyse` on a capture of real calls, and only so.
pub const LAYOUT: Option<Layout> = None;

/// First byte after the flags (what the reference calls the payload).
pub const PAYLOAD: usize = 10;

impl Layout {
    /// All its numbers make sense: voice of a known size, inside the
    /// payload.
    pub fn valid(&self) -> bool {
        (1..=VOICE_FRAMES).contains(&usize::from(self.frames))
            && (self.bits == 49 || self.bits == 72)
            && usize::from(self.flag_at) < DATA_LEN
            && self
                .first_bit
                .iter()
                .take(usize::from(self.frames))
                .all(|&b| {
                    usize::from(b) >= PAYLOAD * 8
                        && usize::from(b) + usize::from(self.bits) <= DATA_LEN * 8
                })
    }

    /// The voice frames of a data frame; `None` when it is not one, has no
    /// voice, or the layout is not [`Layout::valid`].
    pub fn voice(&self, p: &[u8]) -> Option<Voice> {
        if !self.valid() || p.len() != DATA_LEN || p.get(0..5)? != DATA {
            return None;
        }
        if p.get(usize::from(self.flag_at))? & self.flag_mask != self.flag_value {
            return None;
        }
        let mut v = Voice {
            n: self.frames,
            bits: self.bits,
            frame: [[0; VOICE_BYTES]; VOICE_FRAMES],
        };
        for (f, &b) in v
            .frame
            .iter_mut()
            .zip(&self.first_bit)
            .take(usize::from(self.frames))
        {
            if !copy_bits(p, usize::from(b), usize::from(self.bits), self.lsb_first, f) {
                return None;
            }
        }
        Some(v)
    }
}

/// The NXDN reflector UDP port.
pub const PORT: u16 = 41400;
/// Poll / login tag (and the accept echo).
pub const POLL: &[u8; 5] = b"NXDNP";
/// Unlink tag.
pub const UNLINK: &[u8; 5] = b"NXDNU";
/// Data / voice tag.
pub const DATA: &[u8; 5] = b"NXDND";
/// Length of a poll or unlink packet.
pub const POLL_LEN: usize = 17;
/// Length of a data frame.
pub const DATA_LEN: usize = 43;
/// Flags bit: group call (required on a data frame).
pub const FLAG_GROUP: u8 = 0x01;
/// Flags bit: this frame ends the stream.
pub const FLAG_END: u8 = 0x08;

/// What an incoming datagram is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Incoming {
    /// The reflector accepted our poll (echoed our callsign and talkgroup).
    Accept,
    /// A relayed voice/data frame.
    Data {
        /// Source id (the talker's NXDN id).
        source: u16,
        /// Destination id (the talkgroup).
        dest: u16,
        /// A group call (flags bit `0x01`).
        group: bool,
        /// This frame ends the stream (flags bit `0x08`).
        end: bool,
    },
    /// Nothing we recognise.
    Junk,
}

fn be16(hi: u8, lo: u8) -> u16 {
    (u16::from(hi) << 8) | u16::from(lo)
}

/// Build a 17-byte poll (`NXDNP`) or unlink (`NXDNU`) into `out`.
fn tagged(out: &mut [u8; POLL_LEN], tag: &[u8; 5], call: &[u8; 10], tg: u16) {
    out[0..5].copy_from_slice(tag);
    out[5..15].copy_from_slice(call);
    out[15] = (tg >> 8) as u8;
    out[16] = tg as u8;
}

/// Build the poll / login packet.
pub fn poll_packet(out: &mut [u8; POLL_LEN], call: &[u8; 10], tg: u16) {
    tagged(out, POLL, call, tg);
}

/// Build the unlink packet.
pub fn unlink_packet(out: &mut [u8; POLL_LEN], call: &[u8; 10], tg: u16) {
    tagged(out, UNLINK, call, tg);
}

/// A datagram from the reflector. `my_call` and `my_tg` are what we polled
/// with: an `NXDNP` echo of a different callsign or talkgroup is not our
/// accept, and a data frame for a different talkgroup is not ours.
pub fn parse(p: &[u8], my_call: &[u8; 10], my_tg: u16) -> Incoming {
    let tag = match p.get(0..5) {
        Some(t) => t,
        None => return Incoming::Junk,
    };
    if tag == POLL && p.len() == POLL_LEN {
        let call_ok = p.get(5..15) == Some(&my_call[..]);
        let tg_ok = p.get(15..17).map(|b| be16(b[0], b[1])) == Some(my_tg);
        return if call_ok && tg_ok {
            Incoming::Accept
        } else {
            Incoming::Junk
        };
    }
    if tag == DATA && p.len() == DATA_LEN {
        // Offsets are known in range because the length is DATA_LEN.
        let source = be16(p[5], p[6]);
        let dest = be16(p[7], p[8]);
        let flags = p[9];
        if dest != my_tg {
            return Incoming::Junk;
        }
        return Incoming::Data {
            source,
            dest,
            group: flags & FLAG_GROUP != 0,
            end: flags & FLAG_END != 0,
        };
    }
    Incoming::Junk
}

/// An NXDN reflector link: callsign, talkgroup and the link state machine.
#[derive(Debug, Clone)]
pub struct Session {
    call: [u8; 10],
    tg: u16,
    link: Link,
}

impl Session {
    /// A session for `call` on talkgroup `tg`, off until
    /// [`Session::want`]`(true)`.
    pub fn new(call: &str, tg: u16, timers: Timers) -> Result<Self, CallError> {
        let mut c = [0u8; 10];
        call10(call, &mut c)?;
        Ok(Session {
            call: c,
            tg,
            link: Link::new(timers),
        })
    }

    /// The link, for its state and counters.
    pub fn link(&self) -> &Link {
        &self.link
    }

    /// The talkgroup this session polls with.
    pub fn talkgroup(&self) -> u16 {
        self.tg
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
                poll_packet(out, &self.call, self.tg);
                POLL_LEN
            }
            Action::Disconnect => {
                unlink_packet(out, &self.call, self.tg);
                POLL_LEN
            }
            Action::None => 0,
        }
    }

    /// Feed a datagram from the reflector; returns what it was and updates
    /// the link.
    pub fn on_packet(&mut self, now: u32, p: &[u8]) -> Incoming {
        let what = parse(p, &self.call, self.tg);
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
    fn poll_bytes_match_reference_example() {
        // Reference example: poll for W1AW, talkgroup 65000 = 0xFD 0xE8.
        let call = field("W1AW");
        let mut out = [0u8; POLL_LEN];
        poll_packet(&mut out, &call, 65000);
        assert_eq!(&out[0..5], b"NXDNP");
        assert_eq!(&out[5..15], b"W1AW      ");
        assert_eq!(&out[15..17], &[0xFD, 0xE8]);
    }

    #[test]
    fn accept_requires_call_and_talkgroup() {
        let me = field("W1AW");
        let mut echo = [0u8; POLL_LEN];
        poll_packet(&mut echo, &me, 61000);
        assert_eq!(parse(&echo, &me, 61000), Incoming::Accept);
        // Wrong talkgroup echoed back: not our accept.
        assert_eq!(parse(&echo, &me, 65000), Incoming::Junk);
        // Wrong callsign.
        let other = field("K1ABC");
        let mut e2 = [0u8; POLL_LEN];
        poll_packet(&mut e2, &other, 61000);
        assert_eq!(parse(&e2, &me, 61000), Incoming::Junk);
    }

    #[test]
    fn parse_data_fields() {
        let me = field("W1AW");
        let mut d = [0u8; DATA_LEN];
        d[0..5].copy_from_slice(b"NXDND");
        d[5] = 0x00;
        d[6] = 0x64; // source 100
        d[7] = 0xFD;
        d[8] = 0xE8; // dest 65000
        d[9] = FLAG_GROUP | FLAG_END;
        assert_eq!(
            parse(&d, &me, 65000),
            Incoming::Data {
                source: 100,
                dest: 65000,
                group: true,
                end: true
            }
        );
        // For a different talkgroup it is not ours.
        assert_eq!(parse(&d, &me, 61000), Incoming::Junk);
        // Wrong length is junk.
        assert_eq!(parse(&d[..DATA_LEN - 1], &me, 65000), Incoming::Junk);
    }

    #[test]
    fn voice_layout_is_not_known() {
        // Nothing may be guessed into the product: this changes only with a
        // capture's analysis, recorded in docs/PROVENANCE.md.
        assert_eq!(LAYOUT, None);
    }

    /// A made-up layout, to test the mechanism only.
    const MADE_UP: Layout = Layout {
        frames: 3,
        bits: 49,
        lsb_first: false,
        first_bit: [97, 160, 295, 0],
        flag_at: 10,
        flag_mask: 0x0F,
        flag_value: 0x05,
    };

    #[test]
    fn layout_takes_the_bits_it_names() {
        let mut d = [0u8; DATA_LEN];
        d[0..5].copy_from_slice(DATA);
        d[10] = 0xF5;
        // frame k: bits k, k + 7, k + 14, ... set
        for (k, &f) in MADE_UP.first_bit.iter().take(3).enumerate() {
            for b in (k..49).step_by(7) {
                let at = usize::from(f) + b;
                d[at / 8] |= 0x80 >> (at % 8);
            }
        }
        let v = MADE_UP.voice(&d).unwrap();
        assert_eq!((v.n, v.bits), (3, 49));
        for (k, f) in v.frame.iter().take(3).enumerate() {
            for b in 0..88 {
                let on = f[b / 8] >> (7 - b % 8) & 1 == 1;
                assert_eq!(on, b < 49 && b % 7 == k, "frame {k} bit {b}");
            }
        }
        assert_eq!(v.frame[3], [0; 11]);
        d[10] = 0xF4; // not a voice frame
        assert_eq!(MADE_UP.voice(&d), None);
        d[10] = 0xF5;
        assert_eq!(MADE_UP.voice(&d[..42]), None);
        d[0] = b'X';
        assert_eq!(MADE_UP.voice(&d), None);
    }

    #[test]
    fn a_layout_that_can_not_be_is_refused() {
        let bad = |f: fn(&mut Layout)| {
            let mut l = MADE_UP;
            f(&mut l);
            assert!(!l.valid());
            let mut d = [0u8; DATA_LEN];
            d[0..5].copy_from_slice(DATA);
            assert_eq!(l.voice(&d), None);
        };
        assert!(MADE_UP.valid());
        bad(|l| l.frames = 0);
        bad(|l| l.frames = 5);
        bad(|l| l.bits = 48);
        bad(|l| l.first_bit[2] = 296); // one bit past the end
        bad(|l| l.first_bit[0] = 79); // in the flags
        bad(|l| l.first_bit[1] = u16::MAX);
        bad(|l| l.flag_at = 43);
    }

    #[test]
    fn session_round_trip() {
        let mut s = Session::new("w1aw", 61000, Timers::reflector_defaults()).unwrap();
        let mut out = [0u8; POLL_LEN];
        s.want(true);
        assert_eq!(s.step(0, true, &mut out), POLL_LEN);
        assert_eq!(&out[0..5], b"NXDNP");
        let me = field("W1AW");
        let mut echo = [0u8; POLL_LEN];
        poll_packet(&mut echo, &me, 61000);
        assert_eq!(s.on_packet(50, &echo), Incoming::Accept);
        assert_eq!(s.link().state(), State::Up);
        s.want(false);
        assert_eq!(s.step(60, true, &mut out), POLL_LEN);
        assert_eq!(&out[0..5], b"NXDNU");
    }
}
