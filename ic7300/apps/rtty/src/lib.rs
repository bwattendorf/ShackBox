//! RTTY: 45 baud, 170 Hz shift, as the amateur bands use it.
//!
//! Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use kit::card;
use kit::{App, Clock, Ctl, Gfx, Term, Text, RATE};
use rtty::decoder::Decoder;
use rtty::Baud;

/// Dial frequencies, kHz times ten.
const BANDS: [u32; 8] = [35800, 70400, 101420, 140850, 181050, 210850, 249250, 280850];
const FILE: &str = "SBXRTTY.TXT";

pub struct Rtty {
    term: Term,
    band: usize,
    log: bool,
    rx: Option<Decoder>,
    rev: bool,
}

impl Rtty {
    /// The lines on the screen, oldest first.
    pub fn lines(&self) -> impl Iterator<Item = &str> {
        self.term.lines()
    }

    fn restart(&mut self) {
        let (mark, shift) = (2125.0, 170.0);
        self.rx = Some(Decoder::new(RATE, Baud::B45_45, mark, shift, self.rev));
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

impl App for Rtty {
    const NAME: &'static str = "RTTY";
    const HELP: &'static [&'static str] = &[
        "RTTY, 45.45 BAUD, 170 HZ SHIFT.",
        "1 SET THE RADIO TO LSB. MARK IS AT",
        "  2125 HZ, SPACE AT 2295.",
        "2 TUNE UNTIL THE TEXT READS.",
        "IF IT NEVER DOES, TOUCH REV (THE",
        "OTHER SIDEBAND).",
        "LOG ADDS EACH LINE TO SBXRTTY.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 5;
    const STACK: u32 = 32768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Rtty {
            term: Term::new(),
            band: 0,
            log: true,
            rx: None,
            rev: false,
        })
    }

    fn start(&mut self, c: &mut Ctl) {
        self.log = c.setting(c"log") != 0;
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&f| f * 100 == c.freq) {
            self.band = b;
        }
        self.rev = c.setting(c"rev") != 0;
        self.restart();
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, _: u32, x: &[i16]) {
        let Some(rx) = self.rx.as_mut() else { return };
        let (term, log, k, hz) = (&mut self.term, self.log, c.clock, c.freq);
        let mut wrote = None;
        rx.push(x, &mut |ch| {
            if let Some(l) = term.put(ch) {
                if log {
                    wrote = Some(card::log(FILE, &k, hz, l.as_str()));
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
                self.rev = !self.rev;
                c.set(c"rev", self.rev as i32);
                self.restart();
            }
            3 => {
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
                w.put("REV");
                self.rev
            }
            3 => {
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
            Some(r) if r.signal_present() => "SIGNAL",
            _ => "LISTENING FOR RTTY. IN LSB?",
        });
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        self.term.draw(g, all);
    }
}

kit::app!(Rtty, 16384);
