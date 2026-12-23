//! End-to-end follower tests: build a scrambled superframe with our own
//! encoder, run it through the follower, and check the slots are separated,
//! the MAC fields come out right, encryption is flagged, and noise produces
//! no call events.

mod common;

use common::Rng;
use p25p2::burst::DIBITS;
use p25p2::fec;
use p25p2::follow::{Event, Follow};
use p25p2::mac;
use p25p2::voice::CountSink;

const WACN: u32 = 0xBB542;
const SYSID: u16 = 0x2F3;
const COLOR: u16 = 0x2AB;

/// MAC_PTT PDU payload bits (opcode + algid + kid + source + group), MSB
/// first, matching `mac::parse`.
fn ptt_bits(algid: u8, kid: u16, source: u32, group: u16, len: usize) -> Vec<u8> {
    let mut b = Vec::new();
    push(&mut b, u32::from(mac::op::PTT), 8);
    push(&mut b, u32::from(algid), 8);
    push(&mut b, u32::from(kid), 16);
    push(&mut b, source, 24);
    push(&mut b, u32::from(group), 16);
    b.resize(len, 0);
    b
}

/// An ACTIVE PDU embedding a group-voice message then a network-status
/// message.
fn active_group_net(group: u16, source: u32, len: usize) -> Vec<u8> {
    let mut b = Vec::new();
    push(&mut b, u32::from(mac::op::ACTIVE), 8);
    // group voice channel user
    push(&mut b, u32::from(mac::msg::GROUP_VOICE), 8);
    push(&mut b, 0, 8); // svc options
    push(&mut b, u32::from(group), 16);
    push(&mut b, source, 24);
    // network status
    push(&mut b, u32::from(mac::msg::NET_STATUS), 8);
    push(&mut b, WACN, 20);
    push(&mut b, u32::from(SYSID), 12);
    push(&mut b, u32::from(COLOR), 12);
    b.resize(len, 0);
    b
}

fn end_bits(group: u16, source: u32, len: usize) -> Vec<u8> {
    let mut b = Vec::new();
    push(&mut b, u32::from(mac::op::END_PTT), 8);
    push(&mut b, u32::from(COLOR), 12);
    push(&mut b, source, 24);
    push(&mut b, u32::from(group), 16);
    b.resize(len, 0);
    b
}

fn push(b: &mut Vec<u8>, v: u32, n: usize) {
    for i in (0..n).rev() {
        b.push(((v >> i) & 1) as u8);
    }
}

/// Build and scramble a signalling burst at `index`.
fn sig(index: usize, duid: u8, payload: &[u8], facch: bool) -> [u8; DIBITS] {
    let mut b = common::signalling_burst(duid, payload, facch);
    common::scramble_for(&mut b, index, WACN, SYSID, COLOR, facch);
    b
}

/// Build and scramble a 4V voice burst at `index` with recognisable frames.
fn voice(index: usize, tag: u8) -> [u8; DIBITS] {
    let mut frames = [[0u8; 72]; 4];
    for (fi, f) in frames.iter_mut().enumerate() {
        for (bi, bit) in f.iter_mut().enumerate() {
            *bit = ((tag as usize + fi + bi) & 1) as u8;
        }
    }
    let mut b = common::voice_burst(fec::duid::VOICE_4V, &frames);
    common::scramble_for(&mut b, index, WACN, SYSID, COLOR, false);
    b
}

