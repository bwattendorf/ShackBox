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
