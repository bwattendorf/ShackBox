#![allow(clippy::unwrap_used, clippy::expect_used, clippy::indexing_slicing)]
//! The IC-7110 client: what it may send, how it reads, and that it always
//! gives the radio back. Every frame is made up from Icom's public CI-V
//! guide; none was recorded from a radio.

use civ::guard;
use civ::ic7110::visit::{End, Got, Sub, Visit, TRIES};
use civ::ic7110::{check, frame, meter, read, set_hz, Band, No, Policy, Reply, ADDR, SETTINGS};
use civ::{Frame, Mode, CONTROLLER_ADDR as PC};

const NONE: Policy = Policy {
    tune: false,
    sub_visit: false,
    scope: false,
};
const ALL: Policy = Policy {
    tune: true,
    sub_visit: true,
    scope: true,
};

fn policies() -> impl Iterator<Item = Policy> {
    (0..8u8).map(|b| Policy {
        tune: b & 1 != 0,
        sub_visit: b & 2 != 0,
        scope: b & 4 != 0,
    })
}
fn from_radio(cmd: u8, p: &[u8]) -> Frame {
    Frame::new(PC, ADDR, cmd, p).unwrap()
}

#[test]
fn the_default_is_reading_only() {
    assert_eq!(Policy::default(), NONE);
}

/// Every command with every payload of 0, 1 and 2 bytes, and longer ones
/// around them: with nothing switched on, only the reads pass; and what a
/// policy adds is exactly tuning, the two band selections and the scope.
#[test]
fn everything_that_can_be_sent_is_known() {
    let mut reads = 0;
    let mut extra = std::collections::BTreeSet::new();
    let mut look = |cmd: u8, p: &[u8]| {
        if check(cmd, p, NONE).is_ok() {
            reads += 1;
            // nothing that is only read carries a value: at most a sub
            // command, or a setting's or an edge's number
            let numbered = (cmd == 0x1A && p[0] == 0x05 && p.len() == 3)
                || (cmd == 0x1E && p[0] == 0x01 && p.len() == 2);
            assert!(p.len() <= 1 || numbered, "{cmd:02x} {p:02x?}");
        } else if check(cmd, p, ALL).is_ok() {
            extra.insert((cmd, p.first().copied().unwrap_or(0)));
        }
        if check(cmd, p, ALL).is_ok() {
            assert!(guard::forbidden(cmd, p).is_none(), "{cmd:02x} {p:02x?}");
            assert_eq!(frame(cmd, p, ALL).unwrap().payload(), p);
        }
    };
    for cmd in 0..=255u8 {
        look(cmd, &[]);
        for a in 0..=255u8 {
            look(cmd, &[a]);
            for b in 0..=255u8 {
                look(cmd, &[a, b]);
                look(cmd, &[a, b, 0]);
                look(cmd, &[a, b, 1]);
            }
        }
    }
    // settings beyond the ones that end in 00 and 01
    for n in 0..=9999u16 {
        let [hi, lo] = civ::bcd::u16_to_bcd2(n).unwrap();
        assert_eq!(
            check(0x1A, &[0x05, hi, lo], ALL).is_ok(),
            SETTINGS.iter().any(|s| s.0 == n),
            "{n}"
        );
    }
    assert!(reads > 80, "{reads}");
    let want: Vec<(u8, u8)> = (0..=8u8)
        .chain([0x17])
        .map(|m| (0x06, m))
        .chain([
            (0x07, 0xD0),
            (0x07, 0xD1),
            (0x27, 0x10),
            (0x27, 0x11),
            (0x27, 0x12),
        ])
        .collect();
    assert_eq!(extra.into_iter().collect::<Vec<_>>(), want);
}

