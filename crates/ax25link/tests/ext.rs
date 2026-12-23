//! Modulo-128 links (AX.25 2.2): negotiation with SABME and the fall back to
//! SABM, sequence numbers that wrap past 127, and the frames on the wire.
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

fn ext() -> Config {
    Config {
        extended: true,
        paclen: 16,
        window: 7,
        ..Config::DEFAULT
    }
}

fn plain() -> Config {
    Config {
        paclen: 16,
        window: 7,
        ..Config::DEFAULT
    }
}

fn pair(ca: Config, cb: Config) -> (Link, Link) {
    let a = Link::new(call("W1BAW-1"), ca);
    let mut b = Link::new(call("N0CALL"), cb);
    b.listen(true);
    (a, b)
}

/// 3000 bytes up and 900 down.
fn exchange(a: &mut Link, b: &mut Link, loss: u32, rng: &mut Rng) {
    let up: Vec<u8> = (0..3000u32).map(|i| (i * 7 % 251) as u8).collect();
    let down: Vec<u8> = (0..900u32).map(|i| (i * 13 % 241) as u8).collect();
    let (mut su, mut sd) = (0, 0);
    let (mut gu, mut gd) = (Vec::new(), Vec::new());
    for _ in 0..1500 {
        su += a.send(&up[su..]);
        sd += b.send(&down[sd..]);
        run(a, b, 500, loss, rng);
        gu.extend(drain(b));
        gd.extend(drain(a));
        if gu.len() == up.len() && gd.len() == down.len() {
            break;
        }
    }
    assert_eq!(gu, up);
    assert_eq!(gd, down);
}

#[test]
fn two_extended_links_agree_on_modulo_128_and_carry_data_past_the_wrap() {
    let (mut a, mut b) = pair(ext(), ext());
    let mut rng = Rng(11);
    assert!(a.connect(call("N0CALL"), &[]));
    run(&mut a, &mut b, 1000, 0, &mut rng);
    assert_eq!((a.state(), b.state()), (State::Connected, State::Connected));
    assert!(a.is_extended() && b.is_extended());
    // 3000 bytes in 16-byte frames is 188 I frames: past 128.
    exchange(&mut a, &mut b, 0, &mut rng);
    // And with a lossy channel.
    exchange(&mut a, &mut b, 15, &mut rng);
    assert!(a.idle() && b.idle());
}

#[test]
fn a_caller_that_asks_for_128_and_a_station_that_knows_only_2_0_fall_back_to_modulo_8() {
    let (mut a, mut b) = pair(ext(), plain());
    let mut rng = Rng(5);
    assert!(a.connect(call("N0CALL"), &[]));
    run(&mut a, &mut b, 2000, 0, &mut rng);
    assert_eq!((a.state(), b.state()), (State::Connected, State::Connected));
    assert!(!a.is_extended() && !b.is_extended());
    exchange(&mut a, &mut b, 0, &mut rng);
    // The other way round: a plain caller to an extended listener is 2.0 too.
    let (mut a, mut b) = pair(plain(), ext());
    assert!(a.connect(call("N0CALL"), &[]));
    run(&mut a, &mut b, 2000, 0, &mut rng);
    assert!(!a.is_extended() && !b.is_extended());
    assert_eq!((a.state(), b.state()), (State::Connected, State::Connected));
}

#[test]
fn the_first_frame_is_sabme_and_extended_frames_carry_two_control_bytes() {
    let (mut a, mut b) = pair(ext(), ext());
    let mut rng = Rng(1);
    let mut buf = [0u8; 400];
    assert!(a.connect(call("N0CALL"), &[]));
    let n = a.poll_tx(&mut buf).unwrap();
    assert_eq!(
        Frame::decode(&buf[..n]).unwrap().control,
        0x7F,
        "SABME with P"
    );
    b.rx_frame(&buf[..n]);
    run(&mut a, &mut b, 500, 0, &mut rng);
    assert!(a.is_extended());
    a.send(b"HELLO");
    let n = a.poll_tx(&mut buf).unwrap();
    // 14 address bytes, control 1 (N(S)=0), control 2 (N(R)=0, P=0), PID F0, data.
    assert_eq!(
        &buf[14..n],
        &[0x00, 0x00, 0xF0, b'H', b'E', b'L', b'L', b'O']
    );
    b.rx_frame(&buf[..n]);
    assert_eq!(drain(&mut b), b"HELLO");
    // b acknowledges with an RR: control 1 = 0x01, control 2 = N(R)=1 << 1.
    let n = b.poll_tx(&mut buf).unwrap();
    assert_eq!(&buf[14..n], &[0x01, 0x02]);
}

