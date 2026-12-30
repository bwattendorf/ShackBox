//! SELCAL: the two-tone calls ground stations send to one aircraft, on HF.
//!
//! Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use kit::card;
use kit::{App, Clock, Ctl, Gfx, Term, Text, RATE};
use selcal::{Alphabet, Decoder};

/// Dial frequencies, kHz times ten.
const BANDS: [u32; 7] = [28990, 55980, 66220, 88910, 113090, 133060, 179460];
const FILE: &str = "SBXSELCA.TXT";

pub struct Selcal {
    term: Term,
    band: usize,
    log: bool,
    rx: Option<Decoder>,
    calls: u32,
}

impl Selcal {
    /// The lines on the screen, oldest first.
    pub fn lines(&self) -> impl Iterator<Item = &str> {
        self.term.lines()
    }

    fn restart(&mut self) {
        self.rx = Decoder::new(Alphabet::Tones32, RATE);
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

impl App for Selcal {
    const NAME: &'static str = "SELCAL";
    const HELP: &'static [&'static str] = &[
        "SELCAL: A GROUND STATION RINGS ONE",
        "AIRCRAFT WITH TWO PAIRS OF TONES.",
        "1 SET THE RADIO TO USB.",
        "2 BAND - OR + PICKS AN AIR ROUTE",
        "  FREQUENCY.",
        "ROWS: TIME AND THE CODE CALLED.",
        "LOG ADDS EACH ONE TO SBXSELCA.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 4;
    const STACK: u32 = 32768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Selcal {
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
        let mut got = None;
        rx.push(x, &mut |d| got = Some(d.code));
        if let Some(code) = got {
            self.calls = self.calls.wrapping_add(1);
            let k = c.clock;
            let mut t = Text::<41>::new();
            t.two(k.hour as u32)
                .byte(b':')
                .two(k.min as u32)
                .put("  SELCAL ");
            let [a, b, d, e] = code;
            t.byte(a).byte(b).byte(b'-').byte(d).byte(e);
            self.term.line(t);
            if self.log {
                c.card(card::log(FILE, &k, c.freq, t.as_str()));
            }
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
            line.put("LISTENING FOR SELCAL TONES. IN USB?");
        } else {
            line.put("CALLS HEARD: ").num(self.calls as i32);
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        self.term.draw(g, all);
    }
}

kit::app!(Selcal, 16384);
