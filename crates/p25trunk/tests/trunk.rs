//! The trunk follower against scripted control channel sequences. Every
//! frequency, NAC, system and talkgroup here is made up.
mod common;
use common::*;
use p25trunk::demod::{duid, Frame};
use p25trunk::trunk::{Event, Times, Trunk, Tune, TuneKind};
use p25trunk::tsbk::Channel;

const CC1: u32 = 851_012_500;
const CC2: u32 = 851_512_500;
const BASE: u32 = 851_006_250;
const NAC: u16 = 0x2A5;

fn tsbk(h: [u8; 10]) -> Frame {
    let mut h = h;
    h[0] |= 0x80;
    Frame::Tsbk {
        bytes: tsbk_bytes(h),
        ok: true,
        corrected: 0,
    }
}

fn nid(d: u8) -> Frame {
    Frame::Nid {
        nac: NAC,
        duid: d,
        corrected: 0,
        inverted: false,
    }
}

/// A control frame: NID then the blocks.
fn cc(t: &mut Trunk, now: u32, blocks: &[[u8; 10]]) {
    t.on_frame(nid(duid::TSDU), now);
    for b in blocks {
        t.on_frame(tsbk(*b), now);
    }
}

fn events(t: &mut Trunk) -> Vec<Event> {
    std::iter::from_fn(|| t.next_event()).collect()
}

fn setup() -> (Trunk, u32) {
    let mut t = Trunk::new();
    assert!(t.add_control(CC1));
    assert!(t.add_control(CC2));
    t.add_talkgroup(100, 5, false);
    t.add_talkgroup(200, 9, false);
    t.add_talkgroup(300, 1, true); // locked out
    let now = 1000;
    t.start(now);
    assert_eq!(
        t.take_tune(),
        Some(Tune {
            freq_hz: CC1,
            kind: TuneKind::Control,
            tg: 0,
            src: 0
        })
    );
    cc(
        &mut t,
        now + 50,
        &[
            iden_vu(1, BASE, 12_500, false),
            net_status(0xBEE00, 0x2C1, 0x1001),
        ],
    );
    assert_eq!(t.state(), 2);
    assert_eq!(t.take_tune(), None);
    (t, now + 50)
}

fn voice_freq(n: u16) -> u32 {
    BASE + n as u32 * 12_500
}

#[test]
fn hunt_lock_and_site() {
    let mut t = Trunk::new();
    t.add_control(CC1);
    t.add_control(CC2);
    t.start(0);
    assert_eq!(t.take_tune().map(|x| x.freq_hz), Some(CC1));
    t.poll(1499);
    assert_eq!(t.take_tune(), None);
    t.poll(1500);
    assert_eq!(t.take_tune().map(|x| x.freq_hz), Some(CC2));
    t.poll(3000);
    assert_eq!(
        t.take_tune().map(|x| x.freq_hz),
        Some(CC1),
        "wraps round the list"
    );
    cc(
        &mut t,
        3100,
        &[
            rfss_status(0x2C1, 4, 7, 0x1001),
            net_status(0xBEE00, 0x2C1, 0x1001),
        ],
    );
    let ev = events(&mut t);
    assert!(matches!(
        ev[0],
        Event::ControlFound {
            freq_hz: CC1,
            nac: NAC
        }
    ));
    assert!(ev.contains(&Event::Site {
        wacn: 0xBEE00,
        sysid: 0x2C1,
        rfss: 4,
        site: 7
    }));
    assert_eq!(t.site().nac, NAC);
    // the same identity again is not news
    cc(
        &mut t,
        3200,
        &[
            rfss_status(0x2C1, 4, 7, 0x1001),
            net_status(0xBEE00, 0x2C1, 0x1001),
        ],
    );
    assert!(events(&mut t).is_empty());
    // lost after 3 s without a good block
    t.poll(6199);
    assert_eq!(t.take_tune(), None);
    t.poll(6200);
    assert_eq!(t.take_tune().map(|x| x.freq_hz), Some(CC2));
    assert_eq!(events(&mut t), vec![Event::ControlLost]);
    assert_eq!(t.state(), 1);
}