/// Everything the guide lists that keys the radio, lets something key it, or
/// changes what is stored: refused under every policy, by name.
#[test]
fn keying_and_writing_are_refused_whatever_is_switched_on() {
    let list: &[(u8, &[u8], &str)] = &[
        (0x1C, &[0x00, 0x01], "PTT on"),
        (0x1C, &[0x00, 0x00], "PTT off"),
        (0x1C, &[0x01, 0x02], "tuner tunes"),
        (0x1C, &[0x01, 0x01], "tuner on"),
        (0x1C, &[0x02, 0x01], "XFC"),
        (0x1C, &[0x04, 0x01], "CI-V output"),
        (0x17, b"CQ", "CW message"),
        (0x28, &[0x00, 0x01], "voice memory"),
        (0x22, &[0x00, 0x41], "DV data"),
        (0x22, &[0x02, 0x01], "DV data by itself"),
        (0x16, &[0x46, 0x01], "VOX"),
        (0x16, &[0x47, 0x02], "break-in"),
        (0x16, &[0x5C, 0x01], "GPS TX mode"),
        (0x16, &[0x5C], "GPS TX mode, bare"),
        (0x16, &[0x66, 0x00], "TX inhibit off"),
        (0x16, &[0x59, 0x01], "Dualwatch"),
        (0x1A, &[0x0A, 0x01], "share a picture"),
        (0x14, &[0x0A, 0x02, 0x55], "RF power"),
        (0x14, &[0x0B, 0x02, 0x55], "mic gain"),
        (0x18, &[0x00], "power off"),
        (0x18, &[0x01], "power on"),
        (0x08, &[], "memory mode"),
        (0x09, &[], "memory write"),
        (0x0A, &[], "memory to VFO"),
        (0x0B, &[], "memory clear"),
        (0x0D, &[0x00, 0x06, 0x00], "offset"),
        (0x0E, &[0x01], "scan"),
        (0x0F, &[0x01], "split on"),
        (0x07, &[0xB0], "swap Main and Sub"),
        (0x07, &[0xA0], "A = B"),
        (0x07, &[0xD2, 0x01], "select by D2"),
        (0x1E, &[0x03, 0x01], "user band edges"),
        (0x24, &[0x00, 0x00, 0x01], "24 00"),
        (0x23, &[0x00], "position"),
        (0x27, &[0x1E, 0x01, 0x01], "scope edges"),
        (0x25, &[0x01, 0, 0, 0x07, 0x14, 0], "the other VFO"),
        (0x26, &[0x00, 0x01, 0x01, 0x01], "mode of a VFO"),
        (0x1A, &[0x00, 0x00, 0x01, 0xFF], "memory blank"),
    ];
    for p in policies() {
        for (cmd, data, what) in list {
            let got = check(*cmd, data, p);
            assert!(
                matches!(got, Err(No::NotListed | No::Guard)),
                "{what}: {got:?}"
            );
            assert!(frame(*cmd, data, p).is_err(), "{what}");
        }
        for sub in 0xD0..=0xEFu8 {
            assert_eq!(check(0x1A, &[sub], p), Err(No::Guard));
        }
        for (n, what) in SETTINGS {
            let [hi, lo] = civ::bcd::u16_to_bcd2(*n).unwrap();
            for v in [0x00, 0x01] {
                assert_eq!(check(0x1A, &[0x05, hi, lo, v], p), Err(No::Guard), "{what}");
            }
        }
    }
}

#[test]
fn each_switch_opens_its_own_door_only() {
    let hz = [0x00, 0x40, 0x07, 0x14, 0x00];
    for p in policies() {
        let want = |on: bool, no: No| if on { Ok(()) } else { Err(no) };
        assert_eq!(check(0x05, &hz, p), want(p.tune, No::Tune));
        assert_eq!(check(0x06, &[0x01, 0x02], p), want(p.tune, No::Tune));
        assert_eq!(check(0x07, &[0xD1], p), want(p.sub_visit, No::SubVisit));
        assert_eq!(check(0x07, &[0xD0], p), want(p.sub_visit, No::SubVisit));
        assert_eq!(check(0x27, &[0x11, 0x01], p), want(p.scope, No::Scope));
    }
}

