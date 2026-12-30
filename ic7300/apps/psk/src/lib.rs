//! PSK31 and PSK63: keyboard text in a very narrow signal.
//!
//! Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use kit::card;
use kit::{App, Clock, Ctl, Gfx, Term, Text, RATE};
use psk::rx::Receiver;
use psk::Mode;

/// Dial frequencies, kHz times ten.
const BANDS: [u32; 9] = [
    18380, 35800, 70700, 101420, 140700, 181000, 210700, 249200, 281200,
];
const FILE: &str = "SBXPSK.TXT";

pub struct Psk {
    term: Term,
    band: usize,
    log: bool,
    rx: Option<Receiver>,
    tone: u32,
    fast: bool,
}

impl Psk {
    /// The lines on the screen, oldest first.
    pub fn lines(&self) -> impl Iterator<Item = &str> {
        self.term.lines()
    }

    fn restart(&mut self) {
        let mode = if self.fast { Mode::Psk63 } else { Mode::Psk31 };
        self.rx = Receiver::new(mode, RATE, self.tone);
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

impl Psk {
    fn step_tone(&mut self, c: &mut Ctl, by: u32) {
        self.tone = self.tone.wrapping_add(by).clamp(500, 2500);
        c.set(c"tone", self.tone as i32);
        self.restart();
    }
}

impl App for Psk {
    const NAME: &'static str = "PSK";
    const HELP: &'static [&'static str] = &[
        "PSK31 AND PSK63 TEXT.",
        "1 SET THE RADIO TO USB.",
        "2 BAND - OR + PICKS A PSK CHANNEL.",
        "3 TONE - AND + MOVE TO ONE SIGNAL,",
        "  50 HZ A TOUCH. IT THEN FOLLOWS.",
        "TOUCH PSK31 FOR PSK63, AND BACK.",
        "LOG ADDS EACH LINE TO SBXPSK.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 6;
    const STACK: u32 = 32768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Psk {
            term: Term::new(),
            band: 0,
            log: true,
            rx: None,
            tone: 1000,
            fast: false,
        })
    }

    fn start(&mut self, c: &mut Ctl) {
        self.log = c.setting(c"log") != 0;
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&f| f * 100 == c.freq) {
            self.band = b;
        }
        self.tone = c.setting(c"tone").clamp(500, 2500) as u32;
        self.fast = c.setting(c"fast") != 0;
        self.restart();
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, _: u32, x: &[i16]) {
        let Some(rx) = self.rx.as_mut() else { return };
        rx.push(x);
        let mut b = [0u8; 32];
        let n = rx.read(&mut b);
        for &ch in b.iter().take(n) {
            if let Some(l) = self.term.put(ch) {
                if self.log {
                    c.card(card::log(FILE, &c.clock, c.freq, l.as_str()));
                }
            }
        }
    }

    fn second(&mut self, _: &mut Ctl, _: u32, _: &Clock) {}

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.step_band(c, BANDS.len() - 1),
            1 => self.step_band(c, 1),
            2 => {
                self.step_tone(c, 0u32.wrapping_sub(50));
            }
            3 => {
                self.step_tone(c, 50);
            }
            4 => {
                self.fast = !self.fast;
                c.set(c"fast", self.fast as i32);
                self.restart();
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
                w.put("TONE-");
                false
            }
            3 => {
                w.put("TONE+");
                false
            }
            4 => {
                w.put(if self.fast { "PSK63" } else { "PSK31" });
                false
            }
            _ => {
                w.put("CLEAR");
                false
            }
        }
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        line.put("TONE ").num(self.tone as i32).put(" HZ  ");
        line.put(match self.rx.as_ref() {
            Some(r) if r.open() => "SIGNAL",
            _ => "LISTENING",
        });
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        self.term.draw(g, all);
    }
}

kit::app!(Psk, 16384);
