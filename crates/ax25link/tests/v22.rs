//! AX.25 v2.2 over the simulated channel: XID parameter negotiation and its
//! fall-backs, and selective reject (SREJ) recovering lost frames with fewer
//! retransmissions than go-back-N. Everything here runs between two of our
//! own links; none of it has been tried against another vendor's station.
use aprs::ax25::{encode_frame, Addr, CmdResp, Fields, Frame};
use ax25link::{Config, Link, State};

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u32 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        (self.0 >> 32) as u32
    }
}

fn call(s: &str) -> Addr {
    Addr::parse(s).unwrap()
}

fn drain(l: &mut Link) -> Vec<u8> {
    let mut v = Vec::new();
    let mut buf = [0u8; 64];
    loop {
        let n = l.read(&mut buf);
        if n == 0 {
            return v;
        }
        v.extend_from_slice(&buf[..n]);
    }
}

/// Move frames both ways, counting each I frame (control low bit 0, modulo 8)
/// that `a` transmits, and letting time pass in 50 ms steps.
#[derive(Default)]
struct Counts {
    a_i: u32,
    a_srej: u32,
    a_rej: u32,
    b_srej: u32,
    b_rej: u32,
}

fn is_i(f: &Frame) -> bool {
    f.control & 1 == 0
}
fn ss(f: &Frame) -> Option<u8> {
    // S frame: low two bits 01; SS in bits 3-2.
    if f.control & 3 == 1 {
        Some((f.control >> 2) & 3)
    } else {
        None
    }
}

fn run_counting(a: &mut Link, b: &mut Link, ms: u32, c: &mut Counts, rng: &mut Rng, loss: u32) {
    let mut buf = [0u8; 400];
    for _ in 0..ms / 50 {
        for _ in 0..4 {
            while let Some(n) = a.poll_tx(&mut buf) {
                if let Some(f) = Frame::decode(&buf[..n]) {
                    if is_i(&f) {
                        c.a_i += 1;
                    }
                    match ss(&f) {
                        Some(2) => c.a_rej += 1,
                        Some(3) => c.a_srej += 1,
                        _ => {}
                    }
                }
                if rng.next() % 100 >= loss {
                    b.rx_frame(&buf[..n]);
                }
            }
            while let Some(n) = b.poll_tx(&mut buf) {
                if let Some(f) = Frame::decode(&buf[..n]) {
                    match ss(&f) {
                        Some(2) => c.b_rej += 1,
                        Some(3) => c.b_srej += 1,
                        _ => {}
                    }
                }
                if rng.next() % 100 >= loss {
                    a.rx_frame(&buf[..n]);
                }
            }
        }
        a.tick(50);
        b.tick(50);
    }
}

fn pair(ca: Config, cb: Config) -> (Link, Link) {
    let a = Link::new(call("W1BAW-1"), ca);
    let mut b = Link::new(call("N0CALL"), cb);
    b.listen(true);
    (a, b)
}

fn v22(window: u8, paclen: u16) -> Config {
    Config {
        xid: true,
        srej: true,
        window,
        paclen,
        ..Config::DEFAULT
    }
}

// ---- XID negotiation -----------------------------------------------------

#[test]
fn two_v22_links_negotiate_srej_and_the_smaller_window_and_i_field() {
    // A offers window 7 / paclen 128; B offers window 4 / paclen 64.
    let (mut a, mut b) = pair(v22(7, 128), v22(4, 64));
    let mut c = Counts::default();
    let mut rng = Rng(0x51);
    assert!(a.connect(call("N0CALL"), &[]));
    run_counting(&mut a, &mut b, 3000, &mut c, &mut rng, 0);
    assert_eq!((a.state(), b.state()), (State::Connected, State::Connected));
    assert!(a.uses_srej() && b.uses_srej(), "both agree on SREJ");
    // Both end up with the smaller of each receive limit.
    assert_eq!(a.effective_window(), 4);
    assert_eq!(b.effective_window(), 4);
    assert_eq!(a.effective_paclen(), 64);
    assert_eq!(b.effective_paclen(), 64);
}

#[test]
fn a_v22_caller_to_a_v20_station_falls_back_and_the_link_is_fine() {
    // B is plain version 2.0 (no XID): it ignores the XID command, our
    // caller gives up on XID after retries and carries on with its defaults.
    let (mut a, mut b) = pair(v22(7, 128), Config::DEFAULT);
    let mut c = Counts::default();
    let mut rng = Rng(0x77);
    assert!(a.connect(call("N0CALL"), &[]));
    run_counting(&mut a, &mut b, 60_000, &mut c, &mut rng, 0);
    assert_eq!((a.state(), b.state()), (State::Connected, State::Connected));
    assert!(!a.uses_srej(), "no SREJ without a 2.2 peer");
    // Data still flows (go-back-N / REJ).
    a.send(b"after the fallback");
    run_counting(&mut a, &mut b, 2000, &mut c, &mut rng, 0);
    assert_eq!(drain(&mut b), b"after the fallback");
}