#[test]
fn tuning_makes_the_guides_bytes_and_no_nonsense() {
    let f = set_hz(14_074_000, ALL).unwrap();
    let mut out = [0u8; 16];
    let n = f.encode(&mut out).unwrap();
    assert_eq!(
        out[..n],
        [0xFE, 0xFE, 0xBA, 0xE0, 0x05, 0x00, 0x40, 0x07, 0x14, 0x00, 0xFD]
    );
    assert_eq!(set_hz(14_074_000, NONE), Err(No::Tune));
    for bad in [
        0,
        29_999,
        200_000_000,
        399_999_999,
        470_000_001,
        9_999_999_999,
    ] {
        assert_eq!(set_hz(bad, ALL), Err(No::NotListed), "{bad}");
    }
    assert_eq!(set_hz(10_000_000_000, ALL), Err(No::Malformed));
    assert_eq!(
        check(0x05, &[0x00, 0x4A, 0x07, 0x14, 0x00], ALL),
        Err(No::NotListed)
    );
    assert_eq!(
        check(0x05, &[0x00, 0x40, 0x07, 0x14], ALL),
        Err(No::NotListed)
    );
    assert_eq!(
        check(0x06, &[0x09], ALL),
        Err(No::NotListed),
        "no such mode"
    );
    assert_eq!(
        check(0x06, &[0x01, 0x04], ALL),
        Err(No::NotListed),
        "no such filter"
    );
    assert_eq!(check(0x05, &[0xFD, 0, 0, 0, 0], ALL), Err(No::Malformed));
}

#[test]
fn reads_the_guides_answers() {
    let r = |c, p: &[u8]| read(&from_radio(c, p));
    let hz = [0x00, 0x40, 0x07, 0x14, 0x00];
    assert_eq!(r(0xFB, &[]), Some(Reply::Ok));
    assert_eq!(r(0xFA, &[]), Some(Reply::Ng));
    assert_eq!(
        r(0x03, &hz),
        Some(Reply::Hz {
            hz: 14_074_000,
            pushed: false
        })
    );
    assert_eq!(
        r(0x00, &hz),
        Some(Reply::Hz {
            hz: 14_074_000,
            pushed: true
        })
    );
    assert_eq!(
        r(0x04, &[0x01, 0x02]),
        Some(Reply::Mode {
            mode: Mode::Usb,
            filter: Some(2),
            pushed: false
        })
    );
    assert_eq!(
        r(0x01, &[0x17]),
        Some(Reply::Mode {
            mode: Mode::Dv,
            filter: None,
            pushed: true
        })
    );
    assert_eq!(r(0x07, &[0xD2, 0x01]), Some(Reply::Selected(Band::Sub)));
    assert_eq!(
        r(0x15, &[0x02, 0x01, 0x20]),
        Some(Reply::Meter { which: 2, raw: 120 })
    );
    assert_eq!(r(0x16, &[0x59, 0x01]), Some(Reply::Dualwatch(true)));
    assert_eq!(r(0x1C, &[0x00, 0x01]), Some(Reply::Transmitting(true)));
    assert_eq!(r(0x24, &[0x01, 0x01]), Some(Reply::Transmitting(true)));
    assert_eq!(r(0x19, &[0x00, 0xBA]), Some(Reply::Id(ADDR)));
    let mut v = vec![0x01];
    v.extend(hz);
    assert_eq!(
        r(0x25, &v),
        Some(Reply::VfoHz {
            unselected: true,
            hz: 14_074_000
        })
    );
    assert_eq!(r(0x14, &[0x01, 0x00, 0x50]), Some(Reply::Other));
    // values the guide does not have are not guessed at
    for (c, p) in [
        (0x03, &[0x00, 0x4A, 0x07, 0x14, 0x00][..]),
        (0x03, &[0x00]),
        (0x04, &[0x09, 0x01]),
        (0x04, &[0x01, 0x04]),
        (0x07, &[0xD2, 0x02]),
        (0x15, &[0x02, 0x02, 0x56]),
        (0x1C, &[0x00, 0x02]),
        (0x15, &[0x01, 0x02]),
    ] {
        assert_eq!(r(c, p), None, "{c:02x} {p:02x?}");
    }
}