#[test]
fn follow_a_call_and_return() {
    let (mut t, now) = setup();
    events(&mut t);
    cc(&mut t, now + 10, &[grant(0, 0x1000 | 40, 100, 0x123456)]);
    let tune = t.take_tune().unwrap();
    assert_eq!(
        tune,
        Tune {
            freq_hz: voice_freq(40),
            kind: TuneKind::Voice,
            tg: 100,
            src: 0x123456
        }
    );
    assert_eq!(t.state(), 3);
    assert_eq!(t.call(), Some((100, 0x123456, voice_freq(40))));
    t.on_frame(nid(duid::HDU), now + 100);
    for k in 0..20 {
        t.on_frame(
            nid(if k % 2 == 0 { duid::LDU1 } else { duid::LDU2 }),
            now + 200 + k * 180,
        );
        t.on_voice_algid(0x80, 0, now + 200 + k * 180);
        t.poll(now + 200 + k * 180);
    }
    assert_eq!(t.take_tune(), None);
    let end = now + 4000;
    t.on_frame(nid(duid::TDU), end);
    assert_eq!(t.state(), 4, "hang");
    t.poll(end + 1999);
    assert_eq!(t.take_tune(), None);
    t.poll(end + 2000);
    assert_eq!(
        t.take_tune().map(|x| (x.freq_hz, x.kind)),
        Some((CC1, TuneKind::Control))
    );
    let ev = events(&mut t);
    assert!(ev.contains(&Event::CallStart {
        tg: 100,
        freq_hz: voice_freq(40)
    }));
    assert!(ev.contains(&Event::CallEnd {
        tg: 100,
        clean: true
    }));
    assert_eq!(t.counts().calls, 1);
    // grant updates for the call just left do not pull us back...
    cc(
        &mut t,
        end + 2100,
        &[grant_update(0x1000 | 40, 100, 0x1000 | 41, 300)],
    );
    assert_eq!(t.take_tune(), None);
    // ...until the window has passed
    cc(
        &mut t,
        end + 2000 + 3001,
        &[grant_update(0x1000 | 40, 100, 0, 0)],
    );
    assert_eq!(t.take_tune().map(|x| x.freq_hz), Some(voice_freq(40)));
}

#[test]
fn hang_time_resumes() {
    let (mut t, now) = setup();
    cc(&mut t, now, &[grant(0, 0x1000 | 2, 100, 7)]);
    t.take_tune();
    t.on_frame(nid(duid::LDU1), now + 100);
    t.on_frame(nid(duid::TDULC), now + 300);
    t.poll(now + 1500);
    t.on_frame(nid(duid::LDU1), now + 1600); // the other side answers
    assert_eq!(t.state(), 3);
    t.poll(now + 2500);
    assert_eq!(t.take_tune(), None);
    // voice stops with no terminator: timeout
    t.poll(now + 1600 + 1500);
    assert_eq!(t.take_tune().map(|x| x.kind), Some(TuneKind::Control));
    assert!(events(&mut t).contains(&Event::CallEnd {
        tg: 100,
        clean: false
    }));
}

#[test]
fn no_voice_after_tuning_times_out() {
    let (mut t, now) = setup();
    cc(&mut t, now, &[grant(0, 0x1000 | 2, 200, 7)]);
    t.take_tune();
    t.poll(now + 1499);
    assert_eq!(t.take_tune(), None);
    t.poll(now + 1500);
    assert_eq!(t.take_tune().map(|x| x.freq_hz), Some(CC1));
    assert_eq!(t.counts().calls, 0);
}

#[test]
fn unlisted_and_locked_out() {
    let (mut t, now) = setup();
    events(&mut t);
    cc(&mut t, now, &[grant(0, 0x1000 | 3, 555, 9)]);
    assert_eq!(t.take_tune(), None, "not in the list");
    let ev = events(&mut t);
    assert!(
        matches!(ev[..], [Event::Grant { tg: 555, src: 9, freq_hz, .. }] if freq_hz == voice_freq(3))
    );
    cc(&mut t, now + 10, &[grant(0, 0x1000 | 4, 300, 9)]);
    assert_eq!(t.take_tune(), None, "locked out");
    t.set_follow_unlisted(true);
    cc(&mut t, now + 20, &[grant(0, 0x1000 | 4, 300, 9)]);
    assert_eq!(t.take_tune(), None, "locked out even when following all");
    cc(&mut t, now + 30, &[grant(0, 0x1000 | 3, 555, 9)]);
    assert_eq!(t.take_tune().map(|x| x.tg), Some(555));
}

