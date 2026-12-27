//! The jitter buffer, in RTP timestamp units (8000 Hz, 160 per 20 ms frame).

use echolink::jitter::{JitterBuffer, PopResult, PushResult, FRAME_TS};

fn frame<const N: usize>(ts: u32, buf: &mut JitterBuffer<N>, now: u32) -> PushResult {
    let payload = [ts as u8; 33];
    buf.push(ts, &payload, now)
}

#[test]
fn plays_in_order_after_target_delay() {
    // target delay 480 ts = 60 ms.
    let mut jb: JitterBuffer<8> = JitterBuffer::new(480);
    // Three frames arrive at play clock 0, timestamps 1000, 1160, 1320.
    assert_eq!(frame(1000, &mut jb, 0), PushResult::Ok);
    assert_eq!(frame(1000 + FRAME_TS, &mut jb, 0), PushResult::Ok);
    assert_eq!(frame(1000 + 2 * FRAME_TS, &mut jb, 0), PushResult::Ok);

    let mut out = [0u8; 33];
    // Before the delay has elapsed (skew makes due_ts < 1000), nothing yet.
    assert_eq!(jb.pop(0, &mut out), PopResult::NotYet);
    // After 60 ms (480 ts) the first frame is due.
    match jb.pop(480, &mut out) {
        PopResult::Frame { timestamp, len } => {
            assert_eq!(timestamp, 1000);
            assert_eq!(len, 33);
        }
        other => panic!("expected frame, got {other:?}"),
    }
    // The next at +20 ms.
    match jb.pop(480 + FRAME_TS, &mut out) {
        PopResult::Frame { timestamp, .. } => assert_eq!(timestamp, 1160),
        other => panic!("expected frame, got {other:?}"),
    }
}

#[test]
fn out_of_order_is_sorted() {
    let mut jb: JitterBuffer<8> = JitterBuffer::new(160);
    assert_eq!(frame(2000 + FRAME_TS, &mut jb, 0), PushResult::Ok);
    assert_eq!(frame(2000, &mut jb, 0), PushResult::Ok);
    let mut out = [0u8; 33];
    match jb.pop(160, &mut out) {
        PopResult::Frame { timestamp, .. } => assert_eq!(timestamp, 2000),
        o => panic!("{o:?}"),
    }
    match jb.pop(160 + FRAME_TS, &mut out) {
        PopResult::Frame { timestamp, .. } => assert_eq!(timestamp, 2000 + FRAME_TS),
        o => panic!("{o:?}"),
    }
}

#[test]
fn duplicate_and_late_rejected() {
    let mut jb: JitterBuffer<8> = JitterBuffer::new(160);
    assert_eq!(frame(100, &mut jb, 0), PushResult::Ok);
    assert_eq!(frame(100, &mut jb, 0), PushResult::Duplicate);
    let mut out = [0u8; 33];
    let _ = jb.pop(160, &mut out); // plays 100, next_ts advances
                                   // A frame older than next_ts now arrives: late.
    assert_eq!(frame(100, &mut jb, 200), PushResult::Late);
}

#[test]
fn missing_frame_is_a_gap() {
    let mut jb: JitterBuffer<8> = JitterBuffer::new(160);
    assert_eq!(frame(500, &mut jb, 0), PushResult::Ok);
    // Skip 500+160; provide 500+320.
    assert_eq!(frame(500 + 2 * FRAME_TS, &mut jb, 0), PushResult::Ok);
    let mut out = [0u8; 33];
    assert!(matches!(jb.pop(160, &mut out), PopResult::Frame { .. }));
    // The next expected (500+160) is missing but a later one is held: gap.
    assert_eq!(jb.pop(160 + FRAME_TS, &mut out), PopResult::Gap);
    assert!(matches!(
        jb.pop(160 + 2 * FRAME_TS, &mut out),
        PopResult::Frame { .. }
    ));
}

#[test]
fn too_big_payload() {
    let mut jb: JitterBuffer<2> = JitterBuffer::new(0);
    let big = [0u8; echolink::jitter::MAX_PAYLOAD + 1];
    assert_eq!(jb.push(1, &big, 0), PushResult::TooBig);
}

#[test]
fn full_evicts_oldest_for_newer() {
    let mut jb: JitterBuffer<2> = JitterBuffer::new(1_000_000); // never due
    assert_eq!(frame(10, &mut jb, 0), PushResult::Ok);
    assert_eq!(frame(20, &mut jb, 0), PushResult::Ok);
    // Full; a newer frame evicts the oldest (10).
    assert_eq!(frame(30, &mut jb, 0), PushResult::Ok);
    assert_eq!(jb.len(), 2);
    // An older-than-oldest frame when full is refused.
    assert_eq!(frame(5, &mut jb, 0), PushResult::Full);
}

#[test]
fn reset_clears() {
    let mut jb: JitterBuffer<4> = JitterBuffer::new(0);
    assert_eq!(frame(1, &mut jb, 0), PushResult::Ok);
    assert!(!jb.is_empty());
    jb.reset();
    assert!(jb.is_empty());
    let mut out = [0u8; 33];
    assert_eq!(jb.pop(100, &mut out), PopResult::Empty);
}