#[test]
fn a_station_that_answers_xid_with_frmr_makes_the_caller_keep_its_defaults() {
    // A connects (plain SABM, no modulo 128) and then sends XID; we hand it
    // an FRMR naming the XID control field, as a pre-2.2 station would.
    let mut a = Link::new(call("W1BAW-1"), v22(7, 128));
    let mut b = Link::new(call("N0CALL"), Config::DEFAULT);
    b.listen(true);
    let mut buf = [0u8; 400];
    assert!(a.connect(call("N0CALL"), &[]));
    // Bring the link up by hand so B does not see (and ignore) the XID.
    let n = a.poll_tx(&mut buf).unwrap(); // SABM
    b.rx_frame(&buf[..n]);
    let n = b.poll_tx(&mut buf).unwrap(); // UA
    a.rx_frame(&buf[..n]);
    assert_eq!(a.state(), State::Connected);
    // A's next frame is the XID command.
    let n = a.poll_tx(&mut buf).unwrap();
    let xid = Frame::decode(&buf[..n]).unwrap();
    assert_eq!(xid.control & !0x10, 0xAF, "XID command");
    // Answer with FRMR naming the XID control field.
    let (dst, src) = (call("W1BAW-1"), call("N0CALL"));
    let fr = Fields {
        dst: &dst,
        src: &src,
        digis: &[],
        cr: CmdResp::Response,
        control: 0x87 | 0x10,
        pid: None,
        info: &[0xAF, 0, 1],
    };
    let m = encode_frame(&fr, &mut buf).unwrap();
    a.rx_frame(&buf[..m]);
    // The link is untouched and it does not keep resending XID.
    assert_eq!(a.state(), State::Connected);
    assert!(!a.uses_srej());
    for _ in 0..40 {
        a.tick(1000);
    }
    assert_eq!(
        a.state(),
        State::Connected,
        "FRMR of XID is not a link error"
    );
    let mut sent_xid = false;
    while let Some(n) = a.poll_tx(&mut buf) {
        if Frame::decode(&buf[..n]).unwrap().control & !0x10 == 0xAF {
            sent_xid = true;
        }
    }
    assert!(!sent_xid, "no more XID after the FRMR fallback");
}

// ---- SREJ ----------------------------------------------------------------

/// Send `data` from `a` to `b`, losing frame number `drop_ns` the first time
/// it is transmitted, and return the counts. `cfg` configures both ends.
fn single_loss(cfg: Config, data: &[u8], drop_ns: u8) -> (Counts, Vec<u8>, State) {
    let (mut a, mut b) = pair(cfg, cfg);
    let mut rng = Rng(0x1234);
    let mut c = Counts::default();
    assert!(a.connect(call("N0CALL"), &[]));
    run_counting(&mut a, &mut b, 3000, &mut c, &mut rng, 0);
    assert_eq!((a.state(), b.state()), (State::Connected, State::Connected));
    let want_srej = cfg.srej && cfg.xid;
    assert_eq!(a.uses_srej(), want_srej);
    a.send(data);
    // First pass: drop the chosen frame exactly once.
    let mut buf = [0u8; 400];
    let mut dropped = false;
    let mut c0 = Counts::default();
    // One burst of transmits from A, dropping drop_ns once.
    while let Some(n) = a.poll_tx(&mut buf) {
        let f = Frame::decode(&buf[..n]).unwrap();
        if is_i(&f) {
            c0.a_i += 1;
            let ns = (f.control >> 1) & 7;
            if ns == drop_ns && !dropped {
                dropped = true;
                continue; // lose it
            }
        }
        b.rx_frame(&buf[..n]);
    }
    assert!(dropped, "the frame to drop was sent");
    c.a_i += c0.a_i;
    // Now let the recovery play out and count A's I frames during it.
    let mut got = drain(&mut b);
    for _ in 0..200 {
        run_counting(&mut a, &mut b, 500, &mut c, &mut rng, 0);
        got.extend(drain(&mut b));
        if got.len() >= data.len() {
            break;
        }
    }
    (c, got, a.state())
}

#[test]
fn srej_recovers_one_lost_frame_with_fewer_retransmits_than_rej() {
    let data: Vec<u8> = (0..6 * 16u32).map(|i| (i % 251) as u8).collect();
    // SREJ: lose frame N(S)=2 of a window of 7, 16-byte frames.
    let (cs, got_s, st_s) = single_loss(v22(7, 16), &data, 2);
    assert_eq!(st_s, State::Connected);
    assert_eq!(got_s, data, "SREJ delivers everything in order");
    assert!(
        cs.a_srej == 0 && cs.b_srej >= 1,
        "B asked with SREJ, A sent none"
    );
    // The same loss with go-back-N (REJ only): B sends REJ, A resends the
    // lost frame and every later one.
    let rej_cfg = Config {
        window: 7,
        paclen: 16,
        ..Config::DEFAULT
    };
    let (cr, got_r, st_r) = single_loss(rej_cfg, &data, 2);
    assert_eq!(st_r, State::Connected);
    assert_eq!(got_r, data);
    assert!(cr.b_rej >= 1 && cr.b_srej == 0, "REJ-only recovery");
    // Go-back-N resends the lost frame and the frames after it; SREJ resends
    // only the one, so it transmits fewer I frames in total.
    assert!(cs.a_i < cr.a_i, "SREJ {} I frames, REJ {}", cs.a_i, cr.a_i);
}

