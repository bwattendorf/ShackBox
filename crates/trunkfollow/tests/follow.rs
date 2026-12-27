//! Receive-only trunk follower behaviour, driven by the calls a protocol
//! layer would make. Frequencies and talkgroups are made up.

use trunkfollow::{Event, Follow, Times, TIME_LIMITS, TIME_MIN_MS};

// A control channel and two voice channels in the 2 m / 70 cm receive range
// (so is_tunable is true without setting rx ranges).
const CC: u32 = 453_012_500;
const VF1: u32 = 453_050_000;
const VF2: u32 = 453_075_000;

fn drain(f: &mut Follow) -> Vec<Event> {
    let mut v = Vec::new();
    while let Some(e) = f.next_event() {
        v.push(e);
    }
    v
}

fn setup() -> Follow {
    let mut f = Follow::new();
    assert!(f.add_control(CC));
    assert!(f.add_talkgroup(1001, 0, false));
    assert!(f.add_talkgroup(1002, 5, false));
    assert!(f.add_talkgroup(1003, 0, true)); // locked out
    f
}

#[test]
fn hunts_then_locks_control() {
    let mut f = setup();
    f.start(0);
    // first tune is the control channel
    let t = f.take_tune().expect("a tune");
    assert_eq!(t.freq_hz, CC);
    assert!(!t.voice);
    assert_eq!(f.state(), 1); // hunting
    f.cc_activity(10);
    assert_eq!(f.state(), 2); // control locked
    assert_eq!(f.control_freq(), CC);
    assert!(matches!(f.next_event(), Some(Event::ControlFound { freq_hz }) if freq_hz == CC));
}

#[test]
fn grant_tune_voice_terminator_return() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    // a grant for a wanted talkgroup
    f.grant(100, 1001, 42, VF1, 5, 0, false);
    let t = f.take_tune().expect("voice tune");
    assert!(t.voice);
    assert_eq!(t.freq_hz, VF1);
    assert_eq!(t.tg, 1001);
    assert_eq!(t.src, 42);
    assert_eq!(f.state(), 3);
    // voice heard
    f.voice(110);
    assert_eq!(f.counts().calls, 1);
    let evs = drain(&mut f);
    assert!(evs
        .iter()
        .any(|e| matches!(e, Event::Grant { tg: 1001, .. })));
    assert!(evs
        .iter()
        .any(|e| matches!(e, Event::CallStart { tg: 1001, freq_hz, .. } if *freq_hz == VF1)));
    // terminator, then hang expires
    f.voice_end(120);
    assert_eq!(f.state(), 4); // hang
    f.poll(120 + f.times().hang_ms); // exactly at hang: ended
    assert_eq!(f.state(), 2); // back on control
    let back = f.take_tune().expect("return tune");
    assert_eq!(back.freq_hz, CC);
    assert!(!back.voice);
    assert!(drain(&mut f).iter().any(|e| matches!(
        e,
        Event::CallEnd {
            tg: 1001,
            clean: true
        }
    )));
}

#[test]
fn voice_timeout_when_no_voice() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.grant(100, 1001, 0, VF1, 5, 0, false);
    f.take_tune();
    // never any voice; times out
    f.poll(100 + f.times().voice_timeout_ms);
    assert_eq!(f.state(), 2);
    assert!(f.take_tune().is_some_and(|t| t.freq_hz == CC));
    // find the CallEnd with clean=false
    let mut clean_false = false;
    while let Some(e) = f.next_event() {
        if let Event::CallEnd { tg: 1001, clean } = e {
            clean_false = !clean;
        }
    }
    assert!(clean_false);
}

#[test]
fn locked_out_group_never_followed() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.grant(100, 1003, 0, VF1, 5, 0, false); // locked out
    assert!(f.take_tune().is_none());
    assert_eq!(f.state(), 2); // still on control
}

#[test]
fn unlisted_group_ignored_until_enabled() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.grant(100, 7777, 0, VF1, 5, 0, false); // not in the list
    assert!(f.take_tune().is_none());
    f.set_follow_unlisted(true);
    f.grant(200, 7777, 0, VF1, 5, 0, false);
    assert!(f.take_tune().is_some_and(|t| t.freq_hz == VF1));
    // but a listed lockout still wins over unlisted
    f.voice(210);
    f.voice_end(220);
    f.poll(220 + f.times().hang_ms + f.times().recent_ms);
    f.take_tune();
    f.grant(100_000, 1003, 0, VF2, 7, 0, false);
    assert!(f.take_tune().is_none());
}

#[test]
fn encrypted_grant_skipped() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.grant(100, 1001, 0, VF1, 5, 0, true); // encrypted
    assert!(f.take_tune().is_none());
    assert_eq!(f.counts().encrypted, 1);
    assert!(drain(&mut f)
        .iter()
        .any(|e| matches!(e, Event::Encrypted { tg: 1001 })));
    assert_eq!(f.state(), 2);
}

#[test]
fn encrypted_voice_leaves_at_once() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.grant(100, 1001, 0, VF1, 5, 0, false);
    f.take_tune();
    f.voice(110);
    f.voice_encrypted(120);
    assert_eq!(f.state(), 2);
    assert!(f.take_tune().is_some_and(|t| t.freq_hz == CC));
    assert_eq!(f.counts().encrypted, 1);
}

