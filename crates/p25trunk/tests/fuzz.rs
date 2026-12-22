//! Fuzz the parsers with junk: no panic, no endless loop, and the follower
//! never asks to tune a blocked or out-of-range frequency. Every value
//! here is random; nothing real.
mod common;
use common::*;
use p25trunk::demod::{Frame, Receiver};
use p25trunk::trunk::Trunk;
use p25trunk::tsbk;

#[test]
fn tsbk_parse_never_panics_on_junk() {
    let mut rng = Rng(0xA5A5_1234_DEAD_BEEF);
    for _ in 0..300_000u32 {
        let mut b = [0u8; 12];
        for x in b.iter_mut() {
            *x = (rng.next() & 0xFF) as u8;
        }
        // parse must be total: any byte pattern decodes to something.
        let _ = tsbk::parse(&b);
        // the accessors must not panic either.
        let _ = (
            tsbk::last(&b),
            tsbk::protected(&b),
            tsbk::opcode(&b),
            tsbk::mfid(&b),
        );
    }
}

#[test]
fn follower_survives_junk_and_never_tunes_a_forbidden_frequency() {
    let mut rng = Rng(0x0123_4567_89AB_CDEF);
    let mut t = Trunk::new();
    // a VHF/UHF radio with two receive ranges and an extra block
    assert!(t.add_rx_range(144_000_000, 148_000_000));
    assert!(t.add_rx_range(420_000_000, 450_000_000));
    assert!(t.add_blocked(445_500_000, 446_000_000));
    assert!(t.add_control(146_000_000));
    assert!(t.add_control(445_000_000));
    t.add_talkgroup(100, 5, false);
    t.add_talkgroup(200, 1, true);
    t.set_follow_unlisted(true);
    let mut now = 1000u32;
    t.start(now);

    let check = |t: &mut Trunk| {
        while let Some(tune) = t.take_tune() {
            assert!(
                t.is_tunable(tune.freq_hz),
                "asked to tune a forbidden frequency {}",
                tune.freq_hz
            );
        }
        while t.next_event().is_some() {}
    };

    for i in 0..400_000u32 {
        let r = rng.next();
        let f = match r & 3 {
            0 => Frame::NidFail,
            1 => Frame::Nid {
                nac: (r >> 8) as u16 & 0xFFF,
                duid: (r >> 20) as u8 & 0xF,
                corrected: (r >> 24) as u8 & 0x1F,
                inverted: r & 0x80 != 0,
            },
            _ => {
                let mut b = [0u8; 12];
                for x in b.iter_mut() {
                    *x = (rng.next() & 0xFF) as u8;
                }
                Frame::Tsbk {
                    bytes: b,
                    ok: rng.next() & 1 == 0,
                    corrected: (rng.next() & 0xFF) as u8,
                }
            }
        };
        t.on_frame(f, now);
        if rng.next() & 0x3F == 0 {
            t.on_voice_algid((rng.next() & 0xFF) as u8, (rng.next() & 0xFFFF) as u16, now);
        }
        if i % 97 == 0 {
            now = now.wrapping_add((rng.next() & 0x7FF) as u32);
            t.poll(now);
            check(&mut t);
        }
    }
    check(&mut t);
}

#[test]
fn receiver_survives_random_discriminator() {
    // Raw junk straight into the C4FM receiver, routed on to the follower:
    // the whole receive-and-parse chain must survive and never tune a
    // forbidden frequency.
    let mut rng = Rng(0xDEAD_0001_FACE_0002);
    let mut rx = Receiver::new();
    let mut t = Trunk::new();
    assert!(t.add_rx_range(420_000_000, 450_000_000));
    assert!(t.add_control(445_000_000));
    t.add_talkgroup(100, 5, false);
    t.set_follow_unlisted(true);
    t.start(0);
    let mut now = 0u32;
    for i in 0..600_000u32 {
        let x = (rng.gauss() * 8000.0) as i32;
        let x = x.clamp(-32768, 32767) as i16;
        if let Some(f) = rx.push(x) {
            t.on_frame(f, now);
        }
        if i % 480 == 0 {
            now = now.wrapping_add(10);
            t.poll(now);
            while let Some(tune) = t.take_tune() {
                assert!(t.is_tunable(tune.freq_hz));
            }
            while t.next_event().is_some() {}
        }
    }
}