#[test]
fn superframe_two_slots_mac_and_voice() {
    // slot0: clear call G0/S0; slot1: encrypted call G1/S1.
    let g0 = 0x1234u16;
    let s0 = 0x0000_ABCDu32;
    let g1 = 0x4321u16;
    let s1 = 0x0000_DEF0u32;

    let facch_len = 144;
    let sacch_len = 168;

    let mut bursts = [[0u8; DIBITS]; 12];
    // burst 0 (slot0): FACCH PTT, clear
    bursts[0] = sig(
        0,
        fec::duid::FACCH,
        &ptt_bits(mac::ALGID_CLEAR, 0, s0, g0, facch_len),
        true,
    );
    // burst 1 (slot1): FACCH PTT, encrypted (algid 0x84, kid 0x1007)
    bursts[1] = sig(
        1,
        fec::duid::FACCH,
        &ptt_bits(0x84, 0x1007, s1, g1, facch_len),
        true,
    );
    // voice bursts
    for (i, idx) in [2usize, 4, 6, 8].iter().enumerate() {
        bursts[*idx] = voice(*idx, 0x10 + i as u8); // slot0
    }
    for (i, idx) in [3usize, 5, 7, 9].iter().enumerate() {
        bursts[*idx] = voice(*idx, 0x20 + i as u8); // slot1
    }
    // burst 10 (slot1): SACCH ACTIVE: group voice + network status
    bursts[10] = sig(
        10,
        fec::duid::SACCH,
        &active_group_net(g1, s1, sacch_len),
        false,
    );
    // burst 11 (slot0): SACCH ACTIVE: group voice + network status
    bursts[11] = sig(
        11,
        fec::duid::SACCH,
        &active_group_net(g0, s0, sacch_len),
        false,
    );

    let mut f = Follow::new();
    f.set_system(WACN, SYSID, COLOR);
    let mut sink = CountSink::default();
    f.on_superframe(&bursts, &mut sink);

    // collect events
    let mut starts = Vec::new();
    let mut enc = Vec::new();
    let mut system = 0;
    while let Some(e) = f.next_event() {
        match e {
            Event::CallStart {
                slot,
                group,
                source,
                encrypted,
            } => starts.push((slot, group, source, encrypted)),
            Event::Encrypted {
                slot, algid, kid, ..
            } => enc.push((slot, algid, kid)),
            Event::System { wacn, sysid, color } => {
                assert_eq!((wacn, sysid, color), (WACN, SYSID, COLOR));
                system += 1;
            }
            _ => {}
        }
    }

    assert!(
        starts.contains(&(0, g0, s0, false)),
        "slot0 clear call start missing: {starts:?}"
    );
    assert!(
        starts.contains(&(1, g1, s1, true)),
        "slot1 encrypted call start missing: {starts:?}"
    );
    assert!(
        enc.contains(&(1, 0x84, 0x1007)),
        "encrypted event missing: {enc:?}"
    );
    assert!(system >= 1, "network status not reported");

    // slot0 and slot1 each saw 4 voice bursts * 4 frames = 16 frames.
    assert_eq!(sink.count[0], 16, "slot0 voice frames");
    assert_eq!(sink.count[1], 16, "slot1 voice frames");
    // all slot1 frames are flagged encrypted (16); slot0 none.
    assert_eq!(
        sink.encrypted, 16,
        "encrypted voice frames should be slot1's 16"
    );

    // signalling decoded cleanly
    assert_eq!(f.facch_ok, 2);
    assert_eq!(f.sacch_ok, 2);
    assert_eq!(f.crc_bad, 0);
    assert_eq!(f.rs_bad, 0);
}

#[test]
fn noise_produces_no_call_events() {
    let mut rng = Rng(0x00C0_FFEE_1234_5678);
    for _ in 0..40 {
        let mut bursts = [[0u8; DIBITS]; 12];
        for b in bursts.iter_mut() {
            for d in b.iter_mut() {
                *d = (rng.next() & 3) as u8;
            }
        }
        let mut f = Follow::new();
        f.set_system(WACN, SYSID, COLOR);
        let mut sink = CountSink::default();
        f.on_superframe(&bursts, &mut sink);
        let ev = f.next_event();
        assert!(ev.is_none(), "noise produced an event: {ev:?}");
        // With no established call, no voice frames are forwarded either.
        assert_eq!(sink.count, [0, 0], "noise forwarded voice frames");
    }
}

/// A SACCH IDLE burst (valid signalling, carries no message) to fill
/// positions a test does not otherwise use, so zero bursts do not decode as
/// voice.
fn idle(index: usize) -> [u8; DIBITS] {
    let mut payload = vec![0u8; 168];
    for (i, p) in payload.iter_mut().take(8).enumerate() {
        *p = (mac::op::IDLE >> (7 - i)) & 1;
    }
    sig(index, fec::duid::SACCH, &payload, false)
}

#[test]
fn call_end_stops_voice_in_the_next_superframe() {
    let g0 = 0x0555u16;
    let s0 = 0x0000_1122u32;

    // Superframe A: start the call on slot0, carry one slot0 voice burst,
    // then end the call on burst 11 (slot0). Fill the rest with idle.
    let mut a = [[0u8; DIBITS]; 12];
    for (i, b) in a.iter_mut().enumerate() {
        *b = idle(i);
    }
    a[0] = sig(
        0,
        fec::duid::FACCH,
        &ptt_bits(mac::ALGID_CLEAR, 0, s0, g0, 144),
        true,
    );
    a[2] = voice(2, 0x30); // slot0 voice while active
    a[11] = sig(11, fec::duid::SACCH, &end_bits(g0, s0, 168), false);

    // Superframe B: slot0 voice bursts, but the call has ended -> dropped.
    let mut b = [[0u8; DIBITS]; 12];
    for (i, x) in b.iter_mut().enumerate() {
        *x = idle(i);
    }
    b[2] = voice(2, 0x31);
    b[4] = voice(4, 0x32);

    let mut f = Follow::new();
    f.set_system(WACN, SYSID, COLOR);
    let mut sink = CountSink::default();
    f.on_superframe(&a, &mut sink);

    let mut saw_start = false;
    let mut saw_end = false;
    while let Some(e) = f.next_event() {
        match e {
            Event::CallStart { slot: 0, .. } => saw_start = true,
            Event::CallEnd { slot: 0, group } => {
                assert_eq!(group, g0);
                saw_end = true;
            }
            _ => {}
        }
    }
    assert!(saw_start && saw_end, "expected start and end on slot0");
    assert_eq!(sink.count[0], 4, "only the one active slot0 voice burst");
    assert_eq!(f.crc_bad, 0, "idle/signalling must decode cleanly");

    // Now superframe B: the ended call must not forward any voice.
    let before = sink.count[0];
    f.on_superframe(&b, &mut sink);
    assert_eq!(sink.count[0], before, "voice after END must be dropped");
}
