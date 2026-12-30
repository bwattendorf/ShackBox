//! Olivia: many tones with strong error correction, for weak signals.
//!
//! Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;
use kit::card;
use kit::{App, Clock, Ctl, Gfx, Term, Text};
use olivia::rx::Receiver;
use olivia::Mode;

/// Dial frequencies in USB, hertz: the 8/250 calling frequencies.
const BANDS: [u32; 7] = [
    3_581_500, 7_038_500, 7_071_500, 14_071_500, 18_101_500, 21_071_500, 28_121_500,
];
const MODES: [(Mode, &str); 4] = [
    (Mode::O8_250, "8/250"),
    (Mode::O8_500, "8/500"),
    (Mode::O16_500, "16/500"),
    (Mode::O32_1000, "32/1000"),
];
/// The middle of the signal in the audio, hertz.
const CENTRE: u32 = 1500;
const FILE: &str = "SBXOLIV.TXT";

pub struct Olivia {
    term: Term,
    band: usize,
    mode: usize,
    log: bool,
    rx: MaybeUninit<Receiver>,
}

impl Olivia {
    /// The lines on the screen, oldest first.
    pub fn lines(&self) -> impl Iterator<Item = &str> {
        self.term.lines()
    }

    fn rx(&mut self) -> &mut Receiver {
        // SAFETY: init made the receiver.
        unsafe { self.rx.assume_init_mut() }
    }

    fn seen(&self) -> &Receiver {
        // SAFETY: as above.
        unsafe { self.rx.assume_init_ref() }
    }

    fn restart(&mut self) {
        let m = MODES.get(self.mode).map_or(Mode::O8_250, |m| m.0);
        self.rx().configure(m, CENTRE);
    }

    fn step_band(&mut self, c: &mut Ctl, by: usize) {
        self.band = (self.band + by) % BANDS.len();
        if let Some(&f) = BANDS.get(self.band) {
            c.set(c"band", self.band as i32);
            c.tune(f);
            self.restart();
        }
    }
}

impl App for Olivia {
    const NAME: &'static str = "OLIVIA";
    const HELP: &'static [&'static str] = &[
        "OLIVIA MFSK, MIDDLE AT 1500 HZ.",
        "1 SET THE RADIO TO USB.",
        "2 TOUCH MODE UNTIL IT MATCHES THE",
        "  SIGNAL. 8/250 IS THE USUAL CALL.",
        "3 TUNE SO IT SITS AT 1500 HZ.",
        "TEXT COMES A BLOCK AT A TIME, SOME",
        "SECONDS BEHIND THE SENDER.",
        "LOG ADDS EACH LINE TO SBXOLIV.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 5;
    const STACK: u32 = 32768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        let p = slot.as_mut_ptr();
        // SAFETY: each field is written where it lives; the receiver is made
        // in place, so none of it passes through the stack.
        unsafe {
            addr_of_mut!((*p).term).write(Term::new());
            addr_of_mut!((*p).band).write(0);
            addr_of_mut!((*p).mode).write(0);
            addr_of_mut!((*p).log).write(true);
            Receiver::init_in(&mut *addr_of_mut!((*p).rx));
            slot.assume_init_mut()
        }
    }

    fn start(&mut self, c: &mut Ctl) {
        self.log = c.setting(c"log") != 0;
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&f| f == c.freq) {
            self.band = b;
        }
        self.mode = c.setting(c"mode").clamp(0, MODES.len() as i32 - 1) as usize;
        self.restart();
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, _: u32, x: &[i16]) {
        self.rx().push(x);
        let mut b = [0u8; 16];
        loop {
            let n = self.rx().read(&mut b);
            if n == 0 {
                break;
            }
            for &ch in b.iter().take(n) {
                if let Some(l) = self.term.put(ch) {
                    if self.log {
                        let r = card::log(FILE, &c.clock, c.freq, l.as_str());
                        c.card(r);
                    }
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
                self.mode = (self.mode + 1) % MODES.len();
                c.set(c"mode", self.mode as i32);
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
                w.put(MODES.get(self.mode).map_or("MODE", |m| m.1));
                false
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
        line.put(if self.seen().locked() {
            "LOCKED"
        } else {
            "LISTENING FOR OLIVIA. IN USB?"
        });
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        self.term.draw(g, all);
    }
}

kit::app!(Olivia, 16384);