#[test]
fn listens_only_to_this_radio() {
    let f = |to, from| read(&Frame::new(to, from, 0x1C, &[0x00, 0x01]).unwrap());
    assert!(f(PC, ADDR).is_some());
    assert!(f(0x00, ADDR).is_some(), "broadcast");
    assert_eq!(f(ADDR, PC), None, "our own echo");
    assert_eq!(f(PC, civ::IC705_ADDR), None, "another radio");
    assert_eq!(f(0xE1, ADDR), None, "for another program");
    // OK sent to everyone answers nobody
    assert_eq!(read(&Frame::new(0x00, ADDR, 0xFB, &[]).unwrap()), None);
}

#[test]
fn meters_meet_icoms_points() {
    assert_eq!(
        (
            meter::s(0).units,
            meter::s(120).units,
            meter::s(120).over_db
        ),
        (0, 9, 0)
    );
    assert_eq!((meter::s(241).units, meter::s(241).over_db), (9, 60));
    assert_eq!(meter::s(255).over_db, 60);
    assert_eq!(
        [0, 143, 213, 255].map(meter::power_percent),
        [0, 50, 100, 100]
    );
    assert_eq!(
        [0, 48, 80, 120, 121].map(meter::swr_x100),
        [Some(100), Some(150), Some(200), Some(300), None]
    );
    assert_eq!(
        [12, 13, 241].map(meter::volts_x10),
        [None, Some(100), Some(160)]
    );
    let mut last = (0, 0, 0, 0, 0);
    for raw in 0..=255u16 {
        let s = meter::s(raw);
        let now = (
            s.units,
            s.over_db,
            meter::power_percent(raw),
            meter::swr_x100(raw).unwrap_or(u16::MAX),
            meter::volts_x10(raw).unwrap_or(0),
        );
        assert!(
            now.0 >= last.0
                && now.1 >= last.1
                && now.2 >= last.2
                && now.3 >= last.3
                && now.4 >= last.4,
            "falls at {raw}"
        );
        last = now;
    }
}

// ---- the Sub visit, against a small made-up radio

#[derive(Clone)]
struct Fake {
    sel: u8,
    dual: bool,
    tx: bool,
    log: Vec<(u8, Vec<u8>)>,
}

impl Fake {
    fn new() -> Self {
        Fake {
            sel: 0,
            dual: true,
            tx: false,
            log: vec![],
        }
    }
    fn answer(&mut self, f: &Frame) -> Frame {
        assert_eq!((f.to, f.from), (ADDR, PC));
        self.log.push((f.cmd, f.payload().to_vec()));
        let hz = if self.sel == 0 {
            14_074_000
        } else {
            144_390_000
        };
        match (f.cmd, f.payload()) {
            (0x1C, [0]) => from_radio(0x1C, &[0, self.tx as u8]),
            (0x16, [0x59]) => from_radio(0x16, &[0x59, self.dual as u8]),
            (0x07, [0xD2]) => from_radio(0x07, &[0xD2, self.sel]),
            (0x07, [0xD0]) => {
                self.sel = 0;
                from_radio(0xFB, &[])
            }
            (0x07, [0xD1]) => {
                self.sel = 1;
                from_radio(0xFB, &[])
            }
            (0x03, []) => from_radio(0x03, &civ::bcd::freq_to_bcd(hz).unwrap()),
            (0x04, []) => from_radio(0x04, &[if self.sel == 0 { 0x01 } else { 0x05 }, 0x01]),
            (0x15, [0x02]) => from_radio(0x15, &[0x02, 0x00, 0x30 + self.sel]),
            (0x15, [0x01]) => from_radio(0x15, &[0x01, self.sel]),
            other => panic!("not expected: {other:02x?}"),
        }
    }
    fn sent(&self, cmd: u8, p: &[u8]) -> usize {
        self.log.iter().filter(|(c, d)| *c == cmd && d == p).count()
    }
}

const VISIT: Policy = Policy {
    sub_visit: true,
    ..NONE
};
const SUB: Sub = Sub {
    hz: Some(144_390_000),
    mode: Some(Mode::Fm),
    s_raw: Some(31),
    squelch_open: Some(true),
};

