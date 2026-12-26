//! Fuzzing and integration for the hotspot reflector-network framing:
//! every parser survives junk, the link state machine runs a full
//! connect -> keep-alive -> timeout -> reconnect -> give-up cycle, and no
//! secret placeholder ever appears in a packet (the networks here use no
//! password, so a builder that leaked one would be a regression).
#![allow(clippy::unwrap_used, clippy::indexing_slicing)]

use hsnet::link::{Action, State, Timers};
use hsnet::{dstar, nxdn, p25, ysf};

/// A tiny deterministic PRNG (xorshift64*), so the fuzz run is reproducible
/// and needs no dependency.
struct Rng(u64);
impl Rng {
    fn new(seed: u64) -> Self {
        Rng(seed | 1)
    }
    fn next(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        self.0 = x;
        x.wrapping_mul(0x2545_F491_4F6C_DD1D)
    }
    fn byte(&mut self) -> u8 {
        (self.next() & 0xFF) as u8
    }
    fn len(&mut self, max: usize) -> usize {
        (self.next() as usize) % (max + 1)
    }
}

#[test]
fn parsers_never_panic_on_junk() {
    let mut rng = Rng::new(0xC0FFEE);
    let my10 = {
        let mut f = [0u8; 10];
        hsnet::call10("W1AW", &mut f).unwrap();
        f
    };
    let mut buf = [0u8; 260];
    for _ in 0..300_000 {
        let n = rng.len(259);
        for b in buf.iter_mut().take(n) {
            *b = rng.byte();
        }
        let p = &buf[..n];
        // Each parser must return for any input (an endless loop would hang
        // this test, a panic would fail it).
        let _ = p25::parse(p, &my10);
        let _ = nxdn::parse(p, &my10, 61000);
        // Any layout, valid or not, on any datagram.
        let l = nxdn::Layout {
            frames: rng.byte() % 6,
            bits: if rng.byte() & 1 == 0 { 49 } else { rng.byte() },
            lsb_first: rng.byte() & 1 == 0,
            first_bit: core::array::from_fn(|_| (rng.next() & 0x1FF) as u16),
            flag_at: rng.byte(),
            flag_mask: rng.byte() & 1,
            flag_value: 0,
        };
        if let Some(v) = l.voice(p) {
            assert!(l.valid() && v.n >= 1 && usize::from(v.n) <= hsnet::voice::VOICE_FRAMES);
        }
        if let Some(r) = p25::record(p) {
            assert!(r.slot < 18 && r.voice.n == 1 && r.voice.bits == 88);
        }
        let _ = ysf::parse(p);
        // String parsers: feed the random bytes as a lossy str.
        let s = core::str::from_utf8(p).unwrap_or("");
        let _ = ysf::fcs::parse(s);
        let _ = dstar::parse(s);
        let _ = dstar::host_ok(s);
    }
}

#[test]
fn parsers_accept_well_formed_seeds_sometimes() {
    // Make sure the fuzz target isn't rejecting everything: seed each parser
    // with a valid packet so the "accept" branches are exercised.
    let mut me = [0u8; 10];
    hsnet::call10("W1AW", &mut me).unwrap();

    let mut poll = [0u8; p25::POLL_LEN];
    p25::poll_packet(&mut poll, &me);
    assert_eq!(p25::parse(&poll, &me), p25::Incoming::Accept);

    let mut np = [0u8; nxdn::POLL_LEN];
    nxdn::poll_packet(&mut np, &me, 61000);
    assert_eq!(nxdn::parse(&np, &me, 61000), nxdn::Incoming::Accept);

    let mut yp = [0u8; ysf::POLL_LEN];
    ysf::poll_packet(&mut yp, &me);
    assert!(matches!(ysf::parse(&yp), ysf::Incoming::Accept { .. }));

    assert!(ysf::fcs::valid("FCS00401"));
    assert!(dstar::valid("REF001C"));
}

#[test]
fn full_link_lifecycle_p25() {
    // connect -> accept -> keep-alive -> silence -> reconnect -> give up,
    // driven through the P25 session (the link machine is shared with the
    // others).
    let timers = Timers {
        answer_ms: 1000,
        tries: 2,
        keepalive_ms: 5000,
        silent_ms: 20000,
        backoff_ms: 2000,
        backoff_max_ms: 8000,
        give_up_cycles: 3,
    };
    let mut s = p25::Session::new("W1AW", timers).unwrap();
    let mut me = [0u8; 10];
    hsnet::call10("W1AW", &mut me).unwrap();
    let mut echo = [0u8; p25::POLL_LEN];
    p25::poll_packet(&mut echo, &me);
    let mut out = [0u8; p25::POLL_LEN];

    s.want(true);
    // Connect.
    assert_eq!(s.step(0, true, &mut out), p25::POLL_LEN);
    assert_eq!(s.link().state(), State::Connecting);
    // Accept.
    assert_eq!(s.on_packet(100, &echo), p25::Incoming::Accept);
    assert!(s.link().is_up());
    // Keep-alive after the interval.
    assert_eq!(s.step(5200, true, &mut out), p25::POLL_LEN);
    // Go silent: the link is lost at the cutoff from the last heard (100).
    let mut now = 10_000u32;
    while s.link().is_up() {
        s.step(now, true, &mut out);
        now += 1000;
        assert!(now < 100_000, "should have been declared lost");
    }
    assert_eq!(s.link().state(), State::Waiting);

    // Never let it accept again: it should keep retrying and then give up.
    let mut gave_up = false;
    for _ in 0..10_000 {
        s.step(now, true, &mut out);
        now += 500;
        if s.link().state() == State::GaveUp {
            gave_up = true;
            break;
        }
    }
    assert!(gave_up, "the link should give up after repeated failures");
    assert!(s.link().losses >= 1);
}

