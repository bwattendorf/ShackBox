//! End to end: build DMR Tier III CSBKs with our own encoder (header, fields
//! and a real CRC), feed them to the follower, and check it follows a wanted
//! talkgroup to the granted channel and returns. Receive only throughout:
//! the follower only ever asks where to tune. Values are made up.

use dmrtrunk::crc::{make, MASK_CSBK};
use dmrtrunk::csbk::op;
use dmrtrunk::{DmrTrunk, Event, Tune};

fn put_bits(b: &mut [u8; 12], off: usize, n: usize, v: u32) {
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

/// A CSBK with a valid CRC (default mask).
fn csbk(csbko: u8, build: impl FnOnce(&mut [u8; 12])) -> [u8; 12] {
    let mut b = [0u8; 12];
    b[0] = csbko & 0x3F;
    b[1] = 0x00; // standard FID
    build(&mut b);
    make(&mut b, MASK_CSBK);
    b
}

fn grant(lpcn: u16, slot2: bool, tg: u32, src: u32) -> [u8; 12] {
    csbk(op::TV_GRANT, |b| {
        const P: usize = 16;
        put_bits(b, P, 12, u32::from(lpcn));
        put_bits(b, P + 12, 1, if slot2 { 1 } else { 0 });
        put_bits(b, P + 16, 24, tg);
        put_bits(b, P + 40, 24, src);
    })
}

fn aloha() -> [u8; 12] {
    csbk(op::C_ALOHA, |b| put_bits(b, 16 + 24, 16, 0x1234))
}

fn drain(t: &mut DmrTrunk) -> Vec<Event> {
    let mut v = Vec::new();
    while let Some(e) = t.follow().next_event() {
        v.push(e);
    }
    v
}

fn ready() -> DmrTrunk {
    let mut t = DmrTrunk::new();
    // a UHF control channel and band plan
    assert!(t.follow().add_control(451_012_500));
    assert!(t.plan().set_linear(451_000_000, 25_000, 1));
    assert!(t.follow().add_talkgroup(100, 0, false));
    assert!(t.follow().add_talkgroup(200, 5, false));
    assert!(t.follow().add_talkgroup(300, 0, true)); // locked out
    t.follow().start(0);
    assert_eq!(t.follow().take_tune().map(|x| x.freq_hz), Some(451_012_500));
    t
}

#[test]
fn follows_group_call_and_returns() {
    let mut t = ready();
    t.on_csbk(&aloha(), 10); // locks control
    assert_eq!(t.follow().state(), 2);
    // grant TG 100 on LPCN 3 (TS2)
    t.on_csbk(&grant(3, true, 100, 777), 20);
    assert_eq!(t.counts().csbk_ok, 2);
    assert_eq!(t.counts().grants, 1);
    let tune = t.follow().take_tune().expect("voice tune");
    assert_eq!(
        tune,
        Tune {
            freq_hz: 451_050_000, // 451.000 + (3-1)*25k
            voice: true,
            tg: 100,
            src: 777,
            slot: 2,
        }
    );
    t.on_voice(30);
    assert_eq!(t.follow().state(), 3);
    assert!(drain(&mut t).iter().any(|e| matches!(
        e,
        Event::CallStart {
            tg: 100,
            slot: 2,
            ..
        }
    )));
    t.on_terminator(40);
    let hang = t.follow().times().hang_ms;
    t.poll(40 + hang);
    assert_eq!(t.follow().state(), 2);
    assert_eq!(t.follow().take_tune().map(|x| x.freq_hz), Some(451_012_500));
}

#[test]
fn locked_out_and_unlisted() {
    let mut t = ready();
    t.on_csbk(&aloha(), 10);
    t.on_csbk(&grant(3, false, 300, 1), 20); // locked out
    assert!(t.follow().take_tune().is_none());
    t.on_csbk(&grant(3, false, 999, 1), 30); // unlisted, off
    assert!(t.follow().take_tune().is_none());
    t.follow().set_follow_unlisted(true);
    t.on_csbk(&grant(3, false, 999, 1), 40);
    assert!(t.follow().take_tune().is_some_and(|x| x.tg == 999));
}

#[test]
fn encrypted_found_on_voice_channel_leaves() {
    let mut t = ready();
    t.on_csbk(&aloha(), 10);
    t.on_csbk(&grant(3, false, 100, 1), 20);
    t.follow().take_tune();
    t.on_voice(30);
    assert_eq!(t.follow().state(), 3);
    // the embedded LC privacy bit → firmware calls voice_encrypted
    t.voice_encrypted(35);
    assert_eq!(t.follow().state(), 2);
    assert!(t.follow().take_tune().is_some_and(|x| !x.voice));
}

#[test]
fn data_grant_not_followed() {
    let mut t = ready();
    t.on_csbk(&aloha(), 10);
    let g = csbk(op::TD_GRANT, |b| {
        put_bits(b, 16, 12, 3);
        put_bits(b, 16 + 16, 24, 100);
    });
    t.on_csbk(&g, 20);
    assert!(t.follow().take_tune().is_none());
    assert_eq!(t.counts().data_grants, 1);
    assert_eq!(t.counts().grants, 0);
}

#[test]
fn bad_crc_ignored() {
    let mut t = ready();
    let mut g = grant(3, false, 100, 1);
    g[5] ^= 0x20; // corrupt an information bit after the CRC was made
    t.on_csbk(&g, 10);
    assert_eq!(t.counts().csbk_bad, 1);
    assert_eq!(t.counts().csbk_ok, 0);
    assert_eq!(t.follow().state(), 1); // never locked control
    assert!(t.follow().take_tune().is_none());
}

#[test]
fn no_plan_grant_reported() {
    let mut t = DmrTrunk::new();
    assert!(t.follow().add_control(451_012_500));
    assert!(t.follow().add_talkgroup(100, 0, false));
    // no plan set
    t.follow().start(0);
    t.follow().take_tune();
    t.on_csbk(&aloha(), 10);
    t.on_csbk(&grant(7, false, 100, 1), 20);
    assert!(t.follow().take_tune().is_none());
    assert_eq!(t.follow().counts().no_plan, 1);
    assert!(drain(&mut t).iter().any(|e| matches!(
        e,
        Event::NoPlan {
            tg: 100,
            channel: 7
        }
    )));
}

#[test]
fn alt_crc_mask() {
    let mut t = ready();
    t.set_crc_mask(dmrtrunk::crc::MASK_CSBK_ALT);
    // a CSBK made with the default mask now fails
    t.on_csbk(&aloha(), 10);
    assert_eq!(t.counts().csbk_bad, 1);
    // one made with the alt mask passes
    let mut b = [0u8; 12];
    b[0] = op::C_ALOHA & 0x3F;
    make(&mut b, dmrtrunk::crc::MASK_CSBK_ALT);
    t.on_csbk(&b, 20);
    assert_eq!(t.counts().csbk_ok, 1);
}

#[test]
fn fuzz_random_csbks_never_panic_never_transmit() {
    // A tiny xorshift; feed arbitrary 12-byte blocks and timestamps. The
    // follower must never panic and never ask to tune a blocked frequency.
    let mut t = ready();
    t.plan().set_linear(1, 1, 0); // maps channel→channel Hz, so low (blocked? no)
    let mut x: u32 = 0x1234_5678;
    let mut next = || {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        x
    };
    for i in 0..20_000u32 {
        let mut b = [0u8; 12];
        for byte in b.iter_mut() {
            *byte = (next() & 0xFF) as u8;
        }
        t.on_csbk(&b, i);
        if i % 3 == 0 {
            t.on_voice(i);
        }
        if i % 7 == 0 {
            t.on_terminator(i);
        }
        if i % 11 == 0 {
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
