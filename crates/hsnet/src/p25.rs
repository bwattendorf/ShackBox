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
//!   to the network.
//! - No password or token; the reflector authenticates by callsign alone.
//!
//! The records inside those frames (one a datagram, one 20 ms IMBE frame
//! each) are those of the V.24 fixed station interface, which two published
//! documents describe independently (both read 2026-12-25):
//! - US patent application US 2017/0318132 A9, Table I and FIG. 4
//!   (<https://patents.google.com/patent/US20170318132A9/en>): the record
//!   types `0x62..=0x73`, which carry the voice, the link control, the
//!   encryption sync and the low speed data, and real records with the 11
//!   voice bytes of each marked;
//! - "P25NX: Worldwide P25 Repeater Linking", D. Krauss, NX4Y, TAPR Digital
//!   Communications Conference 2016, slide "Anatomy of the V24 Data"
//!   (<https://files.tapr.org/meetings/DCC_2016/>): all 18 records of a
//!   superframe with voice and source id marked, and the start and stop.
//!
//! The Vexillum page ties the two together: its source id is "the LDU1 0x66
//! record, bytes 1..=3", and its example data frame starts `65 00 00 01`,
//! both exactly as those records have them. [`RECORDS`] is the one place the
//! layout is written down. The 11 bytes are the IMBE frame's 88 parameter
//! bits u0..u7 in order, top bit first, without error correction: the
//! published records decode to one steady voice pitch, and the published
//! silence to silence (`tests` below, and the firmware's test_hs_p25.c).
//!
//! Receiving is complete with that ([`RECEIVE_PROVEN`]). Sending is not:
//! what some bytes of the records mean is not published (they are sent as
//! the published examples have them), so [`SEND_PROVEN`] stays false until
//! a capture or a test with a reflector's own echo shows it is right.

use crate::link::{Action, Link, Timers};
use crate::voice::{Voice, VOICE_BYTES};
use crate::{call10, CallError};

/// The voice records are read as published documents describe them.
pub const RECEIVE_PROVEN: bool = true;
/// Records we build have not been shown to be right on a real reflector:
/// the firmware keeps sending off while this is false.
pub const SEND_PROVEN: bool = false;

/// Type byte of a superframe's first voice record; the other 17 follow it.
pub const VOICE_FIRST: u8 = 0x62;
/// Voice records in a superframe (LDU1 then LDU2), 20 ms each.
pub const VOICE_RECORDS: usize = 18;
/// Longest record.
pub const RECORD_MAX: usize = 22;

/// The records `0x62..=0x73` in order: the length of each and where its 11
/// voice bytes start. The one table for reading and building.
pub const RECORDS: [(usize, usize); VOICE_RECORDS] = [
    (22, 10), // 62
    (14, 1),  // 63
    (17, 5),  // 64 link control 0..=2: format, manufacturer, service options
    (17, 5),  // 65 link control 3..=5: reserved, talk group
    (17, 5),  // 66 link control 6..=8: source id
    (17, 5),  // 67 its Reed-Solomon parity, in 67..=69
    (17, 5),  // 68
    (17, 5),  // 69
    (16, 4),  // 6a low speed data
    (22, 10), // 6b
    (14, 1),  // 6c
    (17, 5),  // 6d encryption sync: message indicator, in 6d..=6f
    (17, 5),  // 6e
    (17, 5),  // 6f
    (17, 5),  // 70 encryption sync: algorithm, key
    (17, 5),  // 71 its Reed-Solomon parity, in 71..=72
    (17, 5),  // 72
    (16, 4),  // 73 low speed data
];

/// The start and stop records (`0x00`), as both documents show them.
pub const START: [u8; 10] = [0x00, 0x02, 0x04, 0x0C, 0x0B, 0, 0, 0, 0, 0];
/// The stop record: only its first four bytes are looked at.
pub const STOP: [u8; 10] = [0x00, 0x02, 0x04, 0x25, 0x0B, 0, 0, 0, 0, 0];

/// Algorithm id of a call that is not encrypted.
const ALGID_CLEAR: u8 = 0x80;
/// Service options bit: the call is encrypted.
const SVC_ENCRYPTED: u8 = 0x40;

/// What a voice record says besides "a frame of the stream".
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct Record {
    /// Its place in the superframe, 0..=17.
    pub slot: u8,
    /// Its one IMBE frame, 88 bits.
    pub voice: Voice,
    /// The talk group (record `0x65`).
    pub talkgroup: Option<u16>,
    /// Encrypted or not. Clear only when record `0x70` says the algorithm is
    /// "none" (`0x80`); the service options of record `0x64` can say
    /// encrypted, never clear.
    pub encrypted: Option<bool>,
}