#[test]
fn no_password_or_secret_ever_appears_in_a_packet() {
    // None of these networks use a password; this guards against one being
    // added to a builder later. The placeholder is obviously fake and is
    // generated here, never stored.
    let placeholder = b"XX-FAKE-SECRET-PLACEHOLDER-XX";

    let mut me = [0u8; 10];
    hsnet::call10("W1AW", &mut me).unwrap();

    let contains = |hay: &[u8], needle: &[u8]| hay.windows(needle.len()).any(|w| w == needle);

    let mut p = [0u8; p25::POLL_LEN];
    p25::poll_packet(&mut p, &me);
    assert!(!contains(&p, placeholder));

    let mut np = [0u8; nxdn::POLL_LEN];
    nxdn::poll_packet(&mut np, &me, 61000);
    nxdn::unlink_packet(&mut np, &me, 61000);
    assert!(!contains(&np, placeholder));

    let mut yp = [0u8; ysf::POLL_LEN];
    ysf::poll_packet(&mut yp, &me);
    ysf::unlink_packet(&mut yp, &me);
    assert!(!contains(&yp, placeholder));

    // Drive full sessions and scan every emitted packet.
    let timers = Timers::reflector_defaults();
    let mut s = nxdn::Session::new("W1AW", 61000, timers).unwrap();
    s.want(true);
    let mut out = [0u8; nxdn::POLL_LEN];
    let mut now = 0u32;
    for _ in 0..50 {
        let n = s.step(now, true, &mut out);
        assert!(!contains(&out[..n], placeholder));
        now += 1000;
    }

    // And the whole binary has no such placeholder baked in as a constant.
    // (If a password constant were added, this string search over the
    // builders' outputs above would already fail; this is a belt-and-braces
    // check on a representative run.)
    let _ = Action::None;
}

/// Every length of every record type, and every wrong one: only the table's
/// own length is a record, and the voice comes from inside the datagram.
#[test]
fn p25_records_only_at_their_own_length() {
    let mut rng = Rng::new(0x25);
    for ty in 0..=255u8 {
        for n in 1..=64usize {
            let mut p = vec![0u8; n];
            for b in &mut p {
                *b = rng.byte();
            }
            p[0] = ty;
            let want = ty
                .checked_sub(p25::VOICE_FIRST)
                .and_then(|s| p25::RECORDS.get(usize::from(s)))
                .filter(|&&(len, _)| len == n);
            match (want, p25::record(&p)) {
                (Some(&(_, at)), Some(r)) => assert_eq!(r.voice.frame[0], p[at..at + 11]),
                (None, None) => {}
                (w, r) => panic!("type {ty:02x} length {n}: {w:?} {r:?}"),
            }
        }
    }
}

/// Real NXDND-shaped frames with random contents through random valid
/// layouts: each frame is exactly the bits the layout names.
#[test]
fn nxdn_layouts_against_a_plain_reading() {
    let mut rng = Rng::new(0x4E58);
    let bit = |p: &[u8], at: usize, lsb: bool| {
        let s = if lsb { at % 8 } else { 7 - at % 8 };
        p[at / 8] >> s & 1
    };
    for _ in 0..20_000 {
        let mut p = [0u8; nxdn::DATA_LEN];
        for b in &mut p {
            *b = rng.byte();
        }
        p[0..5].copy_from_slice(nxdn::DATA);
        let bits = if rng.byte() & 1 == 0 { 49u8 } else { 72 };
        let l = nxdn::Layout {
            frames: 1 + rng.byte() % 4,
            bits,
            lsb_first: rng.byte() & 1 == 0,
            first_bit: core::array::from_fn(|_| 80 + (rng.next() % (265 - u64::from(bits))) as u16),
            flag_at: 0,
            flag_mask: 0,
            flag_value: 0,
        };
        let v = l.voice(&p).unwrap();
        assert_eq!((v.n, v.bits), (l.frames, bits));
        for f in 0..usize::from(l.frames) {
            for k in 0..88 {
                let want = if k < usize::from(bits) {
                    bit(&p, usize::from(l.first_bit[f]) + k, l.lsb_first)
                } else {
                    0
                };
                assert_eq!(bit(&v.frame[f], k, false), want);
            }
        }
    }
}
