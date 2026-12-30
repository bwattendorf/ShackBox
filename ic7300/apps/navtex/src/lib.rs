//! NAVTEX: the sea weather and warnings sent on 518 and 490 kHz.
//!
//! Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use kit::card;
use kit::{App, Clock, Ctl, Gfx, Term, Text, RATE};
use navtex::rx::{Receiver, Rx};

/// Dial frequencies, kHz times ten.
const BANDS: [u32; 3] = [5170, 4890, 42085];
const FILE: &str = "SBXNAVTE.TXT";

pub struct Navtex {
    term: Term,
    band: usize,
    log: bool,
    rx: Option<Receiver>,
}

impl Navtex {
    /// The lines on the screen, oldest first.
    pub fn lines(&self) -> impl Iterator<Item = &str> {
        self.term.lines()
    }

    fn restart(&mut self) {
        self.rx = Receiver::new(RATE, 1000);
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

impl App for Navtex {
    const NAME: &'static str = "NAVTEX";
    const HELP: &'static [&'static str] = &[
        "NAVTEX: WEATHER AND WARNINGS FOR",
        "SHIPS, IN TEXT.",
        "1 SET THE RADIO TO USB.",
        "2 BAND - OR + PICKS 518, 490 OR",
        "  4209.5 KHZ.",
        "3 WAIT: STATIONS TAKE TURNS, EVERY",
        "  FEW HOURS.",
        "LOG ADDS EACH LINE TO SBXNAVTE.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 4;
    const STACK: u32 = 49152;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Navtex {
            term: Term::new(),
            band: 0,
            log: true,
            rx: None,
        })
    }

    fn start(&mut self, c: &mut Ctl) {
        self.log = c.setting(c"log") != 0;
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&f| f * 100 == c.freq) {
            self.band = b;
        }
        self.restart();
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, _: u32, x: &[i16]) {
        let Some(rx) = self.rx.as_mut() else { return };
        let (term, log, k, hz) = (&mut self.term, self.log, c.clock, c.freq);
        let mut wrote = None;
        rx.push(x, &mut |r| {
            if let Rx::Char(ch) = r {
                if let Some(l) = term.put(ch) {
                    if log {
                        wrote = Some(card::log(FILE, &k, hz, l.as_str()));
                    }
                }
            }
        });
        if let Some(r) = wrote {
            c.card(r);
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
        line.put(match self.rx.as_ref() {
            Some(r) if r.in_message() => "A MESSAGE IS COMING IN",
            Some(r) if r.phased() => "IN STEP WITH A STATION",
            _ => "LISTENING FOR NAVTEX. IN USB?",
        });
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        self.term.draw(g, all);
    }
}

kit::app!(Navtex, 16384);
