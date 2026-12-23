//! Two links talking through a simulated channel: connect, move data both
//! ways, survive lost frames, flow control, refusal, timeout and disconnect.
use aprs::ax25::Addr;
use ax25link::{Config, Event, Link, Reason, State};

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

/// Move frames both ways and let time pass, `ms` in 50 ms steps. `loss` is
/// the chance in percent that a frame is lost.
fn run(a: &mut Link, b: &mut Link, ms: u32, loss: u32, rng: &mut Rng) {
    let mut buf = [0u8; 400];
    for _ in 0..ms / 50 {
        for _ in 0..4 {
            while let Some(n) = a.poll_tx(&mut buf) {
                if rng.next() % 100 >= loss {
                    b.rx_frame(&buf[..n]);
                }
            }
            while let Some(n) = b.poll_tx(&mut buf) {
                if rng.next() % 100 >= loss {
                    a.rx_frame(&buf[..n]);
                }
            }
        }
        a.tick(50);
        b.tick(50);
    }
}

fn pair() -> (Link, Link) {
    let a = Link::new(call("W1BAW-1"), Config::DEFAULT);
    let mut b = Link::new(call("N0CALL"), Config::DEFAULT);
    b.listen(true);
    (a, b)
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

fn connected() -> (Link, Link, Rng) {
    let (mut a, mut b) = pair();
    let mut rng = Rng(0x1234_5678_9abc_def1);
    assert!(a.connect(call("N0CALL"), &[]));
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!((a.state(), b.state()), (State::Connected, State::Connected));
    (a, b, rng)
}

#[test]
fn connect_and_disconnect() {
    let (mut a, mut b) = pair();
    let mut rng = Rng(7);
    assert!(a.connect(call("N0CALL"), &[]));
    assert!(!a.connect(call("N0CALL"), &[])); // already
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!(a.poll_event(), Some(Event::Connected { incoming: false }));
    assert_eq!(b.poll_event(), Some(Event::Connected { incoming: true }));
    assert_eq!(b.peer().call_str(), "W1BAW");
    a.disconnect();
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!(a.state(), State::Disconnected);
    assert_eq!(a.poll_event(), Some(Event::Disconnected(Reason::Local)));
    assert_eq!(b.poll_event(), Some(Event::Disconnected(Reason::Remote)));
}

#[test]
fn data_both_ways_arrives_whole_and_in_order() {
    let (mut a, mut b, mut rng) = connected();
    let up: Vec<u8> = (0..3000u32).map(|i| (i * 7 % 251) as u8).collect();
    let down: Vec<u8> = (0..900u32).map(|i| (i * 13 % 241) as u8).collect();
    let (mut sent_up, mut sent_down) = (0, 0);
    let (mut got_up, mut got_down) = (Vec::new(), Vec::new());
    for _ in 0..400 {
        sent_up += a.send(&up[sent_up..]);
        sent_down += b.send(&down[sent_down..]);
        run(&mut a, &mut b, 500, 0, &mut rng);
        got_up.extend(drain(&mut b));
        got_down.extend(drain(&mut a));
        if got_up.len() == up.len() && got_down.len() == down.len() {
            break;
        }
    }
    assert_eq!(got_up, up);
    assert_eq!(got_down, down);
    assert!(a.idle() && b.idle());
}

#[test]
fn lost_frames_are_repeated_until_everything_arrives() {
    let (mut a, mut b, mut rng) = connected();
    let data: Vec<u8> = (0..2500u32).map(|i| (i % 253) as u8).collect();
    let (mut sent, mut got) = (0, Vec::new());
    for _ in 0..3000 {
        sent += a.send(&data[sent..]);
        run(&mut a, &mut b, 1000, 20, &mut rng); // one frame in five lost
        got.extend(drain(&mut b));
        if got.len() == data.len() {
            break;
        }
    }
    assert_eq!(got, data);
    assert_eq!(a.state(), State::Connected);
}

#[test]
fn a_full_receiver_holds_the_sender_back_and_then_it_goes_on() {
    let (mut a, mut b, mut rng) = connected();
    let data: Vec<u8> = (0..4000u32).map(|i| (i % 249) as u8).collect();
    let (mut sent, mut got) = (0, Vec::new());
    // The reader does nothing for a while: the buffer fills and flow stops.
    for _ in 0..60 {
        sent += a.send(&data[sent..]);
        run(&mut a, &mut b, 1000, 0, &mut rng);
    }
    assert!(b.available() < data.len(), "receiver cannot hold it all");
    assert!(!a.idle(), "sender is being held back");
    assert_eq!(a.state(), State::Connected);
    // Now it reads: everything comes through.
    for _ in 0..400 {
        got.extend(drain(&mut b));
        sent += a.send(&data[sent..]);
        run(&mut a, &mut b, 1000, 0, &mut rng);
        if got.len() == data.len() {
            break;
        }
    }
    got.extend(drain(&mut b));
    assert_eq!(got, data);
}

#[test]
fn not_listening_refuses_with_dm() {
    let mut a = Link::new(call("W1BAW-1"), Config::DEFAULT);
    let mut b = Link::new(call("N0CALL"), Config::DEFAULT); // not listening
    let mut rng = Rng(9);
    assert!(a.connect(call("N0CALL"), &[]));
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!(a.state(), State::Disconnected);
    assert_eq!(a.poll_event(), Some(Event::Disconnected(Reason::Refused)));
    assert_eq!(b.state(), State::Disconnected);
}

#[test]
fn a_second_caller_is_refused_and_the_first_link_is_untouched() {
    let (mut a, mut b, mut rng) = connected();
    let mut c = Link::new(call("K1ABC"), Config::DEFAULT);
    assert!(c.connect(call("N0CALL"), &[]));
    let mut buf = [0u8; 400];
    for _ in 0..5 {
        while let Some(n) = c.poll_tx(&mut buf) {
            b.rx_frame(&buf[..n]);
        }
        while let Some(n) = b.poll_tx(&mut buf) {
            c.rx_frame(&buf[..n]);
        }
    }
    assert_eq!(c.poll_event(), Some(Event::Disconnected(Reason::Refused)));
    assert_eq!(b.state(), State::Connected);
    assert_eq!(b.peer().call_str(), "W1BAW");
    a.send(b"still here");
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!(drain(&mut b), b"still here");
}

#[test]
fn no_answer_gives_up_after_n2_tries() {
    let cfg = Config {
        n2: 3,
        t1_ms: 1000,
        ..Config::DEFAULT
    };
    let mut a = Link::new(call("W1BAW-1"), cfg);
    assert!(a.connect(call("N0CALL"), &[]));
    let mut buf = [0u8; 400];
    let mut sabms = 0;
    for _ in 0..200 {
        while a.poll_tx(&mut buf).is_some() {
            sabms += 1;
        }
        a.tick(100);
    }
    assert_eq!(a.state(), State::Disconnected);
    assert_eq!(a.poll_event(), Some(Event::Disconnected(Reason::Timeout)));
    assert_eq!(sabms, 1 + 3, "first try and N2 retries");
}

#[test]
fn a_lost_link_is_noticed_by_polling() {
    let cfg = Config {
        t3_ms: 5_000,
        t1_ms: 1_000,
        n2: 2,
        ..Config::DEFAULT
    };
    let mut a = Link::new(call("W1BAW-1"), cfg);
    let mut b = Link::new(call("N0CALL"), cfg);
    b.listen(true);
    let mut rng = Rng(3);
    a.connect(call("N0CALL"), &[]);
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!(a.state(), State::Connected);
    // The other station goes away: everything is lost from now on.
    run(&mut a, &mut b, 60_000, 100, &mut rng);
    assert_eq!(a.state(), State::Disconnected);
    let ev: Vec<_> = std::iter::from_fn(|| a.poll_event()).collect();
    assert_eq!(ev.last(), Some(&Event::Disconnected(Reason::Timeout)));
}

#[test]
fn works_through_a_digipeater_path_and_ignores_unrepeated_frames() {
    use aprs::ax25::{encode_frame, CmdResp, Fields};
    let digi = call("WIDE1-1");
    let mut a = Link::new(call("W1BAW-1"), Config::DEFAULT);
    let mut b = Link::new(call("N0CALL"), Config::DEFAULT);
    b.listen(true);
    assert!(a.connect(call("N0CALL"), &[digi]));
    let mut buf = [0u8; 400];
    let n = a.poll_tx(&mut buf).unwrap();
    // As sent, the digipeater has not repeated it: the far end ignores it.
    b.rx_frame(&buf[..n]);
    assert_eq!(b.state(), State::Disconnected);
    // Repeat it (set the H bit on the digipeater), and now it counts.
    let f = aprs::ax25::Frame::decode(&buf[..n]).unwrap();
    let mut d = f.digis[0];
    d.flag = true;
    let fields = Fields {
        dst: &f.dst,
        src: &f.src,
        digis: &[d],
        cr: CmdResp::Command,
        control: f.control,
        pid: None,
        info: &[],
    };
    let mut rep = [0u8; 400];
    let m = encode_frame(&fields, &mut rep).unwrap();
    b.rx_frame(&rep[..m]);
    assert_eq!(b.state(), State::Connected);
    // The answer goes back through the same digipeater, reversed (one here).
    let r = b.poll_tx(&mut buf).unwrap();
    let ans = aprs::ax25::Frame::decode(&buf[..r]).unwrap();
    assert_eq!(ans.n_digis, 1);
    assert_eq!(ans.digis[0].call_str(), "WIDE1");
    assert!(!ans.digis[0].flag);
}

// ---- frame reject --------------------------------------------------------

use aprs::ax25::{encode_frame, CmdResp, Fields, Frame};

/// A frame from `from` to `to`, built by hand.
fn raw(from: &str, to: &str, control: u8, cmd: bool, pid: Option<u8>, info: &[u8]) -> Vec<u8> {
    let (src, dst) = (call(from), call(to));
    let mut out = vec![0u8; 400];
    let n = encode_frame(
        &Fields {
            dst: &dst,
            src: &src,
            digis: &[],
            cr: if cmd {
                CmdResp::Command
            } else {
                CmdResp::Response
            },
            control,
            pid,
            info,
        },
        &mut out,
    )
    .unwrap();
    out.truncate(n);
    out
}

/// The next frame `l` wants to send, decoded: (control, info).
fn next_frame(l: &mut Link) -> Option<(u8, Vec<u8>)> {
    let mut buf = [0u8; 400];
    let n = l.poll_tx(&mut buf)?;
    let f = Frame::decode(&buf[..n]).unwrap();
    Some((f.control, f.info.to_vec()))
}

fn all_frames(l: &mut Link) -> Vec<(u8, Vec<u8>)> {
    std::iter::from_fn(|| next_frame(l)).collect()
}

/// B hears `frame` from A and answers with FRMR carrying `flags`.
fn expect_frmr(b: &mut Link, frame: &[u8], rejected_control: u8, flags: u8) {
    b.rx_frame(frame);
    let (control, info) = next_frame(b).expect("a reply");
    assert_eq!(control & !0x10, 0x87, "FRMR expected, got {control:#04x}");
    assert_eq!(info.len(), 3);
    assert_eq!(info[0], rejected_control, "the rejected control field");
    assert_eq!(info[2], flags, "the reason bits");
}

#[test]
fn each_kind_of_bad_frame_is_answered_with_frmr_and_the_right_reason() {
    // (control, pid, info, reason bits, what)
    type Case = (u8, Option<u8>, Vec<u8>, u8, &'static str);
    let cases: [Case; 5] = [
        (
            0x01 | (5 << 5),
            None,
            vec![],
            8,
            "RR with N(R) 5 when nothing is outstanding (Z)",
        ),
        (
            0x00,
            Some(0xF0),
            vec![b'x'; 300],
            4,
            "I frame with too long an information field (Y)",
        ),
        (
            0x01,
            None,
            vec![b'x'],
            2,
            "RR with an information field (X)",
        ),
        (0x07, None, vec![], 1, "undefined U frame (W)"),
        (0x0D, None, vec![], 1, "SREJ, not in version 2.0 (W)"),
    ];
    for (control, pid, info, flags, what) in cases {
        let (_a, mut b, _) = connected();
        let frame = raw("W1BAW-1", "N0CALL", control, true, pid, &info);
        expect_frmr(&mut b, &frame, control, flags);
        println!("ok: {what}");
    }
}

#[test]
fn frmr_reports_our_sequence_numbers_and_the_command_bit() {
    let (mut a, mut b, mut rng) = connected();
    // Get b's V(S) and V(R) off zero and apart: a sends two frames, b one.
    a.send(b"one");
    run(&mut a, &mut b, 500, 0, &mut rng);
    a.send(b"another");
    run(&mut a, &mut b, 500, 0, &mut rng);
    b.send(b"two");
    run(&mut a, &mut b, 500, 0, &mut rng);
    drain(&mut a);
    drain(&mut b);
    let bad = raw("W1BAW-1", "N0CALL", 0x01 | (6 << 5), true, None, &[]);
    b.rx_frame(&bad);
    let (_, info) = next_frame(&mut b).unwrap();
    // V(R) = 2 in bits 7-5, command bit 4 set, V(S) = 1 in bits 3-1.
    assert_eq!(info[1], (2 << 5) | 0x10 | (1 << 1));
    // The same frame sent as a response has the command bit clear.
    let (_a, mut b2, _) = connected();
    let bad = raw("W1BAW-1", "N0CALL", 0x01 | (6 << 5), false, None, &[]);
    b2.rx_frame(&bad);
    let (_, info) = next_frame(&mut b2).unwrap();
    assert_eq!(info[1] & 0x10, 0);
}

#[test]
fn while_rejecting_nothing_is_taken_in_and_frmr_is_repeated() {
    let (_a, mut b, _) = connected();
    b.rx_frame(&raw("W1BAW-1", "N0CALL", 0x01 | (5 << 5), true, None, &[]));
    all_frames(&mut b);
    // A good I frame now: not delivered, FRMR again.
    b.rx_frame(&raw("W1BAW-1", "N0CALL", 0x00, true, Some(0xF0), b"hello"));
    assert_eq!(drain(&mut b), b"");
    let frames = all_frames(&mut b);
    assert!(frames.iter().any(|(c, _)| c & !0x10 == 0x87), "{frames:?}");
}

#[test]
fn the_peer_resets_the_link_when_it_gets_frmr_and_data_flows_again() {
    let (mut a, mut b, mut rng) = connected();
    // a sends something b cannot accept: a frame with an impossible N(R),
    // produced here by hand. b answers FRMR, a resets, both reconnect.
    b.rx_frame(&raw("W1BAW-1", "N0CALL", 0x01 | (5 << 5), true, None, &[]));
    let (control, info) = next_frame(&mut b).unwrap();
    let frmr = raw("N0CALL", "W1BAW-1", control, false, None, &info);
    a.rx_frame(&frmr);
    assert_eq!(a.state(), State::Connecting, "a starts the link over");
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!((a.state(), b.state()), (State::Connected, State::Connected));
    a.send(b"after the reset");
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!(drain(&mut b), b"after the reset");
    // And b is no longer rejecting.
    b.send(b"and back");
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!(drain(&mut a), b"and back");
}

#[test]
fn frmr_from_a_stranger_or_without_a_link_does_nothing() {
    let (mut a, mut b, mut rng) = connected();
    a.rx_frame(&raw("N0XYZ", "W1BAW-1", 0x87, false, None, &[0, 0, 8]));
    assert_eq!(a.state(), State::Connected);
    assert!(next_frame(&mut a).is_none());
    // A link that is not connected ignores it too.
    let mut c = Link::new(call("K1ABC"), Config::DEFAULT);
    c.rx_frame(&raw("N0CALL", "K1ABC", 0x87, false, None, &[0, 0, 8]));
    assert_eq!(c.state(), State::Disconnected);
    assert!(next_frame(&mut c).is_none());
    run(&mut a, &mut b, 500, 0, &mut rng);
    assert_eq!((a.state(), b.state()), (State::Connected, State::Connected));
}

#[test]
fn good_frames_still_work_after_all_this() {
    let (mut a, mut b, mut rng) = connected();
    let data: Vec<u8> = (0..700u32).map(|i| (i % 200) as u8).collect();
    let mut sent = 0;
    let mut got = Vec::new();
    for _ in 0..100 {
        sent += a.send(&data[sent..]);
        run(&mut a, &mut b, 500, 5, &mut rng);
        got.extend(drain(&mut b));
        if got.len() == data.len() {
            break;
        }
    }
    assert_eq!(got, data);
}
