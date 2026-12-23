#![allow(clippy::unwrap_used, clippy::expect_used, clippy::indexing_slicing)]
//! The refused list (crates/civ/src/guard.rs): stock's service block
//! 1A D0..EF and every command that keys or touches the protected settings
//! is answered NG without the radio being asked, whatever data follows;
//! the PC tools' copy of the list (tools/civ_guard.py) is the same list.

use civ::command::{decode, Command, Mode, Refused, Vfo, VfoOp};
use civ::frame::{Event, Frame, Parser, NG};
use civ::guard::{check_bytes, forbidden, RULES};
use civ::mem::MemRec;
use civ::model::RadioModel;
use civ::responder::{MemRead, Radio, Responder};
use civ::{CONTROLLER_ADDR as PC, IC705_ADDR as RIG};
use std::cell::Cell;

/// A radio that counts every call into it.
struct Spy {
    m: RadioModel,
    calls: Cell<u32>,
}
impl Spy {
    fn new() -> Self {
        Spy {
            m: RadioModel::new(),
            calls: Cell::new(0),
        }
    }
    fn hit(&self) {
        self.calls.set(self.calls.get() + 1);
    }
}
impl Radio for Spy {
    fn freq(&self, v: Vfo) -> Option<u64> {
        self.hit();
        self.m.freq(v)
    }
    fn set_freq(&mut self, v: Vfo, hz: u64) -> bool {
        self.hit();
        self.m.set_freq(v, hz)
    }
    fn mode(&self, v: Vfo) -> Option<(Mode, bool, u8)> {
        self.hit();
        self.m.mode(v)
    }
    fn set_mode(&mut self, v: Vfo, m: Mode, d: Option<bool>, f: Option<u8>) -> bool {
        self.hit();
        self.m.set_mode(v, m, d, f)
    }
    fn transmitting(&self) -> Option<bool> {
        self.hit();
        self.m.transmitting()
    }
    fn rf_power(&self) -> Option<u16> {
        self.hit();
        self.m.rf_power()
    }
    fn set_rf_power(&mut self, l: u16) -> bool {
        self.hit();
        self.m.set_rf_power(l)
    }
    fn s_meter(&self) -> Option<u16> {
        self.hit();
        self.m.s_meter()
    }
    fn vfo_op(&mut self, op: VfoOp) -> bool {
        self.hit();
        self.m.vfo_op(op)
    }
    fn split(&self) -> Option<bool> {
        self.hit();
        self.m.split()
    }
    fn set_split(&mut self, on: bool) -> bool {
        self.hit();
        self.m.set_split(on)
    }
    fn mem_read(&self, g: u16, c: u16) -> MemRead {
        self.hit();
        self.m.mem_read(g, c)
    }
    fn mem_write(&mut self, r: &MemRec) -> bool {
        self.hit();
        self.m.mem_write(r)
    }
    fn mem_clear(&mut self, g: u16, c: u16) -> bool {
        self.hit();
        self.m.mem_clear(g, c)
    }
}

/// Everything in the model that a frame could change.
fn snapshot(m: &RadioModel) -> String {
    format!(
        "{:?} {} {} {} {} {:?} {:?}",
        m.vfo, m.active, m.split, m.transmitting, m.rf_power, m.protected, m.mem
    )
}

struct Lcg(u64);
impl Lcg {
    fn byte(&mut self) -> u8 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (self.0 >> 33) as u8
    }
    /// A byte a frame may carry (not FC..FE).
    fn data(&mut self) -> u8 {
        loop {
            let b = self.byte();
            if !(0xFC..=0xFE).contains(&b) {
                return b;
            }
        }
    }
}

fn ask(r: &mut Responder, radio: &mut Spy, cmd: u8, p: &[u8]) -> Frame {
    let f = Frame::new(RIG, PC, cmd, p).unwrap();
    r.handle(&f, radio).unwrap()
}

#[test]
fn every_service_sub_is_refused_whatever_follows() {
    let mut rng = Lcg(0xC1F5);
    let mut r = Responder::new(RIG);
    let mut radio = Spy::new();
    let before = snapshot(&radio.m);
    let mut n = 0u32;
    for sub in 0xD0..=0xEFu8 {
        // No data, every single data byte, the reset subs' documented 00,
        // and random data of every length up to the frame's limit.
        let mut payloads: Vec<Vec<u8>> = vec![vec![sub], vec![sub, 0x00]];
        for b in 0..=0xFBu8 {
            payloads.push(vec![sub, b]);
        }
        for len in 2..civ::frame::MAX_PAYLOAD {
            for _ in 0..4 {
                let mut p = vec![sub];
                p.extend((1..len).map(|_| rng.data()));
                payloads.push(p);
            }
        }
        for p in payloads {
            let f = Frame::new(RIG, PC, 0x1A, &p).unwrap();
            assert_eq!(
                decode(&f),
                Command::Refused(Refused::Service),
                "1A {p:02X?}"
            );
            let reply = r.handle(&f, &mut radio).unwrap();
            assert_eq!(reply.cmd, NG, "1A {p:02X?}");
            assert_eq!(forbidden(0x1A, &p).map(|r| r.why), Some(Refused::Service));
            n += 1;
        }
    }
    assert_eq!(
        radio.calls.get(),
        0,
        "the radio was asked about a service command"
    );
    assert_eq!(snapshot(&radio.m), before);
    assert_eq!(r.counts.refused, n);
    assert_eq!(r.counts.ok, 0);
}

