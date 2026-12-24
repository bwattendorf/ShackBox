//! The jitter buffer: in-order release, reordering, duplicates, late and
//! lost frames.

use iax2::jitter::{JitterBuffer, PopResult, PushResult};

/// A 20 ms stream at 8 kHz, timestamps 0, 20, 40, ...
const STEP: u32 = 20;
const DELAY: u32 = 40; // two frames of jitter headroom

fn frame(n: u8) -> [u8; 4] {
    [n, n, n, n]
}

#[test]
fn plays_frames_in_order_after_the_target_delay() {
    let mut jb: JitterBuffer<8> = JitterBuffer::new(DELAY, STEP);
    // Frames arrive as they are produced, play clock = produce clock.
    for i in 0..5u32 {
        let ts = i * STEP;
        let now = i * STEP; // produced in real time
        assert_eq!(jb.push(ts, &frame(i as u8), now), PushResult::Ok);
    }
    // Before the delay elapses, nothing plays.
    let mut out = [0u8; 4];
    assert_eq!(jb.pop(0, &mut out), PopResult::NotYet);
    // After the delay, frames come out in order, one per step.
    let mut got = Vec::new();
    for t in 0..=120u32 {
        if let PopResult::Frame { timestamp, len } = jb.pop(t, &mut out) {
            assert_eq!(len, 4);
            got.push((timestamp, out[0]));
        }
    }
    assert_eq!(got, vec![(0, 0), (20, 1), (40, 2), (60, 3), (80, 4)]);
}

#[test]
fn reordered_frames_are_sorted_out() {
    let mut jb: JitterBuffer<8> = JitterBuffer::new(DELAY, STEP);
    // Push 0, then 40, then 20 (out of order) while still early.
    assert_eq!(jb.push(0, &frame(0), 0), PushResult::Ok);
    assert_eq!(jb.push(40, &frame(2), 0), PushResult::Ok);
    assert_eq!(jb.push(20, &frame(1), 0), PushResult::Ok);
    let mut out = [0u8; 4];
    let mut got = Vec::new();
    for t in 0..=100u32 {
        if let PopResult::Frame { timestamp, .. } = jb.pop(t, &mut out) {
            got.push(timestamp);
        }
    }
    assert_eq!(got, vec![0, 20, 40]);
}

#[test]
fn a_lost_frame_becomes_a_gap_and_later_frames_still_play() {
    let mut jb: JitterBuffer<8> = JitterBuffer::new(DELAY, STEP);
    assert_eq!(jb.push(0, &frame(0), 0), PushResult::Ok);
    // frame at 20 is lost
    assert_eq!(jb.push(40, &frame(2), 0), PushResult::Ok);
    let mut out = [0u8; 4];
    let mut events = Vec::new();
    for t in 0..=120u32 {
        match jb.pop(t, &mut out) {
            PopResult::Frame { timestamp, .. } => events.push((timestamp as i64, false)),
            PopResult::Gap => events.push((-1, true)),
            _ => {}
        }
    }
    // Frame 0, then a gap where 20 should have been, then frame 40.
    assert!(events.contains(&(0, false)));
    assert!(events.contains(&(-1, true)));
    assert!(events.contains(&(40, false)));
    // Order: 0 before the gap, gap before 40.
    let pos0 = events.iter().position(|&e| e == (0, false)).unwrap();
    let posgap = events.iter().position(|&e| e == (-1, true)).unwrap();
    let pos40 = events.iter().position(|&e| e == (40, false)).unwrap();
    assert!(pos0 < posgap && posgap < pos40);
}

#[test]
fn late_and_duplicate_frames_are_refused() {
    let mut jb: JitterBuffer<8> = JitterBuffer::new(DELAY, STEP);
    assert_eq!(jb.push(0, &frame(0), 0), PushResult::Ok);
    assert_eq!(jb.push(20, &frame(1), 0), PushResult::Ok);
    // Duplicate timestamp.
    assert_eq!(jb.push(20, &frame(1), 0), PushResult::Duplicate);
    // Play frame 0 so the buffer advances past it.
    let mut out = [0u8; 4];
    assert!(matches!(
        jb.pop(DELAY, &mut out),
        PopResult::Frame { timestamp: 0, .. }
    ));
    // A frame older than what has already played is late.
    assert_eq!(jb.push(0, &frame(9), DELAY + 1), PushResult::Late);
}

#[test]
fn full_buffer_keeps_the_newest_and_never_overflows_payload() {
    let mut jb: JitterBuffer<2> = JitterBuffer::new(DELAY, STEP);
    assert_eq!(jb.push(0, &frame(0), 0), PushResult::Ok);
    assert_eq!(jb.push(20, &frame(1), 0), PushResult::Ok);
    // Full now. An older frame is refused; a newer one evicts the oldest.
    assert_eq!(jb.push(40, &frame(2), 0), PushResult::Ok);
    assert_eq!(jb.len(), 2);
    // An oversized payload is refused, not written.
    let big = [0u8; iax2::jitter::MAX_PAYLOAD + 1];
    assert_eq!(jb.push(60, &big, 0), PushResult::TooBig);
}

#[test]
fn empty_buffer_is_idle() {
    let mut jb: JitterBuffer<4> = JitterBuffer::new(DELAY, STEP);
    let mut out = [0u8; 4];
    assert_eq!(jb.pop(1000, &mut out), PopResult::Empty);
    assert!(jb.is_empty());
}