#[test]
fn priority_between_two_grants() {
    let (mut t, now) = setup();
    cc(
        &mut t,
        now,
        &[grant_update(0x1000 | 10, 100, 0x1000 | 11, 200)],
    );
    assert_eq!(
        t.take_tune().map(|x| (x.tg, x.freq_hz)),
        Some((200, voice_freq(11)))
    );
    let (mut t, now) = setup();
    cc(
        &mut t,
        now,
        &[grant_update(0x1000 | 11, 200, 0x1000 | 10, 100)],
    );
    assert_eq!(
        t.take_tune().map(|x| x.tg),
        Some(200),
        "order does not matter"
    );
}

#[test]
fn encrypted_by_grant_is_skipped() {
    let (mut t, now) = setup();
    events(&mut t);
    cc(&mut t, now, &[grant(0x40, 0x1000 | 5, 100, 1)]);
    assert_eq!(t.take_tune(), None);
    let ev = events(&mut t);
    assert!(ev.contains(&Event::Encrypted {
        tg: 100,
        algid: 0,
        kid: 0
    }));
    assert_eq!(t.counts().encrypted, 1);
    // repeated grant: counted once
    cc(&mut t, now + 100, &[grant(0x40, 0x1000 | 5, 100, 1)]);
    assert_eq!(t.counts().encrypted, 1);
    // grant updates carry no service options: still skipped
    cc(&mut t, now + 200, &[grant_update(0x1000 | 5, 100, 0, 0)]);
    assert_eq!(t.take_tune(), None);
}

#[test]
fn encrypted_by_voice_algid_leaves_and_stays_away() {
    let (mut t, now) = setup();
    cc(&mut t, now, &[grant(0, 0x1000 | 6, 100, 1)]);
    t.take_tune();
    t.on_frame(nid(duid::HDU), now + 50);
    t.on_voice_algid(0x84, 0x1234, now + 60);
    assert_eq!(t.take_tune().map(|x| x.freq_hz), Some(CC1));
    let ev = events(&mut t);
    assert!(ev.contains(&Event::Encrypted {
        tg: 100,
        algid: 0x84,
        kid: 0x1234
    }));
    assert!(!ev.iter().any(|e| matches!(e, Event::CallEnd { .. })));
    // neither a grant update nor a repeated grant brings us back while it lasts
    cc(&mut t, now + 200, &[grant_update(0x1000 | 6, 100, 0, 0)]);
    cc(&mut t, now + 300, &[grant(0, 0x1000 | 6, 100, 1)]);
    assert_eq!(t.take_tune(), None);
    // a clear call on another group still works
    cc(&mut t, now + 400, &[grant(0, 0x1000 | 7, 200, 2)]);
    assert_eq!(t.take_tune().map(|x| x.tg), Some(200));
}

#[test]
fn channel_before_its_identifier_and_phase2() {
    let mut t = Trunk::new();
    t.add_control(CC1);
    t.add_talkgroup(100, 1, false);
    t.start(0);
    t.take_tune();
    cc(&mut t, 10, &[grant(0, 0x2000 | 5, 100, 1)]);
    assert_eq!(t.take_tune(), None);
    assert!(events(&mut t).contains(&Event::NoFrequency {
        tg: 100,
        channel: Channel(0x2005)
    }));
    cc(&mut t, 20, &[iden_up(2, 851_000_000, 25_000)]);
    let i = t.iden(2).unwrap();
    assert_eq!(
        (i.base_hz, i.spacing_hz, i.tx_offset_hz),
        (851_000_000, 25_000, 45_000_000)
    );
    cc(&mut t, 30, &[grant_update(0x2000 | 5, 100, 0, 0)]);
    assert_eq!(t.take_tune().map(|x| x.freq_hz), Some(851_125_000));
    // a TDMA identifier
    let mut t = Trunk::new();
    t.add_control(CC1);
    t.add_talkgroup(100, 1, false);
    t.start(0);
    t.take_tune();
    cc(
        &mut t,
        10,
        &[iden_vu(3, BASE, 12_500, true), grant(0, 0x3000 | 5, 100, 1)],
    );
    assert_eq!(t.take_tune(), None);
    assert!(events(&mut t).contains(&Event::Phase2 { tg: 100 }));
}