/// Read a voice record; `None` for anything that is not one, of exactly the
/// length [`RECORDS`] gives it.
pub fn record(p: &[u8]) -> Option<Record> {
    let ty = *p.first()?;
    let slot = ty.checked_sub(VOICE_FIRST)?;
    let &(len, at) = RECORDS.get(usize::from(slot))?;
    if p.len() != len {
        return None;
    }
    let mut r = Record {
        slot,
        ..Record::default()
    };
    r.voice.n = 1;
    r.voice.bits = 88;
    r.voice
        .frame
        .first_mut()?
        .copy_from_slice(p.get(at..at + VOICE_BYTES)?);
    match (ty, p.get(1..4)?) {
        // Group voice only (format 0): another format's bytes mean other things.
        (0x64, &[0, _, svc]) => r.encrypted = (svc & SVC_ENCRYPTED != 0).then_some(true),
        (0x65, &[_, hi, lo]) => r.talkgroup = Some(u16::from_be_bytes([hi, lo])),
        (0x70, &[alg, _, _]) => r.encrypted = Some(alg != ALGID_CLEAR),
        _ => {}
    }
    Some(r)
}

/// GF(64) product, the field polynomial x^6 + x + 1.
fn gf64(a: u8, b: u8) -> u8 {
    let (mut a, mut b, mut r) = (a & 63, b & 63, 0u8);
    while b != 0 {
        if b & 1 != 0 {
            r ^= a;
        }
        a <<= 1;
        if a & 64 != 0 {
            a ^= 0b100_0011;
        }
        b >>= 1;
    }
    r
}

/// The shortened Reed-Solomon parity of P25's link control (`N` = 12 parity
/// symbols) and encryption sync (8): the roots are alpha^1..=alpha^N.
/// `data` is taken 6 bits at a time from its top; so is the parity given.
fn rs_parity<const N: usize>(data: &[u8]) -> [u8; N] {
    // The generator polynomial, highest power first, its leading 1 left out.
    let mut g = [0u8; N];
    let mut root = 1u8;
    for i in 0..N {
        root = gf64(root, 2);
        // times (x + root)
        let mut lead = 1u8;
        for c in g.iter_mut().take(i + 1) {
            let was = *c;
            *c = was ^ gf64(lead, root);
            lead = was;
        }
    }
    let mut par = [0u8; N];
    for k in 0..data.len() * 8 / 6 {
        let mut six = [0u8; 1];
        if !crate::voice::copy_bits(data, k * 6, 6, false, &mut six) {
            break;
        }
        let fb = (six[0] >> 2) ^ par.first().copied().unwrap_or(0);
        par.rotate_left(1);
        if let Some(l) = par.last_mut() {
            *l = 0;
        }
        for (c, gc) in par.iter_mut().zip(g.iter()) {
            *c ^= gf64(fb, *gc);
        }
    }
    par
}

/// Four 6-bit symbols as three bytes.
fn three(s: &[u8]) -> [u8; 3] {
    let v = s
        .iter()
        .take(4)
        .fold(0u32, |v, &x| v << 6 | u32::from(x & 63));
    [(v >> 16) as u8, (v >> 8) as u8, v as u8]
}