#[test]
fn srej_recovers_several_outstanding_losses() {
    // A window of frames with two non-adjacent ones lost on the first pass
    // (the modulo-8 SREJ window is 4, so frames 1 and 3 are both in flight).
    let (mut a, mut b) = pair(v22(4, 16), v22(4, 16));
    let mut rng = Rng(0x9);
    let mut c = Counts::default();
    assert!(a.connect(call("N0CALL"), &[]));
    run_counting(&mut a, &mut b, 3000, &mut c, &mut rng, 0);
    assert!(a.uses_srej() && b.uses_srej());
    let data: Vec<u8> = (0..8 * 16u32).map(|i| (i * 3 % 251) as u8).collect();
    a.send(&data);
    let mut buf = [0u8; 400];
    let (mut d1, mut d3) = (false, false);
    while let Some(n) = a.poll_tx(&mut buf) {
        let f = Frame::decode(&buf[..n]).unwrap();
        if is_i(&f) {
            let ns = (f.control >> 1) & 7;
            if ns == 1 && !d1 {
                d1 = true;
                continue;
            }
            if ns == 3 && !d3 {
                d3 = true;
                continue;
            }
        }
        b.rx_frame(&buf[..n]);
    }
    assert!(d1 && d3, "both frames were dropped once");
    let mut got = Vec::new();
    for _ in 0..200 {
        run_counting(&mut a, &mut b, 500, &mut c, &mut rng, 0);
        got.extend(drain(&mut b));
        if got.len() >= data.len() {
            break;
        }
    }
    assert_eq!(got, data);
    assert_eq!(a.state(), State::Connected);
    assert!(c.b_srej >= 2, "B asked for each missing frame");
}

#[test]
fn a_rej_only_peer_still_works_with_a_srej_capable_caller() {
    // A offers SREJ; B does XID but not SREJ. Negotiation turns SREJ off, so
    // the link runs on REJ and recovers normally over a lossy channel.
    let a_cfg = Config {
        xid: true,
        srej: true,
        window: 7,
        paclen: 16,
        ..Config::DEFAULT
    };
    let b_cfg = Config {
        xid: true,
        srej: false,
        window: 7,
        paclen: 16,
        ..Config::DEFAULT
    };
    let (mut a, mut b) = pair(a_cfg, b_cfg);
    let mut rng = Rng(0x2468);
    let mut c = Counts::default();
    assert!(a.connect(call("N0CALL"), &[]));
    run_counting(&mut a, &mut b, 3000, &mut c, &mut rng, 0);
    assert!(!a.uses_srej() && !b.uses_srej(), "SREJ not agreed");
    let data: Vec<u8> = (0..2000u32).map(|i| (i % 249) as u8).collect();
    let (mut sent, mut got) = (0, Vec::new());
    for _ in 0..3000 {
        sent += a.send(&data[sent..]);
        run_counting(&mut a, &mut b, 1000, &mut c, &mut rng, 20);
        got.extend(drain(&mut b));
        if got.len() == data.len() {
            break;
        }
    }
    assert_eq!(got, data);
    assert_eq!(a.state(), State::Connected);
}

#[test]
fn srej_carries_data_past_the_modulo_8_sequence_wrap_on_a_lossy_channel() {
    let (mut a, mut b) = pair(v22(7, 16), v22(7, 16));
    let mut rng = Rng(0x13579);
    let mut c = Counts::default();
    assert!(a.connect(call("N0CALL"), &[]));
    run_counting(&mut a, &mut b, 3000, &mut c, &mut rng, 0);
    assert!(a.uses_srej());
    // 2000 bytes in 16-byte frames is 125 I frames: N(S) wraps 0..7 many
    // times, with one frame in six lost.
    let data: Vec<u8> = (0..2000u32).map(|i| (i * 7 % 251) as u8).collect();
    let (mut sent, mut got) = (0, Vec::new());
    for _ in 0..4000 {
        sent += a.send(&data[sent..]);
        run_counting(&mut a, &mut b, 1000, &mut c, &mut rng, 16);
        got.extend(drain(&mut b));
        if got.len() == data.len() {
            break;
        }
    }
    assert_eq!(got, data);
    assert_eq!(a.state(), State::Connected);
    assert!(a.idle(), "everything acknowledged");
}