#[test]
fn blocked_frequencies_never_tuned() {
    let mut t = Trunk::new();
    assert!(!t.add_control(870_000_000), "cellular downlink");
    assert!(!t.add_control(830_000_000), "cellular uplink");
    assert!(t.add_control(CC1));
    t.add_talkgroup(100, 1, false);
    t.start(0);
    t.take_tune();
    // channel 0 of this identifier lands at 869.5 MHz
    cc(
        &mut t,
        10,
        &[
            iden_vu(4, 869_500_000, 12_500, false),
            grant(0, 0x4000, 100, 1),
        ],
    );
    assert_eq!(t.take_tune(), None);
    assert!(events(&mut t).contains(&Event::Blocked {
        tg: 100,
        freq_hz: 869_500_000
    }));
    assert!(t.is_blocked(869_000_000) && t.is_blocked(894_000_000) && !t.is_blocked(868_999_999));
    assert!(t.is_blocked(824_000_000) && t.is_blocked(849_000_000) && !t.is_blocked(849_000_001));
}

#[test]
fn wrong_nac_and_bad_crc_are_ignored() {
    let mut t = Trunk::new();
    t.add_control(CC1);
    t.add_talkgroup(100, 1, false);
    t.set_nac(0x111);
    t.start(0);
    t.take_tune();
    // a neighbour's control channel on the same frequency
    t.on_frame(
        Frame::Nid {
            nac: 0x222,
            duid: duid::TSDU,
            corrected: 0,
            inverted: false,
        },
        10,
    );
    t.on_frame(tsbk(iden_vu(1, BASE, 12_500, false)), 10);
    assert_eq!(t.state(), 1, "not locked by another system");
    assert!(t.iden(1).is_none());
    assert_eq!(t.counts().nac_wrong, 1);
    // a block that failed its CRC changes nothing
    let mut b = tsbk_bytes(iden_vu(1, BASE, 12_500, false));
    b[11] ^= 1;
    t.on_frame(
        Frame::Nid {
            nac: 0x111,
            duid: duid::TSDU,
            corrected: 0,
            inverted: false,
        },
        20,
    );
    t.on_frame(
        Frame::Tsbk {
            bytes: b,
            ok: false,
            corrected: 0,
        },
        20,
    );
    assert!(t.iden(1).is_none());
    assert_eq!(t.counts().tsbk_bad, 1);
}

#[test]
fn unknown_blocks_raw_and_rate_limited() {
    let (mut t, now) = setup();
    events(&mut t);
    let vendor = [
        0x80, 0x90, // opcode 0 (last block), manufacturer 0x90
        1, 2, 3, 4, 5, 6, 7, 8,
    ];
    let other = [0x2Fu8 | 0x80, 0x00, 1, 2, 3, 4, 5, 6, 7, 8];
    let protected = [0x40 | 0x80, 0x00, 1, 2, 3, 4, 5, 6, 7, 8];
    for k in 0..5 {
        cc(&mut t, now + k * 100, &[vendor, other, protected]);
    }
    let ev = events(&mut t);
    assert_eq!(ev.len(), 3, "{ev:?}");
    assert_eq!(
        ev[0],
        Event::Unknown {
            bytes: tsbk_bytes(vendor)
        }
    );
    // a vendor grant (opcode 0, other MFID) is not taken for a standard one
    assert_eq!(t.take_tune(), None);
    cc(&mut t, now + 10_500, &[vendor]);
    assert_eq!(events(&mut t).len(), 1);
}

#[test]
fn clock_wraps() {
    let mut t = Trunk::new();
    t.add_control(CC1);
    t.add_talkgroup(100, 1, false);
    let start = u32::MAX - 500;
    t.start(start);
    t.take_tune();
    cc(
        &mut t,
        start,
        &[iden_vu(1, BASE, 12_500, false), grant(0, 0x1001, 100, 1)],
    );
    assert_eq!(t.take_tune().map(|x| x.kind), Some(TuneKind::Voice));
    t.poll(start.wrapping_add(1000));
    assert_eq!(t.take_tune(), None);
    t.poll(start.wrapping_add(1500));
    assert_eq!(t.take_tune().map(|x| x.kind), Some(TuneKind::Control));
}