#[test]
fn cellular_grant_refused_counted() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    // 880 MHz is inside the 869-894 MHz cellular block.
    f.grant(100, 1001, 0, 880_000_000, 9, 0, false);
    assert!(f.take_tune().is_none());
    assert_eq!(f.counts().refused, 1);
    assert_eq!(f.state(), 2); // still on control
    assert!(f.is_blocked(880_000_000));
    assert!(f.is_blocked(830_000_000)); // 824-849 block
    assert!(!f.is_blocked(853_000_000)); // between the blocks
}

#[test]
fn out_of_rx_range_refused() {
    let mut f = Follow::new();
    assert!(f.add_rx_range(144_000_000, 148_000_000));
    assert!(f.add_rx_range(430_000_000, 450_000_000));
    // a 453 MHz control channel is out of range now
    assert!(!f.add_control(CC));
    assert!(f.add_control(145_500_000));
    assert!(f.add_talkgroup(1001, 0, false));
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.grant(100, 1001, 0, 460_000_000, 5, 0, false); // out of rx range
    assert!(f.take_tune().is_none());
    assert_eq!(f.counts().refused, 1);
    assert!(drain(&mut f)
        .iter()
        .any(|e| matches!(e, Event::OutOfRange { tg: 1001, .. })));
}

#[test]
fn no_plan_grant_counted() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.grant(100, 1001, 0, 0, 1234, 0, false); // freq 0 = plan could not place channel 1234
    assert!(f.take_tune().is_none());
    assert_eq!(f.counts().no_plan, 1);
    assert!(drain(&mut f).iter().any(|e| matches!(
        e,
        Event::NoPlan {
            tg: 1001,
            channel: 1234
        }
    )));
}

#[test]
fn recent_call_not_refollowed_at_once() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.grant(100, 1001, 0, VF1, 5, 0, false);
    f.take_tune();
    f.voice(110);
    f.voice_end(120);
    f.poll(120 + f.times().hang_ms);
    f.take_tune();
    // a new grant for the same tg+freq right away is ignored (recent)
    let t0 = 120 + f.times().hang_ms + 1;
    f.cc_activity(t0);
    f.grant(t0, 1001, 0, VF1, 5, 0, false);
    assert!(f.take_tune().is_none());
    // after recent_ms it is followed again
    let t1 = t0 + f.times().recent_ms;
    f.cc_activity(t1);
    f.grant(t1, 1001, 0, VF1, 5, 0, false);
    assert!(f.take_tune().is_some_and(|t| t.freq_hz == VF1));
}

#[test]
fn control_lost_hunts_next() {
    let mut f = Follow::new();
    assert!(f.add_control(CC));
    assert!(f.add_control(VF1)); // a second control candidate
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    assert_eq!(f.control_freq(), CC);
    // quiet for cc_lost_ms -> ControlLost and hunt the next
    f.poll(10 + f.times().cc_lost_ms);
    assert_eq!(f.state(), 1);
    assert!(f.take_tune().is_some_and(|t| t.freq_hz == VF1));
    let mut lost = false;
    while let Some(e) = f.next_event() {
        if matches!(e, Event::ControlLost) {
            lost = true;
        }
    }
    assert!(lost);
}

#[test]
fn hunt_dwell_moves_on() {
    let mut f = Follow::new();
    assert!(f.add_control(CC));
    assert!(f.add_control(VF1));
    f.start(0);
    assert_eq!(f.take_tune().map(|t| t.freq_hz), Some(CC));
    f.poll(f.times().hunt_dwell_ms);
    assert_eq!(f.take_tune().map(|t| t.freq_hz), Some(VF1));
}

#[test]
fn dmr_slot_carried_through() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.grant(100, 1001, 0, VF1, 5, 2, false); // timeslot 2
    let t = f.take_tune().expect("voice tune");
    assert_eq!(t.slot, 2);
    assert_eq!(f.call().map(|c| c.3), Some(2));
}

#[test]
fn times_refused_not_clamped() {
    let mut f = Follow::new();
    let base = Times::default();
    // too small
    assert!(!f.set_times(Times {
        hang_ms: TIME_MIN_MS - 1,
        ..base
    }));
    // too big
    assert!(!f.set_times(Times {
        cc_lost_ms: TIME_LIMITS.cc_lost_ms + 1,
        ..base
    }));
    // unchanged after refusals
    assert_eq!(f.times(), base);
    // a good set
    let good = Times {
        hang_ms: 2500,
        voice_timeout_ms: 1800,
        cc_lost_ms: 4000,
        hunt_dwell_ms: 1200,
        recent_ms: 5000,
    };
    assert!(f.set_times(good));
    assert_eq!(f.times(), good);
}

#[test]
fn stop_blocks_grants_and_tunes() {
    let mut f = setup();
    f.start(0);
    f.take_tune();
    f.cc_activity(10);
    f.stop();
    assert_eq!(f.state(), 0);
    f.grant(20, 1001, 0, VF1, 5, 0, false);
    assert!(f.take_tune().is_none());
}

#[test]
fn full_lists_refuse() {
    let mut f = Follow::new();
    for i in 0..trunkfollow::MAX_CC {
        assert!(f.add_control(144_000_000 + (i as u32) * 25_000));
    }
    assert!(!f.add_control(145_000_000)); // full
    for i in 0..trunkfollow::MAX_TG {
        assert!(f.add_talkgroup(i as u32 + 1, 0, false));
    }
    assert!(!f.add_talkgroup(99_999, 0, false)); // full
}

#[test]
fn start_with_no_control_is_idle() {
    let mut f = Follow::new();
    f.start(0);
    assert_eq!(f.state(), 0);
    assert!(f.take_tune().is_none());
}
