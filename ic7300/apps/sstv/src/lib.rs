//! SSTV: the pictures amateurs send by voice radio, shown as they come and
//! saved to the card.
//!
//! The crate `sstv` takes the sound and says which mode it heard. A picture
//! 640 wide is kept at half its size. Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;
use kit::card::{self, CardError};
use kit::gfx::{Rect, BLACK, W};
use kit::{App, Clock, Ctl, Gfx, Text};
use sstv::{Decoder, Event};

/// Dial frequencies, hertz.
const BANDS: [u32; 6] = [3_845_000, 7_171_000, 14_230_000, 14_233_000, 21_340_000, 28_680_000];
/// The picture kept, at most.
pub const WIDE: usize = 320;
pub const TALL: usize = 256;
/// The picture on the screen: 200 by 152, in the middle.
const SEEN_W: usize = 200;
const SEEN_H: usize = 152;
const LEFT: u32 = (W - SEEN_W as u32) / 2;
const TOP: u32 = 42;
/// Fewer rows than this are not worth a file.
const WORTH: usize = 16;

pub struct Sstv {
    rx: Decoder,
    band: usize,
    /// The picture's size, as kept: 0 before any.
    wide: usize,
    tall: usize,
    /// Pixels and lines of the mode to one kept.
    step: usize,
    name: &'static str,
    rows: usize,
    drawn: usize,
    /// A new picture: the old one is to be wiped from the screen.
    fresh: bool,
    save: bool,
    saved: u32,
    picture: [[[u8; 3]; WIDE]; TALL],
}

impl Sstv {
    /// Rows of the picture so far.
    pub fn rows(&self) -> usize {
        self.rows
    }

    /// The colour kept at a place.
    pub fn pixel(&self, x: usize, y: usize) -> Option<[u8; 3]> {
        self.picture.get(..self.rows)?.get(y)?.get(x).copied()
    }

    /// The number of the last file written, 0 before any.
    pub fn saved(&self) -> u32 {
        self.saved
    }

    fn wipe(&mut self) {
        self.rows = 0;
        self.drawn = 0;
        self.save = false;
        self.fresh = true;
    }

    fn step_band(&mut self, c: &mut Ctl, by: usize) {
        self.band = (self.band + by) % BANDS.len();
        if let Some(&f) = BANDS.get(self.band) {
            c.set(c"band", self.band as i32);
            c.tune(f);
            self.rx.reset();
        }
    }

    /// The picture as a 24-bit BMP under the next free name.
    fn write(&mut self, c: &mut Ctl) {
        self.save = false;
        if self.rows == 0 || self.wide == 0 {
            return;
        }
        let (picture, rows, wide) = (&self.picture, self.rows, self.wide);
        for n in self.saved + 1..=999 {
            let mut name = Text::<16>::new();
            name.put("SBXTV").zeros(n, 3).put(".BMP");
            let made = card::create(name.as_str(), |w| {
                // A row in the file is a multiple of four bytes.
                let row = (wide * 3 + 3) & !3;
                let pixels = (row * rows) as u32;
                let mut h = [0u8; 54];
                let fields: [(usize, u32); 7] = [
                    (2, 54 + pixels),
                    (10, 54),
                    (14, 40),
                    (18, wide as u32),
                    // negative: the first row is the top one
                    (22, (rows as u32).wrapping_neg()),
                    (26, 1 | 24 << 16),
                    (34, pixels),
                ];
                h[0] = b'B';
                h[1] = b'M';
                for (at, v) in fields {
                    if let Some(o) = h.get_mut(at..at + 4) {
                        o.copy_from_slice(&v.to_le_bytes());
                    }
                }
                w(&h);
                let mut line = [0u8; WIDE * 3];
                for src in picture.iter().take(rows) {
                    for (o, p) in line.chunks_exact_mut(3).zip(src.iter()) {
                        o.copy_from_slice(&[p[2], p[1], p[0]]);
                    }
                    if let Some(out) = line.get(..row) {
                        w(out);
                    }
                }
            });
            match made {
                Err(CardError::Exists) => continue,
                r => {
                    if r.is_ok() {
                        self.saved = n;
                    }
                    c.card(r);
                    return;
                }
            }
        }
    }
}