fn run(v: &mut Visit, r: &mut Fake) -> End {
    for _ in 0..100 {
        let Some(f) = v.next() else { break };
        let a = r.answer(&f);
        v.on(Got::Frame(&f)); // the echo first, as on a real CI-V line
        v.on(Got::Frame(&a));
    }
    v.end().expect("it ends")
}

#[test]
fn a_visit_reads_sub_and_goes_back() {
    let (mut v, mut r) = (Visit::new(VISIT), Fake::new());
    assert_eq!(run(&mut v, &mut r), End::Done(SUB));
    assert_eq!(r.sel, 0);
    assert_eq!((r.sent(7, &[0xD1]), r.sent(7, &[0xD0])), (1, 1));
}

#[test]
fn a_visit_is_not_made_when_it_should_not_be() {
    let mut r = Fake::new();
    assert_eq!(run(&mut Visit::new(ALL), &mut r.clone()), End::Done(SUB));
    assert_eq!(run(&mut Visit::new(NONE), &mut r), End::NotAllowed);
    assert!(r.log.is_empty());
    for (tx, dual, want) in [
        (true, true, End::Transmitting),
        (true, false, End::Transmitting),
        (false, false, End::DualwatchOff),
    ] {
        let mut r = Fake {
            tx,
            dual,
            ..Fake::new()
        };
        assert_eq!(run(&mut Visit::new(VISIT), &mut r), want);
        assert_eq!(
            r.sent(7, &[0xD1]) + r.sent(7, &[0xD0]),
            0,
            "selection touched"
        );
    }
}

#[test]
fn an_operator_on_sub_stays_on_sub() {
    let mut r = Fake {
        sel: 1,
        ..Fake::new()
    };
    assert_eq!(run(&mut Visit::new(VISIT), &mut r), End::Done(SUB));
    assert_eq!(r.sel, 1);
    assert_eq!(r.sent(7, &[0xD1]) + r.sent(7, &[0xD0]), 0);
}

#[derive(Clone, Copy, Debug)]
enum Bad {
    /// The radio did it but the answer was lost.
    AnswerLost,
    /// It never heard us.
    NotHeard,
    Ng,
}

/// Whatever goes wrong at whichever step, once or twice, the visit ends, and
/// says Done only with the radio back on Main.
#[test]
fn it_goes_back_whatever_goes_wrong() {
    let mut runs = 0;
    for a in 0..14usize {
        for b in a..14 {
            for bad in [Bad::AnswerLost, Bad::NotHeard, Bad::Ng] {
                let (mut v, mut r) = (Visit::new(VISIT), Fake::new());
                let mut i = 0;
                while let Some(f) = v.next() {
                    if i == a || i == b {
                        match bad {
                            Bad::AnswerLost => {
                                r.answer(&f);
                                v.on(Got::Timeout);
                            }
                            Bad::NotHeard => v.on(Got::Timeout),
                            Bad::Ng => v.on(Got::Frame(&from_radio(0xFA, &[]))),
                        }
                    } else {
                        let x = r.answer(&f);
                        v.on(Got::Frame(&x));
                    }
                    i += 1;
                    assert!(i < 60, "never ends: {a} {b} {bad:?}");
                }
                assert_eq!(r.sel, 0, "left on Sub: {a} {b} {bad:?}");
                match v.end().unwrap() {
                    // a value that is there is Sub's, never Main's
                    End::Done(s) => {
                        assert!(s.hz.is_none() || s.hz == SUB.hz, "{a} {b} {bad:?}");
                        assert!(s.mode.is_none() || s.mode == SUB.mode);
                        assert!(s.s_raw.is_none() || s.s_raw == SUB.s_raw);
                    }
                    End::NoAnswer => assert_eq!(r.sent(7, &[0xD1]), 0),
                    e => panic!("{a} {b} {bad:?}: {e:?}"),
                }
                runs += 1;
            }
        }
    }
    assert_eq!(runs, 14 * 15 / 2 * 3);
}