#[test]
fn settings_limits() {
    let mut t = Trunk::new();
    for i in 0..8 {
        assert!(t.add_control(450_000_000 + i * 25_000));
    }
    assert!(!t.add_control(460_000_000), "list full");
    for g in 0..64 {
        assert!(t.add_talkgroup(g + 1, 0, false));
    }
    assert!(!t.add_talkgroup(999, 0, false));
    assert!(t.add_talkgroup(5, 3, true), "changing one already there");
    t.set_times(Times {
        hang_ms: 1,
        ..Times::default()
    });
    assert!(t.add_blocked(460_000_000, 459_000_000));
    assert!(t.is_blocked(459_500_000) && t.is_blocked(870_000_000));
    assert!(t.add_blocked(1, 2));
    assert!(!t.add_blocked(3, 4), "full");
    assert!(!t.add_control(459_000_000));
    // the event queue keeps the newest 16
    let (mut t, now) = setup();
    events(&mut t);
    for g in 0..20u16 {
        cc(&mut t, now, &[grant(0, 0x1000 | (g + 100), 1000 + g, 1)]);
    }
    let ev = events(&mut t);
    assert_eq!(ev.len(), 16);
    assert!(matches!(ev[15], Event::Grant { tg: 1019, .. }));
}

#[test]
fn stop_and_idle() {
    let mut t = Trunk::new();
    t.start(0);
    assert_eq!(t.take_tune(), None, "no control channels: idle");
    assert_eq!(t.state(), 0);
    t.add_control(CC1);
    t.start(0);
    assert!(t.take_tune().is_some());
    t.stop();
    t.poll(100_000);
    assert_eq!(t.take_tune(), None);
    assert_eq!(t.control_freq(), 0);
}

#[test]
fn rx_range_edges_and_combines_with_blocked() {
    let mut t = Trunk::new();
    // No range set: everything that is not blocked is in range.
    assert!(t.in_rx_range(0) && t.in_rx_range(999_999_999));
    assert!(t.add_rx_range(144_000_000, 148_000_000));
    assert!(t.add_rx_range(420_000_000, 450_000_000));
    // Edges, +-1 Hz.
    assert!(!t.in_rx_range(143_999_999));
    assert!(t.in_rx_range(144_000_000));
    assert!(t.in_rx_range(148_000_000));
    assert!(!t.in_rx_range(148_000_001));
    assert!(!t.in_rx_range(419_999_999));
    assert!(t.in_rx_range(420_000_000) && t.in_rx_range(450_000_000));
    assert!(!t.in_rx_range(450_000_001));
    // Between the two ranges: out.
    assert!(!t.in_rx_range(200_000_000));
    // An empty range (hi below lo) is refused.
    assert!(!t.add_rx_range(2, 1));
    // The list fills at MAX_RX (two already added).
    assert!(t.add_rx_range(1, 2));
    assert!(t.add_rx_range(3, 4));
    assert!(t.add_rx_range(5, 6));
    assert!(t.add_rx_range(7, 8));
    assert!(!t.add_rx_range(9, 10), "full at MAX_RX");

    // A frequency inside a receive range is still refused if it is blocked:
    // the cellular deny always wins.
    let mut t2 = Trunk::new();
    assert!(t2.add_rx_range(800_000_000, 900_000_000));
    assert!(
        !t2.is_tunable(870_000_000),
        "cellular, even inside rx range"
    );
    assert!(!t2.is_tunable(824_000_000) && !t2.is_tunable(849_000_000));
    assert!(t2.is_tunable(860_000_000), "in range, not cellular");
    assert!(!t2.is_tunable(700_000_000), "outside the rx range");
}

#[test]
fn control_outside_rx_range_refused() {
    let mut t = Trunk::new();
    t.add_rx_range(420_000_000, 450_000_000);
    // A 700/800 MHz control channel on a radio that cannot reach it.
    assert!(!t.add_control(851_012_500), "outside rx range");
    assert!(!t.add_control(770_000_000), "outside rx range");
    assert!(t.add_control(445_000_000), "inside rx range");
    // Clearing the ranges makes it unrestricted again (blocks still apply).
    t.clear_rx_ranges();
    assert!(t.add_control(851_012_500));
    assert!(!t.add_control(870_000_000), "cellular still blocked");
}