impl App for Sstv {
    const NAME: &'static str = "SSTV";
    const HELP: &'static [&'static str] = &[
        "SLOW-SCAN TV PICTURES.",
        "1 USB ABOVE 10 MHZ, LSB BELOW.",
        "2 BAND - OR + PICKS A CHANNEL.",
        "3 WAIT FOR A PICTURE TO START. THE",
        "  MODE IS FOUND BY ITSELF, AND ONE",
        "  TAKES ONE OR TWO MINUTES.",
        "AT ITS END IT IS SAVED TO THE CARD AS",
        "SBXTV001.BMP AND ON. SAVE KEEPS WHAT",
        "HAS COME SO FAR.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 4;
    const STACK: u32 = 32_768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        let p = slot.as_mut_ptr();
        // SAFETY: the memory is all zeros (the trait's promise), which is
        // valid for the numbers and the picture; the decoder and the name
        // are written where they lie, as neither may pass through the stack.
        unsafe {
            Decoder::init_in(&mut *addr_of_mut!((*p).rx).cast::<MaybeUninit<Decoder>>());
            addr_of_mut!((*p).name).write("");
            slot.assume_init_mut()
        }
    }

    fn start(&mut self, c: &mut Ctl) {
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&f| f == c.freq) {
            self.band = b;
        }
        self.saved = 0;
        self.wipe();
        self.rx.reset();
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, _: u32, x: &[i16]) {
        let rx = &mut self.rx;
        let picture = &mut self.picture;
        let (wide, tall, step) = (&mut self.wide, &mut self.tall, &mut self.step);
        let (name, rows, drawn) = (&mut self.name, &mut self.rows, &mut self.drawn);
        let (fresh, save) = (&mut self.fresh, &mut self.save);
        rx.push(x, |e| match e {
            Event::Start(mode) => {
                *step = if mode.width() > WIDE { 2 } else { 1 };
                *wide = (mode.width() / *step).min(WIDE);
                *tall = (mode.height() / *step).min(TALL);
                *name = mode.name();
                (*rows, *drawn, *fresh, *save) = (0, 0, true, false);
            }
            Event::Line { y, rgb } => {
                let y = y as usize;
                if *step == 0 || y % *step != 0 {
                    return;
                }
                let at = y / *step;
                if at >= *tall {
                    return;
                }
                if let Some(row) = picture.get_mut(at) {
                    for (o, p) in row.iter_mut().zip(rgb.chunks_exact(3).step_by(*step)) {
                        o.copy_from_slice(p);
                    }
                    *rows = at + 1;
                }
            }
            Event::End | Event::Lost => *save = *rows >= WORTH,
        });
        if self.save {
            self.write(c);
        }
    }

    fn second(&mut self, _: &mut Ctl, _: u32, _: &Clock) {}

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.step_band(c, BANDS.len() - 1),
            1 => self.step_band(c, 1),
            2 => self.write(c),
            _ => self.wipe(),
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        w.put(match i {
            0 => "BAND-",
            1 => "BAND+",
            2 => "SAVE",
            _ => "CLEAR",
        });
        false
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        if self.rx.busy() {
            line.put(self.name).put(", ROW ").num(self.rows as i32);
        } else if self.saved > 0 {
            line.put("SAVED SBXTV")
                .zeros(self.saved, 3)
                .put(".BMP. WAITING.");
        } else {
            line.put("WAITING FOR A PICTURE.");
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        if all || self.fresh {
            g.fill(Rect::new(0, TOP, W, SEEN_H as u32), BLACK);
            self.fresh = false;
            self.drawn = 0;
        }
        if self.tall == 0 || self.wide == 0 {
            return;
        }
        // Not more than a few rows a time: each is many boxes.
        let mut left = 4;
        while left > 0 && self.drawn < self.rows {
            let y0 = self.drawn * SEEN_H / self.tall;
            let y1 = (self.drawn + 1) * SEEN_H / self.tall;
            if y1 > y0 {
                if let Some(row) = self.picture.get(self.drawn) {
                    let ink = |x: usize| {
                        let p = row.get(x * self.wide / SEEN_W).copied().unwrap_or_default();
                        // Sixteen levels a colour, so that equal neighbours
                        // make one box.
                        let [r, gr, b] = p.map(|v| u32::from(v >> 4) * 17);
                        0xFF00_0000 | r << 16 | gr << 8 | b
                    };
                    let mut from = 0;
                    while from < SEEN_W {
                        let v = ink(from);
                        let mut to = from + 1;
                        while to < SEEN_W && ink(to) == v {
                            to += 1;
                        }
                        let r = Rect::new(
                            LEFT + from as u32,
                            TOP + y0 as u32,
                            (to - from) as u32,
                            (y1 - y0) as u32,
                        );
                        g.fill(r, v);
                        from = to;
                    }
                }
                left -= 1;
            }
            self.drawn += 1;
        }
    }
}

kit::app!(Sstv, 16384);