#[test]
fn the_service_block_is_exactly_d0_to_ef() {
    // Every sub of 1A: refused as Service iff D0..=EF.
    for sub in 0..=0xFBu8 {
        let f = Frame::new(RIG, PC, 0x1A, &[sub, 0x00]).unwrap();
        let svc = decode(&f) == Command::Refused(Refused::Service);
        assert_eq!(svc, (0xD0..=0xEF).contains(&sub), "1A {sub:02X}");
    }
    // The same sub byte under other commands is not the service block.
    for cmd in (0..=0xFBu8).filter(|&c| c != 0x1A) {
        let p = [0xD0, 0x00];
        assert!(
            forbidden(cmd, &p).is_none_or(|r| r.why != Refused::Service),
            "{cmd:02X}"
        );
    }
}

#[test]
fn each_rule_is_refused_by_the_responder_without_asking_the_radio() {
    let mut r = Responder::new(RIG);
    let mut radio = Spy::new();
    let before = snapshot(&radio.m);
    for rule in RULES {
        let mut p: Vec<u8> = rule.sub.map(|(lo, _)| vec![lo]).unwrap_or_default();
        p.extend(std::iter::repeat_n(0x01, usize::from(rule.min_data)));
        let f = Frame::new(RIG, PC, rule.cmd, &p).unwrap();
        // First match wins, so a rule may sit behind an earlier one.
        let first = forbidden(rule.cmd, &p).unwrap();
        assert_eq!(
            decode(&f),
            Command::Refused(first.why),
            "{:02X} {p:02X?}",
            rule.cmd
        );
        assert_eq!(ask(&mut r, &mut radio, rule.cmd, &p).cmd, NG);
    }
    assert_eq!(radio.calls.get(), 0);
    assert_eq!(snapshot(&radio.m), before);
}

#[test]
fn decode_refuses_exactly_what_the_guard_forbids() {
    // Every command x every sub x a few data shapes: the radio side and
    // the tools' check never disagree.
    let tails: [&[u8]; 5] = [
        &[],
        &[0x00],
        &[0x01, 0x02],
        &[0x00, 0x00, 0x00],
        &[0x09; 10],
    ];
    for cmd in 0..=0xFBu8 {
        let mut ps: Vec<Vec<u8>> = vec![vec![]];
        for sub in 0..=0xFBu8 {
            for t in tails {
                let mut p = vec![sub];
                p.extend_from_slice(t);
                ps.push(p);
            }
        }
        for p in ps {
            let f = Frame::new(RIG, PC, cmd, &p).unwrap();
            let d = decode(&f);
            match forbidden(cmd, &p) {
                Some(rule) => assert_eq!(d, Command::Refused(rule.why), "{cmd:02X} {p:02X?}"),
                None => assert!(
                    !matches!(d, Command::Refused(_)),
                    "{cmd:02X} {p:02X?} {d:?}"
                ),
            }
        }
    }
}

#[test]
fn no_rule_can_be_answered_ok_and_the_list_covers_the_task() {
    // What must be on the list (the task's own words, as frames).
    let must: &[(u8, &[u8], &str)] = &[
        (0x1A, &[0xD0], "factory reset"),
        (0x1A, &[0xE1, 0x00], "second reset"),
        (0x1A, &[0xE0], "service mode"),
        (0x1A, &[0xE2, 0x06], "service sub-mode"),
        (0x1A, &[0xE5, 0x00, 0x01, 0x02], "service data write"),
        (0x1A, &[0xD1, 0x01], "service flag by the region code"),
        (0x1A, &[0xD7, 0x00], "secondary adjust"),
        (0x1A, &[0x05, 0x01, 0x23, 0x01], "setting write"),
        (0x1C, &[0x00, 0x01], "PTT on"),
        (0x1C, &[0x01, 0x02], "tuner"),
        (0x17, b"TEST", "CW send"),
        (0x28, &[0x00, 0x01], "voice send"),
        (0x22, &[0x00], "DV send"),
        (0x16, &[0x46, 0x01], "VOX"),
        (0x24, &[0x00, 0x00, 0x01], "TX power setting"),
        (0x24, &[0x01, 0x02], "undocumented 24"),
        (0x1E, &[0x03, 0x01], "band edges"),
    ];
    for (cmd, p, what) in must {
        assert!(forbidden(*cmd, p).is_some(), "{what}");
    }
    // Ordinary reads and tuning are not on it.
    let fine: &[(u8, &[u8])] = &[
        (0x03, &[]),
        (0x04, &[]),
        (0x05, &[0, 0, 0, 0x14, 0]),
        (0x1C, &[0x00]),
        (0x15, &[0x02]),
        (0x19, &[0x00]),
        (0x1A, &[0x00, 0, 0, 0, 1]),
        (0x1A, &[0x06]),
        (0x14, &[0x0A]),
        (0x1E, &[0x01]),
    ];
    for (cmd, p) in fine {
        assert!(forbidden(*cmd, p).is_none(), "{cmd:02X} {p:02X?}");
    }
}

