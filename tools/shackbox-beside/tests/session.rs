#![allow(clippy::unwrap_used, clippy::expect_used, clippy::indexing_slicing)]
//! The session against the made-up radio, with a made-up clock.

use civ::ic7110::Band;
use civ::Mode;
use shackbox_beside::fake::FakeRadio;
use shackbox_beside::page;
use shackbox_beside::session::{Halt, Rx, Session, State, RETRY_MS};

struct Rig {
    s: Session,
    r: FakeRadio,
    now: u64,
}

impl Rig {
    fn new(sub: Option<u64>) -> Rig {
        Rig {
            s: Session::new(sub),
            r: FakeRadio::default(),
            now: 0,
        }
    }
    fn tick(&mut self) {
        if let Some(q) = self.s.poll(self.now) {
            let a = self.r.hear(&q);
            for piece in a.chunks(3) {
                self.s.bytes(self.now, piece);
            }
        }
        self.now += 5;
    }
    fn run(&mut self, ms: u64) -> &mut Rig {
        let end = self.now + ms;
        while self.now < end {
            self.tick();
        }
        self
    }
    fn heard(&self, cmd: u8, p: &[u8]) -> usize {
        self.r
            .log
            .iter()
            .filter(|(c, d)| *c == cmd && d == p)
            .count()
    }
}

#[test]
fn it_finds_the_radio_and_follows_main() {
    for echo in [true, false] {
        let mut g = Rig::new(None);
        g.r.echo = echo;
        let v = g.run(1000).s.view();
        assert_eq!(v.state, State::Running);
        assert_eq!(
            (v.main.hz, v.main.mode, v.main.s_raw),
            (Some(14_074_000), Some(Mode::Usb), Some(90))
        );
        assert_eq!(v.selected, Some(Band::Main));
        assert_eq!(v.sub, Rx::default(), "Sub was not asked for");
        g.r.bands[0].hz = 7_074_000;
        assert_eq!(g.run(1000).s.view().main.hz, Some(7_074_000));
    }
}

#[test]
fn the_keying_settings_come_before_anything_else() {
    let mut g = Rig::new(Some(1000));
    g.run(3000);
    let first: Vec<_> = g.r.log[..4].iter().map(|(c, p)| (*c, p.clone())).collect();
    assert_eq!(first[0], (0x19, vec![0]));
    for (i, n) in [0x30, 0x31, 0x32].into_iter().enumerate() {
        assert_eq!(first[i + 1], (0x1A, vec![0x05, 0x01, n]));
    }
}

#[test]
fn it_stops_when_a_control_line_could_key_the_radio() {
    for i in 0..3 {
        for val in 1..=4u8 {
            let mut g = Rig::new(Some(500));
            g.r.keying[i] = val;
            g.run(3000);
            assert!(
                matches!(g.s.view().state, State::Halted(Halt::Keyable(_))),
                "{i} {val}"
            );
            let n = g.r.log.len();
            assert_eq!(n, 2 + i, "nothing is asked after it");
            g.r.keying[i] = 0;
            assert_eq!(
                g.run(60_000).r.log.len(),
                n,
                "and it does not start again by itself"
            );
        }
    }
}

#[test]
fn another_radio_is_left_alone() {
    let mut g = Rig::new(None);
    g.r.id = 0xA4;
    g.run(5000);
    assert_eq!(g.s.view().state, State::Halted(Halt::WrongRadio(0xA4)));
    assert_eq!(g.r.log.len(), 1);
}

/// All it ever sends over a long run: reads, and the two band selections
/// only when Sub was asked for.
#[test]
fn it_only_reads() {
    for sub in [None, Some(700)] {
        let mut g = Rig::new(sub);
        g.run(30_000);
        for (cmd, p) in &g.r.log {
            let select = *cmd == 0x07 && (p == &[0xD0] || p == &[0xD1]);
            assert!(!select || sub.is_some());
            let len = if *cmd == 0x1A { 3 } else { 1 };
            assert!(p.len() <= len, "carries a value: {cmd:02x} {p:02x?}");
            assert!(!matches!(cmd, 0x05 | 0x06 | 0x17 | 0x18 | 0x28));
        }
    }
}

#[test]
fn sub_is_read_and_main_comes_back() {
    let mut g = Rig::new(Some(1000));
    g.run(5000);
    let v = g.s.view();
    assert_eq!(
        (v.sub.hz, v.sub.mode, v.sub.s_raw),
        (Some(144_390_000), Some(Mode::Fm), Some(40))
    );
    assert_eq!((v.main.hz, v.main.s_raw), (Some(14_074_000), Some(90)));
    assert_eq!(g.heard(7, &[0xD1]), g.heard(7, &[0xD0]));
    assert!((4..=6).contains(&g.heard(7, &[0xD1])));
}

/// With the operator pressing Main/Sub at every possible moment, no value of
/// one receiver is ever shown as the other's.
#[test]
fn the_two_are_never_mixed_up() {
    for sub in [None, Some(300)] {
        for step in 1..60 {
            let mut g = Rig::new(sub);
            for i in 0..1500 {
                if i % step == 0 {
                    g.r.sel ^= 1;
                }
                g.tick();
                let v = g.s.view();
                assert!(v.main.hz.is_none() || v.main.hz == Some(14_074_000));
                assert!(v.main.mode.is_none() || v.main.mode == Some(Mode::Usb));
                // (there and back within four questions is faster than a hand)
                if step >= 5 {
                    assert!(v.main.s_raw.is_none() || v.main.s_raw == Some(90), "{step}");
                    assert!(v.sub.s_raw.is_none() || v.sub.s_raw == Some(40), "{step}");
                }
            }
        }
    }
}