/// Build the voice record of place `slot` (0..=17) into `out`, its length;
/// 0 for another slot. `voice` is the 11 bytes [`record`] gives. Bytes whose
/// meaning is not published are as the published examples have them
/// ([`SEND_PROVEN`]). Always a group call that is not encrypted.
pub fn build(
    slot: u8,
    voice: &[u8; VOICE_BYTES],
    source: u32,
    tg: u16,
    out: &mut [u8; RECORD_MAX],
) -> usize {
    let Some(&(len, at)) = RECORDS.get(usize::from(slot)) else {
        return 0;
    };
    let ty = VOICE_FIRST + slot;
    let [_, s1, s2, s3] = source.to_be_bytes();
    let [t1, t2] = tg.to_be_bytes();
    let lc = [0, 0, 0, 0, t1, t2, s1, s2, s3];
    let es = [0, 0, 0, 0, 0, 0, 0, 0, 0, ALGID_CLEAR, 0, 0];
    out.fill(0);
    let mut put = |from: usize, b: &[u8]| {
        for (o, v) in out.iter_mut().skip(from).zip(b) {
            *o = *v;
        }
    };
    put(0, &[ty]);
    match ty {
        0x62 => put(1, &[0x02, 0x04, 0x0C, 0x0B, 0x1B, 0x5B, 0x1A, 0x2D, 0x80]),
        0x6B => put(1, &[0x02, 0x04, 0x0C, 0x0B, 0x1B, 0x5A, 0x1A, 0x2E, 0xBC]),
        0x63 | 0x6C => put(12, &[0x00, 0x7A]),
        0x64 => put(1, &[lc[0], lc[1], lc[2]]),
        0x65 => put(1, &[lc[3], lc[4], lc[5]]),
        0x66 => put(1, &[lc[6], lc[7], lc[8]]),
        0x67..=0x69 => {
            let par = rs_parity::<12>(&lc);
            let k = usize::from(ty - 0x67) * 4;
            put(1, &three(par.get(k..).unwrap_or(&[])));
        }
        0x70 => put(1, &[ALGID_CLEAR, 0, 0]),
        0x71 | 0x72 => {
            let par = rs_parity::<8>(&es);
            let k = usize::from(ty - 0x71) * 4;
            put(1, &three(par.get(k..).unwrap_or(&[])));
        }
        0x6A | 0x73 => put(1, &[0x00, 0x00, 0x06]),
        _ => {}
    }
    put(at, voice);
    if len == 22 || len == 17 {
        put(len - 1, &[0x02]);
    }
    len
}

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
        /// This frame ends the stream (`byte 0 == 0x80`, or a [`STOP`]
        /// record).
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
                end: b == STREAM_END || (p.len() == STOP.len() && p.get(..4) == STOP.get(..4)),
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

    /// "0A 0b.." to bytes.
    fn hex(s: &str) -> Vec<u8> {
        s.split_whitespace()
            .map(|b| u8::from_str_radix(b, 16).unwrap())
            .collect()
    }

    /// The records of US 2017/0318132 A9, FIG. 4, without the HDLC address,
    /// control and check bytes.
    const PATENT: [(&str, u8, &str); 4] = [
        (
            "62 02 04 0C 0B 1B 36 1A 52 80 CC FF FB AE 82 C6 00 0E E5 AC 38 02",
            0,
            "CC FF FB AE 82 C6 00 0E E5 AC 38",
        ),
        (
            "63 CD 79 98 D6 33 19 00 08 1A 53 41 02 AE",
            1,
            "CD 79 98 D6 33 19 00 08 1A 53 41",
        ),
        (
            "64 00 00 04 00 CC 06 F6 0A 37 EB 00 0F E5 2E A8 02",
            2,
            "CC 06 F6 0A 37 EB 00 0F E5 2E A8",
        ),
        (
            "73 00 00 06 CC F4 1B 08 C5 E6 00 03 93 2B C1 00",
            17,
            "CC F4 1B 08 C5 E6 00 03 93 2B C1",
        ),
    ];

    #[test]
    fn published_records_give_their_marked_voice() {
        for (rec, slot, voice) in PATENT {
            let r = record(&hex(rec)).unwrap();
            assert_eq!(r.slot, slot);
            assert_eq!((r.voice.n, r.voice.bits), (1, 88));
            assert_eq!(r.voice.frame[0].to_vec(), hex(voice));
        }
        // Service options 04: the encrypted bit is off, which alone does not
        // say the voice is clear.
        let r = record(&hex(PATENT[2].0)).unwrap();
        assert_eq!(r.encrypted, None);
    }

    #[test]
    fn published_superframe_is_the_one_we_build() {
        // The TAPR talk's silence, its talk group 1; the encryption sync
        // parity is printed there: our Reed-Solomon must give it.
        let quiet: [u8; 11] = hex("04 0c fd 7b fb 7d f2 7b 3d 9e 44").try_into().unwrap();
        let want = [
            (0u8, "62 02 04 0c 0b 1b 5b 1a 2d 80 V 02"),
            (1, "63 V 00 7a"),
            (2, "64 00 00 00 00 V 02"),
            (3, "65 00 00 01 00 V 02"),
            (9, "6b 02 04 0c 0b 1b 5a 1a 2e bc V 02"),
            (10, "6c V 00 7a"),
            (11, "6d 00 00 00 00 V 02"),
            (12, "6e 00 00 00 00 V 02"),
            (13, "6f 00 00 00 00 V 02"),
            (14, "70 80 00 00 00 V 02"),
            (15, "71 ac b8 a4 00 V 02"),
            (16, "72 9b dc 75 00 V 02"),
        ];
        for (slot, text) in want {
            let rec = hex(&text.replace('V', "04 0c fd 7b fb 7d f2 7b 3d 9e 44"));
            let mut out = [0u8; RECORD_MAX];
            let n = build(slot, &quiet, 0x12_3456, 1, &mut out);
            assert_eq!(&out[..n], &rec[..], "record {slot}");
        }
    }

    #[test]
    fn built_records_read_back() {
        let me = field("W1AW");
        for slot in 0..18u8 {
            let mut v = [0u8; 11];
            for (i, b) in v.iter_mut().enumerate() {
                *b = slot.wrapping_mul(29) ^ (i as u8 * 17);
            }
            let mut out = [0u8; RECORD_MAX];
            let n = build(slot, &v, 0x12_3456, 0xABCD, &mut out);
            let r = record(&out[..n]).unwrap();
            assert_eq!((r.slot, r.voice.frame[0]), (slot, v));
            assert_eq!(r.talkgroup, (slot == 3).then_some(0xABCD));
            assert_eq!(r.encrypted, (slot == 14).then_some(false));
            let src = (slot == 4).then_some(0x12_3456);
            assert_eq!(
                parse(&out[..n], &me),
                Incoming::Data {
                    end: false,
                    source_id: src
                }
            );
            // One byte short or long is not a record.
            assert_eq!(record(&out[..n - 1]), None);
            let mut long = out[..n].to_vec();
            long.push(0);
            assert_eq!(record(&long), None);
        }
        assert_eq!(build(18, &[0; 11], 1, 1, &mut [0; RECORD_MAX]), 0);
        assert_eq!(build(255, &[0; 11], 1, 1, &mut [0; RECORD_MAX]), 0);
    }

    #[test]
    fn encrypted_calls_are_told() {
        let mut p = hex(PATENT[2].0);
        p[3] = 0x40;
        assert_eq!(record(&p).unwrap().encrypted, Some(true));
        p[1] = 0x03; // another link control format: not known
        assert_eq!(record(&p).unwrap().encrypted, None);
        let mut es = [0u8; RECORD_MAX];
        let n = build(14, &[0; 11], 1, 1, &mut es);
        assert_eq!(record(&es[..n]).unwrap().encrypted, Some(false));
        // Every algorithm but 0x80 is an encryption, 0x00 too.
        for alg in 0..=255u8 {
            es[1] = alg;
            assert_eq!(record(&es[..n]).unwrap().encrypted, Some(alg != 0x80));
        }
    }

    #[test]
    fn start_stop_and_headers() {
        let me = field("W1AW");
        let data = |end| Incoming::Data {
            end,
            source_id: None,
        };
        assert_eq!(parse(&START, &me), data(false));
        assert_eq!(parse(&STOP, &me), data(true));
        assert_eq!(parse(&STOP[..9], &me), data(false));
        assert_eq!(record(&START), None);
        assert_eq!(record(&STOP), None);
        // The two header records carry no voice.
        assert_eq!(record(&[0x60; 30]), None);
        assert_eq!(record(&[0x61; 22]), None);
        assert_eq!(record(&[]), None);
        assert_eq!(record(&[0x74; 17]), None);
    }

    /// The parity as a codeword: zero at every root, for random data.
    #[test]
    fn parity_makes_codewords() {
        let mut x = 12345u32;
        for _ in 0..200 {
            let mut d = [0u8; 9];
            for b in &mut d {
                x = x.wrapping_mul(1_103_515_245).wrapping_add(12345);
                *b = (x >> 16) as u8;
            }
            let par = rs_parity::<12>(&d);
            let mut sym = Vec::new();
            for k in 0..12 {
                let mut o = [0u8; 1];
                assert!(crate::voice::copy_bits(&d, k * 6, 6, false, &mut o));
                sym.push(o[0] >> 2);
            }
            sym.extend_from_slice(&par);
            let mut root = 1u8;
            for _ in 0..12 {
                root = gf64(root, 2);
                assert_eq!(sym.iter().fold(0, |v, &c| gf64(v, root) ^ c), 0);
            }
        }
    }

    #[test]
    fn new_rejects_bad_callsign() {
        assert_eq!(
            Session::new("", Timers::reflector_defaults()).err(),
            Some(CallError::Empty)
        );
    }
}
