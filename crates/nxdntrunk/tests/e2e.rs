//! End to end: build NXDN RCCH control-channel messages with our own encoder
//! (opcode, MODELLED fields and a real CRC), feed them to the follower, and
//! check it follows a wanted talkgroup to the granted channel and returns.
//! Receive only throughout. Values are made up.

use nxdntrunk::crc::{make, MSG_BYTES};
use nxdntrunk::rcch::op;
use nxdntrunk::{Event, NxdnTrunk, Tune};

fn put_bits(b: &mut [u8; MSG_BYTES], off: usize, n: usize, v: u32) {
    for i in 0..n {
        let p = off + i;
        let bit = ((v >> (n - 1 - i)) & 1) as u8;
        let idx = p >> 3;
        let mask = 1u8 << (7 - (p & 7));
        if bit != 0 {
            b[idx] |= mask;
        } else {
            b[idx] &= !mask;
        }
    }
}

fn msg(opcode: u8, build: impl FnOnce(&mut [u8; MSG_BYTES])) -> [u8; MSG_BYTES] {
    let mut b = [0u8; MSG_BYTES];
    b[0] = opcode;
    build(&mut b);
    make(&mut b, 0xFFFF);
    b
}

fn grant(channel: u16, dest: u16, source: u16, enc: bool) -> [u8; MSG_BYTES] {
    msg(op::VCALL_ASSGN, |b| {
        const P: usize = 8;
        let options = 0x20 | if enc { 0x40 } else { 0 }; // group, maybe cipher
        put_bits(b, P, 8, options);
        put_bits(b, P + 8, 16, u32::from(source));
        put_bits(b, P + 24, 16, u32::from(dest));
        put_bits(b, P + 40, 16, u32::from(channel));
    })
}

fn site() -> [u8; MSG_BYTES] {
    msg(op::SITE_INFO, |b| put_bits(b, 8, 16, 0x0042))
}

fn drain(t: &mut NxdnTrunk) -> Vec<Event> {
    let mut v = Vec::new();
    while let Some(e) = t.follow().next_event() {
        v.push(e);
    }
    v
}

fn ready() -> NxdnTrunk {
    let mut t = NxdnTrunk::new();
    assert!(t.follow().add_control(152_000_000));
    assert!(t.plan().set_linear(152_100_000, 12_500, 1));
    assert!(t.follow().add_talkgroup(60000, 0, false));
    assert!(t.follow().add_talkgroup(60001, 0, true)); // locked out
    t.follow().start(0);
    assert_eq!(t.follow().take_tune().map(|x| x.freq_hz), Some(152_000_000));
    t
}

#[test]
fn follows_group_call_and_returns() {
    let mut t = ready();
    t.on_rcch(&site(), 10);
    assert_eq!(t.follow().state(), 2);
    assert_eq!(t.site(), 0x0042);
    t.on_rcch(&grant(5, 60000, 1234, false), 20);
    assert_eq!(t.counts().grants, 1);
    let tune = t.follow().take_tune().expect("voice tune");
    assert_eq!(
        tune,
        Tune {
            freq_hz: 152_150_000, // 152.100 + (5-1)*12.5k
            voice: true,
            tg: 60000,
            src: 1234,
            slot: 0,
        }
    );
    t.on_voice(30);
    assert_eq!(t.follow().state(), 3);
    assert!(drain(&mut t).iter().any(|e| matches!(
        e,
        Event::CallStart {
            tg: 60000,
            slot: 0,
            ..
        }
    )));
    t.on_terminator(40);
    let hang = t.follow().times().hang_ms;
    t.poll(40 + hang);
    assert_eq!(t.follow().state(), 2);
    assert_eq!(t.follow().take_tune().map(|x| x.freq_hz), Some(152_000_000));
}

#[test]
fn locked_out_and_encrypted() {
    let mut t = ready();
    t.on_rcch(&site(), 10);
    t.on_rcch(&grant(5, 60001, 1, false), 20); // locked out
    assert!(t.follow().take_tune().is_none());
    t.on_rcch(&grant(5, 60000, 1, true), 30); // encrypted grant
    assert!(t.follow().take_tune().is_none());
    assert_eq!(t.follow().counts().encrypted, 1);
    assert_eq!(t.follow().state(), 2);
}

#[test]
fn data_grant_not_followed() {
    let mut t = ready();
    t.on_rcch(&site(), 10);
    let g = msg(op::DCALL_ASSGN, |b| put_bits(b, 8 + 40, 16, 5));
    t.on_rcch(&g, 20);
    assert!(t.follow().take_tune().is_none());
    assert_eq!(t.counts().data_grants, 1);
    assert_eq!(t.counts().grants, 0);
}

#[test]
fn bad_crc_ignored() {
    let mut t = ready();
    let mut g = grant(5, 60000, 1, false);
    g[3] ^= 0x10; // corrupt an information bit
    t.on_rcch(&g, 10);
    assert_eq!(t.counts().msg_bad, 1);
    assert_eq!(t.follow().state(), 1); // never locked
}

#[test]
fn voice_channel_encryption_leaves() {
    let mut t = ready();
    t.on_rcch(&site(), 10);
    t.on_rcch(&grant(5, 60000, 1, false), 20);
    t.follow().take_tune();
    t.on_voice(30);
    assert_eq!(t.follow().state(), 3);
    t.voice_encrypted(35);
    assert_eq!(t.follow().state(), 2);
}

#[test]
fn alt_crc_init() {
    let mut t = ready();
    t.set_crc_init(0x0000);
    t.on_rcch(&site(), 10); // made with 0xFFFF -> fails now
    assert_eq!(t.counts().msg_bad, 1);
    let mut b = [0u8; MSG_BYTES];
    b[0] = op::SITE_INFO;
    make(&mut b, 0x0000);
    t.on_rcch(&b, 20);
    assert_eq!(t.counts().msg_ok, 1);
}

#[test]
fn fuzz_random_messages_never_panic_never_block_tune() {
    let mut t = ready();
    let mut x: u32 = 0xC0FF_EE11;
    let mut next = || {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        x
    };
    for i in 0..20_000u32 {
        let mut b = [0u8; MSG_BYTES];
        for byte in b.iter_mut() {
            *byte = (next() & 0xFF) as u8;
        }
        t.on_rcch(&b, i);
        if i % 3 == 0 {
            t.on_voice(i);
        }
        if i % 5 == 0 {
            t.on_terminator(i);
        }
        if i % 9 == 0 {
            t.voice_encrypted(i);
        }
        t.poll(i);
        loop {
            let tn = t.follow().take_tune();
            match tn {
                Some(tune) => assert!(!t.follow().is_blocked(tune.freq_hz)),
                None => break,
            }
        }
        let _ = drain(&mut t);
    }
}
