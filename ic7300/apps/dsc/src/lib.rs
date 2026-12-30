//! DSC: the digital calls of ships and coast stations on HF, distress among them.
//!
//! Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use dsc::demod::Channel;
use dsc::message::{format_name, nature_name, Call};
use dsc::rx::Receiver;
use kit::card;
use kit::{App, Clock, Ctl, Gfx, Term, Text, RATE};

/// Dial frequencies, kHz times ten.
const BANDS: [u32; 6] = [21858, 42058, 63103, 84128, 125753, 168028];
const FILE: &str = "SBXDSC.TXT";

pub struct Dsc {
    term: Term,
    band: usize,
    log: bool,
    rx: Option<Receiver>,
    calls: u32,
}

impl Dsc {
    /// The lines on the screen, oldest first.
    pub fn lines(&self) -> impl Iterator<Item = &str> {
        self.term.lines()
    }

    fn restart(&mut self) {
        self.rx = Receiver::new(Channel::Mf, RATE, 1700);
    }

    fn step_band(&mut self, c: &mut Ctl, by: usize) {
        self.band = (self.band + by) % BANDS.len();
        if let Some(&f) = BANDS.get(self.band) {
            c.set(c"band", self.band as i32);
            c.tune(f * 100);
            self.restart();
        }
    }
}

impl Dsc {
    fn take(&mut self, c: &mut Ctl, call: &Call) {
        self.calls = self.calls.wrapping_add(1);
        let k = c.clock;
        let mut t = Text::<41>::new();
        t.two(k.hour as u32).byte(b':').two(k.min as u32).byte(b' ');
        for &b in format_name(call.format).as_bytes().iter().take(12) {
            t.byte(b.to_ascii_uppercase());
        }
        t.pad(19);
        if let Some(id) = call.self_id {
            for &d in &id.nine() {
                t.byte(if d < 10 { b'0' + d } else { d });
            }
        }
        if let Some(n) = call.nature {
            t.byte(b' ');
            for &b in nature_name(n).as_bytes().iter().take(10) {
                t.byte(b.to_ascii_uppercase());
            }
        }
        if !call.ecc_ok {
            t.put(" ?");
        }
        self.term.line(t);
        if self.log {
            c.card(card::log(FILE, &k, c.freq, t.as_str()));
        }
    }
}

impl App for Dsc {
    const NAME: &'static str = "DSC";
    const HELP: &'static [&'static str] = &[
        "DIGITAL SELECTIVE CALLING OF SHIPS",
        "AND COAST STATIONS ON HF.",
        "1 SET THE RADIO TO USB.",
        "2 BAND - OR + PICKS A DSC CHANNEL.",
        "ROWS: TIME, KIND, CALLER'S MMSI,",
        "AND FOR DISTRESS WHAT IS WRONG.",
        "THIS IS A LISTENING AID ONLY, NOT",
        "A SAFETY WATCH.",
        "LOG ADDS EACH CALL TO SBXDSC.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 4;
    const STACK: u32 = 32768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Dsc {
            term: Term::new(),
            band: 0,
            log: true,
            rx: None,
            calls: 0,
        })
    }

    fn start(&mut self, c: &mut Ctl) {
        self.log = c.setting(c"log") != 0;
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&f| f * 100 == c.freq) {
            self.band = b;
        }
        self.calls = 0;
        self.restart();
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, _: u32, x: &[i16]) {
        let Some(rx) = self.rx.as_mut() else { return };
        let mut got: [Option<Call>; 2] = [None, None];
        rx.push(x, &mut |call| {
            if let Some(slot) = got.iter_mut().find(|s| s.is_none()) {
                *slot = Some(call);
            }
        });
        for call in got.iter().flatten() {
            self.take(c, call);
        }
    }

    fn second(&mut self, _: &mut Ctl, _: u32, _: &Clock) {}

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.step_band(c, BANDS.len() - 1),
            1 => self.step_band(c, 1),
            2 => {
                self.log = !self.log;
                c.set(c"log", self.log as i32);
            }
            _ => self.term.clear(),
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        match i {
            0 => {
                w.put("BAND-");
                false
            }
            1 => {
                w.put("BAND+");
                false
            }
            2 => {
                w.put("LOG");
                self.log
            }
            _ => {
                w.put("CLEAR");
                false
            }
        }
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        if self.calls == 0 {
            line.put("LISTENING FOR DSC CALLS. IN USB?");
        } else {
            line.put("CALLS HEARD: ").num(self.calls as i32);
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        self.term.draw(g, all);
    }
}

kit::app!(Dsc, 16384);