#[test]
fn a_2_0_station_that_answers_sabme_with_frmr_is_called_again_with_sabm() {
    let mut a = Link::new(call("W1BAW-1"), ext());
    let mut buf = [0u8; 400];
    assert!(a.connect(call("N0CALL"), &[]));
    let n = a.poll_tx(&mut buf).unwrap();
    assert_eq!(Frame::decode(&buf[..n]).unwrap().control & !0x10, 0x6F);
    // FRMR from N0CALL to us.
    let (dst, src) = (call("W1BAW-1"), call("N0CALL"));
    let fr = Fields {
        dst: &dst,
        src: &src,
        digis: &[],
        cr: CmdResp::Response,
        control: 0x87 | 0x10,
        pid: None,
        info: &[0x6F, 0, 1],
    };
    let m = encode_frame(&fr, &mut buf).unwrap();
    a.rx_frame(&buf[..m]);
    let n = a.poll_tx(&mut buf).unwrap();
    assert_eq!(
        Frame::decode(&buf[..n]).unwrap().control & !0x10,
        0x2F,
        "SABM next"
    );
    assert_eq!(a.state(), State::Connecting);
}

#[test]
fn a_bad_n_r_in_modulo_128_is_answered_with_a_five_byte_frmr() {
    let (mut a, mut b) = pair(ext(), ext());
    let mut rng = Rng(3);
    assert!(a.connect(call("N0CALL"), &[]));
    run(&mut a, &mut b, 1000, 0, &mut rng);
    // An RR from a with N(R) = 100: nothing is outstanding, so it is invalid.
    let (dst, src) = (call("N0CALL"), call("W1BAW-1"));
    let mut buf = [0u8; 400];
    let rr = Fields {
        dst: &dst,
        src: &src,
        digis: &[],
        cr: CmdResp::Command,
        control: 0x01,
        pid: None,
        info: &[100 << 1],
    };
    let m = encode_frame(&rr, &mut buf).unwrap();
    b.rx_frame(&buf[..m]);
    let n = b.poll_tx(&mut buf).unwrap();
    let f = Frame::decode(&buf[..n]).unwrap();
    assert_eq!(f.control & !0x10, 0x87);
    assert_eq!(f.info.len(), 5, "{:?}", f.info);
    assert_eq!(f.info[0], 0x01, "the rejected control field");
    assert_eq!(f.info[4] & 8, 8, "Z: N(R) invalid");
}

#[test]
fn sequence_numbers_on_the_wire_count_past_seven_and_wrap_at_128() {
    let (mut a, mut b) = pair(ext(), ext());
    let mut rng = Rng(2);
    assert!(a.connect(call("N0CALL"), &[]));
    run(&mut a, &mut b, 1000, 0, &mut rng);
    let mut seen = Vec::new();
    let mut buf = [0u8; 400];
    let data = vec![0x55u8; 16];
    for _ in 0..300 {
        a.send(&data);
        while let Some(n) = a.poll_tx(&mut buf) {
            let f = Frame::decode(&buf[..n]).unwrap();
            if f.control & 1 == 0 {
                seen.push(f.control >> 1);
            }
            b.rx_frame(&buf[..n]);
        }
        while let Some(n) = b.poll_tx(&mut buf) {
            a.rx_frame(&buf[..n]);
        }
        drain(&mut b);
    }
    assert!(seen.len() >= 300, "{}", seen.len());
    assert_eq!(*seen.iter().max().unwrap(), 127, "N(S) reaches 127");
    // After 127 comes 0.
    let i = seen.iter().position(|&s| s == 127).unwrap();
    assert_eq!(seen[i + 1], 0);
    // And each is one more than the one before (modulo 128), none repeated.
    assert!(seen.windows(2).all(|w| w[1] == (w[0] + 1) & 127));
}