#[test]
fn a_dead_radio_is_reported_as_stuck() {
    let (mut v, mut r) = (Visit::new(VISIT), Fake::new());
    while r.sel == 0 {
        let f = v.next().unwrap();
        let a = r.answer(&f);
        v.on(Got::Frame(&a));
    }
    // the cable comes out here
    let mut back = 0;
    while let Some(f) = v.next() {
        back += usize::from((f.cmd, f.payload()) == (7, &[0xD0][..]));
        v.on(Got::Timeout);
    }
    assert!(matches!(v.end(), Some(End::StuckOnSub(_))));
    assert_eq!(back, usize::from(TRIES));
}

#[test]
fn a_key_up_during_the_visit_ends_the_reading() {
    // from "to Sub" to the last reading
    for at in 3..=8usize {
        let (mut v, mut r) = (Visit::new(VISIT), Fake::new());
        for _ in 0..at {
            let f = v.next().unwrap();
            let a = r.answer(&f);
            v.on(Got::Frame(&a));
        }
        v.on(Got::Frame(
            &Frame::new(0, ADDR, 0x24, &[0x01, 0x01]).unwrap(),
        ));
        let f = v.next().unwrap();
        assert_eq!((f.cmd, f.payload()), (7, &[0xD0][..]), "{at}");
        assert!(matches!(run(&mut v, &mut r), End::Done(s) if s == Sub::default()));
        assert_eq!(r.sel, 0);
    }
}

#[test]
fn mains_values_are_never_given_as_subs() {
    // the operator presses Main in the middle of the visit
    for at in 4..=8usize {
        let (mut v, mut r) = (Visit::new(VISIT), Fake::new());
        for _ in 0..at {
            let f = v.next().unwrap();
            let a = r.answer(&f);
            v.on(Got::Frame(&a));
        }
        r.sel = 0;
        assert_eq!(run(&mut v, &mut r), End::Done(Sub::default()), "{at}");
    }
}

#[test]
fn what_the_radio_says_by_itself_is_not_an_answer() {
    let (mut v, mut r) = (Visit::new(VISIT), Fake::new());
    let noise = [
        Frame::new(0, ADDR, 0x00, &[0x00, 0x00, 0x00, 0x07, 0x00]).unwrap(),
        Frame::new(0, ADDR, 0x01, &[0x00, 0x01]).unwrap(),
        Frame::new(0, ADDR, 0x27, &[0x00, 0x00, 0x02, 0x11, 0x05]).unwrap(),
        Frame::new(PC, 0xA4, 0xFB, &[]).unwrap(),
        from_radio(0x15, &[0x15, 0x02, 0x00]),
    ];
    while let Some(f) = v.next() {
        for n in &noise {
            v.on(Got::Frame(n));
            assert_eq!(v.next(), Some(f), "still waiting");
        }
        let a = r.answer(&f);
        v.on(Got::Frame(&a));
    }
    assert_eq!(v.end(), Some(End::Done(SUB)));
}

#[test]
fn stopping_early_still_goes_back() {
    for at in 0..11usize {
        let (mut v, mut r) = (Visit::new(VISIT), Fake::new());
        for _ in 0..at {
            let f = v.next().unwrap();
            let a = r.answer(&f);
            v.on(Got::Frame(&a));
        }
        v.stop();
        v.stop();
        assert!(matches!(run(&mut v, &mut r), End::Done(_)), "{at}");
        assert_eq!(r.sel, 0, "{at}");
    }
}

#[test]
fn a_no_to_selecting_sub_reads_nothing() {
    for got in [Got::Timeout, Got::Frame(&from_radio(0xFA, &[]))] {
        let (mut v, mut r) = (Visit::new(VISIT), Fake::new());
        for _ in 0..3 {
            let a = r.answer(&v.next().unwrap());
            v.on(Got::Frame(&a));
        }
        assert_eq!(v.next().unwrap().payload(), [0xD1]);
        v.on(got);
        assert_eq!(v.next().unwrap().payload(), [0xD0]);
    }
}