#[test]
fn check_bytes_on_whole_frames() {
    let enc = |cmd: u8, p: &[u8]| {
        let mut b = [0u8; 100];
        let n = Frame::new(RIG, PC, cmd, p).unwrap().encode(&mut b).unwrap();
        b[..n].to_vec()
    };
    assert_eq!(check_bytes(&enc(0x03, &[])), Ok(()));
    assert_eq!(check_bytes(&enc(0x1C, &[0x00])), Ok(()));
    for sub in 0xD0..=0xEFu8 {
        let e = check_bytes(&enc(0x1A, &[sub, 0x00]));
        assert_eq!(e.unwrap_err().map(|r| r.why), Some(Refused::Service));
    }
    assert!(check_bytes(&enc(0x1C, &[0x00, 0x01])).is_err());
    // Not one well-formed frame: refused too.
    for bad in [
        &[][..],
        &[0xFE, 0xFE, 0xA4, 0xE0, 0x03][..],
        &[0xFE, 0xA4, 0xE0, 0x03, 0xFD][..],
        &[
            0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD, 0xFE, 0xFE, 0xA4, 0xE0, 0x1A, 0xD0, 0xFD,
        ][..],
        &[0xFE, 0xFE, 0xA4, 0xE0, 0x1A, 0xFC, 0xFD][..],
    ] {
        assert_eq!(check_bytes(bad), Err(None), "{bad:02X?}");
    }
    // Any two good frames glued together are refused, so a tool cannot
    // hide a forbidden frame behind an allowed one.
    let mut two = enc(0x03, &[]);
    two.extend(enc(0x1A, &[0xD0]));
    assert!(check_bytes(&two).is_err());
    // A good frame parses back to the same command.
    let mut p = Parser::new();
    let ev: Vec<Event> = enc(0x15, &[0x02])
        .into_iter()
        .filter_map(|b| p.push(b))
        .collect();
    assert!(matches!(ev.as_slice(), [Event::Frame(f)] if f.cmd == 0x15));
}

/// tools/civ_guard.py holds the same table: one `Rule(...)` per line.
#[test]
fn python_tools_copy_matches() {
    let path = concat!(env!("CARGO_MANIFEST_DIR"), "/../../tools/civ_guard.py");
    let src = std::fs::read_to_string(path).expect("tools/civ_guard.py");
    let mut py = Vec::new();
    for line in src.lines() {
        let l = line.trim();
        let Some(rest) = l.strip_prefix("Rule(") else {
            continue;
        };
        let args: Vec<&str> = rest.split(',').map(str::trim).take(5).collect();
        let num = |s: &str| -> Option<u8> { u8::from_str_radix(s.strip_prefix("0x")?, 16).ok() };
        let cmd = num(args[0]).unwrap();
        let sub = match (args[1], args[2]) {
            ("None", "None") => None,
            (a, b) => Some((num(a).unwrap(), num(b).unwrap())),
        };
        let min_data: u8 = args[3].parse().unwrap();
        let why = args[4].trim_matches('"').to_string();
        py.push((cmd, sub, min_data, why));
    }
    let rs: Vec<_> = RULES
        .iter()
        .map(|r| (r.cmd, r.sub, r.min_data, format!("{:?}", r.why)))
        .collect();
    assert_eq!(
        py, rs,
        "tools/civ_guard.py RULES differ from crates/civ/src/guard.rs"
    );
}

#[test]
fn random_frames_never_change_the_protected_settings_or_key() {
    let mut rng = Lcg(77);
    let mut r = Responder::new(RIG);
    let mut radio = Spy::new();
    let prot = radio.m.protected;
    for _ in 0..200_000 {
        let cmd = if rng.byte() & 1 == 0 {
            0x1A
        } else {
            rng.data()
        };
        let len = usize::from(rng.byte() % 12);
        let p: Vec<u8> = (0..len).map(|_| rng.data()).collect();
        let f = Frame::new(RIG, PC, cmd, &p).unwrap();
        let reply = r.handle(&f, &mut radio).unwrap();
        if forbidden(cmd, &p).is_some() {
            assert_eq!(reply.cmd, NG);
        }
        assert_eq!(radio.m.protected, prot);
        assert!(!radio.m.transmitting);
        assert!(radio.m.rf_power <= prot.power_cap);
    }
}