#[test]
fn grant_outside_rx_range_is_not_tuned() {
    // Control channel inside a UHF receive range; the granted voice channel
    // lands outside it, so it is reported and never tuned.
    let mut t = Trunk::new();
    assert!(t.add_rx_range(440_000_000, 450_000_000));
    assert!(t.add_control(445_000_000));
    t.add_talkgroup(100, 5, false);
    t.start(0);
    t.take_tune();
    cc(
        &mut t,
        10,
        &[
            // identifier 4, channel 0 -> 460 MHz, outside 440..450
            iden_vu(4, 460_000_000, 12_500, false),
            grant(0, 0x4000, 100, 1),
        ],
    );
    assert_eq!(t.take_tune(), None, "out-of-range grant not tuned");
    assert!(events(&mut t).contains(&Event::OutOfRange {
        tg: 100,
        freq_hz: 460_000_000,
    }));
    // A grant inside the range (a second identifier at 445 MHz) is followed.
    cc(
        &mut t,
        2000,
        &[
            iden_vu(5, 445_000_000, 12_500, false),
            grant(0, 0x5000, 100, 2), // identifier 5, channel 0 -> 445 MHz
        ],
    );
    assert_eq!(
        t.take_tune(),
        Some(Tune {
            freq_hz: 445_000_000,
            kind: TuneKind::Voice,
            tg: 100,
            src: 2,
        })
    );
}

#[test]
fn explicit_grant_update_follows_the_transmit_channel() {
    // An explicit grant update carries separate transmit and receive
    // channels; the follower tunes to the transmit channel (the site's
    // downlink, what a receiver hears), not the receive channel.
    let (mut t, now) = setup();
    cc(
        &mut t,
        now + 10,
        &[grant_update_explicit(0, 0x1000 | 40, 0x1000 | 60, 100)],
    );
    assert_eq!(
        t.take_tune(),
        Some(Tune {
            freq_hz: voice_freq(40),
            kind: TuneKind::Voice,
            tg: 100,
            src: 0,
        }),
        "tunes the transmit channel, not the receive channel"
    );
    let ev = events(&mut t);
    assert!(ev.contains(&Event::Grant {
        tg: 100,
        src: 0,
        channel: Channel(0x1000 | 40),
        freq_hz: voice_freq(40),
        svc: 0,
    }));
    // The call still ends and returns to the control channel as usual.
    t.on_frame(nid(duid::LDU1), now + 20);
    t.poll(now + 20 + 5000);
    assert_eq!(t.take_tune().map(|x| x.kind), Some(TuneKind::Control));
}

#[test]
fn explicit_update_locked_out_group_not_followed() {
    // An explicit update for a locked-out talkgroup is reported but never
    // tuned.
    let (mut t, now) = setup();
    cc(
        &mut t,
        now + 10,
        &[grant_update_explicit(0, 0x1000 | 40, 0x1000 | 60, 300)], // 300 is locked out
    );
    assert_eq!(t.take_tune(), None, "locked-out group not tuned");
    assert!(events(&mut t)
        .iter()
        .any(|e| matches!(e, Event::Grant { tg: 300, .. })));
}

#[test]
fn explicit_update_into_cellular_is_refused() {
    // A control channel whose explicit grant update points at a US cellular
    // frequency (47 CFR 15.121) is never tuned, even through the explicit
    // update path, and is reported as blocked.
    let mut t = Trunk::new();
    assert!(t.add_control(CC1));
    t.add_talkgroup(100, 5, false);
    t.start(0);
    t.take_tune();
    // Identifier 4, channel 0 -> 869.500 MHz (cellular downlink).
    cc(
        &mut t,
        10,
        &[
            iden_vu(4, 869_500_000, 12_500, false),
            grant_update_explicit(0, 0x4000, 0x4001, 100),
        ],
    );
    assert_eq!(t.take_tune(), None, "cellular never tuned");
    assert!(events(&mut t).contains(&Event::Blocked {
        tg: 100,
        freq_hz: 869_500_000,
    }));
}

#[test]
fn cellular_edges_refused_on_every_path() {
    // The two US cellular blocks (824..849 and 869..894 MHz) are refused as
    // control channels, as tunable frequencies, and the edges are inclusive.
    let mut t = Trunk::new();
    for &f in &[824_000_000, 849_000_000, 869_000_000, 894_000_000] {
        assert!(t.is_blocked(f), "{f} is inside a cellular block");
        assert!(!t.is_tunable(f), "{f} is never tunable");
        assert!(!t.add_control(f), "{f} refused as a control channel");
    }
    // Just outside each block is allowed.
    for &f in &[823_999_999, 849_000_001, 868_999_999, 894_000_001] {
        assert!(!t.is_blocked(f), "{f} is outside the cellular blocks");
    }
    // An operator block cannot remove the cellular deny.
    assert!(t.add_blocked(900_000_000, 901_000_000));
    assert!(t.is_blocked(869_500_000), "cellular deny still stands");
    assert!(t.is_blocked(900_500_000), "the added block applies too");
}