#[test]
fn the_s_meter_belongs_to_the_selected_band() {
    let mut g = Rig::new(None);
    g.run(1000);
    g.r.sel = 1;
    let v = g.run(1000).s.view();
    assert_eq!((v.main.s_raw, v.sub.s_raw), (None, Some(40)));
}

#[test]
fn nothing_is_received_while_it_transmits() {
    let mut g = Rig::new(Some(500));
    g.run(2000);
    g.r.tx = true;
    let v = g.run(1500).s.view();
    assert_eq!(v.transmitting, Some(true));
    assert_eq!((v.main.s_raw, v.sub.s_raw), (None, None));
    let visits = g.heard(7, &[0xD1]);
    g.run(5000);
    assert_eq!(
        g.heard(7, &[0xD1]),
        visits,
        "Sub is not selected in transmit"
    );
    g.r.tx = false;
    assert_eq!(g.run(2000).s.view().main.s_raw, Some(90));
}

#[test]
fn a_radio_that_goes_away_leaves_no_old_values() {
    let mut g = Rig::new(None);
    g.run(1000);
    g.r.on = false;
    let v = g.run(2000).s.view();
    assert_eq!(
        (v.state, v.main, v.selected, v.transmitting),
        (State::Gone, Rx::default(), None, None)
    );
    // it comes back changed: checked again from the start
    g.r.on = true;
    g.r.keying[0] = 1;
    g.run(2 * RETRY_MS);
    assert!(matches!(
        g.s.view().state,
        State::Halted(Halt::Keyable("USB SEND"))
    ));
}

/// The radio is switched off at any moment, Sub visits included, and comes
/// back. If it was left on Sub the operator is told until it is on Main.
#[test]
fn switched_off_at_any_moment() {
    let mut told = 0;
    for at in 0..400u64 {
        let mut g = Rig::new(Some(300));
        g.run(at * 5);
        g.r.on = false;
        g.run(4000);
        g.r.on = true;
        let left = g.r.sel == 1;
        let v = g.s.view();
        assert!(
            !left || v.stuck_on_sub,
            "left on Sub and silent about it: {at}"
        );
        told += u32::from(v.stuck_on_sub);
        g.r.sel = 0;
        let v = g.run(8000).s.view();
        assert_eq!((v.state, v.stuck_on_sub), (State::Running, false), "{at}");
    }
    println!("told {told} times");
}

#[test]
fn stopping_brings_main_back_from_any_moment() {
    for at in 0..400 {
        let mut g = Rig::new(Some(300));
        // answers one tick late, so that a stop can come between
        let mut late: Vec<u8> = vec![];
        for _ in 0..at {
            g.s.bytes(g.now, &std::mem::take(&mut late));
            if let Some(q) = g.s.poll(g.now) {
                late = g.r.hear(&q);
            }
            g.now += 5;
        }
        g.s.stop();
        for _ in 0..2000 {
            g.s.bytes(g.now, &std::mem::take(&mut late));
            if g.s.idle() {
                break;
            }
            if let Some(q) = g.s.poll(g.now) {
                late = g.r.hear(&q);
            }
            g.now += 5;
        }
        assert!(g.s.idle(), "{at}");
        assert_eq!(g.r.sel, 0, "{at}");
    }
}

#[test]
fn noise_on_the_line() {
    let mut x = 0x1234_5678_9ABC_DEF1u64;
    let mut g = Rig::new(Some(500));
    for _ in 0..20_000 {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        let b = x.to_le_bytes();
        g.s.bytes(g.now, &b[..usize::from(b[7] % 5)]);
        g.tick();
    }
    let v = g.run(10_000).s.view();
    assert_eq!((v.state, v.main.hz), (State::Running, Some(14_074_000)));
}

#[test]
fn the_page() {
    let mut g = Rig::new(Some(500));
    let v = g.run(3000).s.view();
    let get = |r: &str| page::answer(r, &v);
    let ok = get("GET /state.json HTTP/1.1\r\nHost: 127.0.0.1:7110\r\n\r\n");
    assert!(ok.starts_with("HTTP/1.1 200"));
    assert!(
        ok.contains("\"main\":{\"hz\":14074000,\"mode\":\"USB\",\"s\":\"S7\"}"),
        "{ok}"
    );
    assert!(get("GET / HTTP/1.1\r\nHost: localhost\r\n\r\n").contains("<title>"));
    for (r, code) in [
        ("GET / HTTP/1.1\r\nHost: evil.example\r\n\r\n", "403"),
        ("GET / HTTP/1.1\r\n\r\n", "403"),
        ("POST / HTTP/1.1\r\nHost: localhost\r\n\r\n", "405"),
        (
            "GET /../etc/passwd HTTP/1.1\r\nHost: localhost\r\n\r\n",
            "404",
        ),
        ("", "403"),
    ] {
        assert!(get(r).starts_with(&format!("HTTP/1.1 {code}")), "{r:?}");
    }
    // unknown is null, never zero
    let none = page::json(&Session::new(None).view());
    assert!(none.contains("\"main\":{\"hz\":null,\"mode\":null,\"s\":null}"));
}

#[test]
fn subs_reading_goes_when_nobody_looks_at_sub() {
    let mut g = Rig::new(None);
    g.r.sel = 1;
    assert_eq!(g.run(1000).s.view().sub.s_raw, Some(40));
    g.r.sel = 0;
    assert_eq!(g.run(1000).s.view().sub, Rx::default());
}
