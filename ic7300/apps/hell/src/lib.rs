//! HELL: Feld Hell as a picture, the way a Hellschreiber printed it.
//!
//! Hell sends letters as dots, column by column; nothing decodes them, the
//! eye reads the paper. The crate `hell` turns the tone into columns of 14
//! dots, 17.5 a second. Here they run along three lines; each line shows a
//! column and most of the next copy of it, so that the letters stand whole
//! somewhere in it whatever the sender's start was.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use hell::picture::{Keying, PictureRx};
use hell::tall::TALL_ROWS;
use kit::card::{self, CardError};
use kit::gfx::{Rect, W};
use kit::{App, Clock, Ctl, Gfx, Text, RATE};

/// Dots across a column of sound, and columns in a line.
const PX: usize = 3;
const LINE: usize = W as usize / PX;
const LINES: usize = 3;
/// Slots shown of the endless copies of a column.
const SLOTS: usize = 24;
const LINE_H: usize = 2 * SLOTS + 4;
const TOP: u32 = 40;
/// Lines kept for the file: 2 minutes and 17 seconds.
const KEEP: usize = 15;
const COLS: usize = LINE * KEEP;
const GREYS: u8 = 8;

const TONE_MIN: i32 = 500;
const TONE_MAX: i32 = 2000;
const TONE_STEP: i32 = 20;

pub struct Hell {
    rx: Option<PictureRx>,
    tone: i32,
    auto: bool,
    next_file: i32,
    /// Columns since the last clear.
    n: usize,
    drawn: usize,
    cleared: bool,
    /// The number of the last file saved, until something changes.
    saved: Option<i32>,
    ink: [[u8; TALL_ROWS]; COLS],
    rows: [u8; 8 * W as usize],
}

/// Ink 0..=255 in a few steps, as grey on white paper.
fn grey(ink: u8) -> u8 {
    let step = 255 / (GREYS - 1);
    255 - (ink / 32) * step
}

impl Hell {
    fn listen(&mut self) {
        let mut rx = PictureRx::new(RATE, self.tone as f32, Keying::Tone);
        rx.set_auto(self.auto);
        self.rx = Some(rx);
    }

    fn turn(&mut self, c: &mut Ctl, by: i32) {
        self.tone = (self.tone + by).clamp(TONE_MIN, TONE_MAX);
        c.set(c"tone", self.tone);
        self.listen();
    }

    /// The columns seen so far, for tests: oldest first.
    pub fn columns(&self) -> impl Iterator<Item = &[u8; TALL_ROWS]> {
        let first = self.n.saturating_sub(COLS);
        (first..self.n).filter_map(|i| self.ink.get(i % COLS))
    }

    pub fn tone(&self) -> i32 {
        self.tone
    }

    /// Everything kept, as a grey BMP of 480 dots a row, upside down as BMPs
    /// are.
    fn write(&mut self, name: &str) -> Result<(), CardError> {
        let first = self.n.saturating_sub(COLS).next_multiple_of(LINE);
        let lines = (self.n - first).div_ceil(LINE);
        let high = lines * LINE_H;
        let (n, ink, rows) = (self.n, &self.ink, &mut self.rows);
        card::create(name, |put| {
            let bytes = high * W as usize;
            let mut h = [0u8; 54];
            let mut set = |at: usize, v: u32| {
                for (o, b) in h.iter_mut().skip(at).zip(v.to_le_bytes()) {
                    *o = b;
                }
            };
            set(0, 0x4D42);
            set(2, (54 + 1024 + bytes) as u32);
            set(10, 54 + 1024);
            set(14, 40);
            set(18, W);
            set(22, high as u32);
            set(26, 1 | 8 << 16);
            set(34, bytes as u32);
            if !put(&h) {
                return;
            }
            for k in 0..256u32 {
                if k % 64 == 0 {
                    let mut p = [0u8; 256];
                    for (j, o) in p.chunks_exact_mut(4).enumerate() {
                        o[..3].fill((k + j as u32) as u8);
                    }
                    if !put(&p) {
                        return;
                    }
                }
            }
            let mut full = 0;
            for y in (0..high).rev() {
                let (line, dy) = (y / LINE_H, y % LINE_H);
                let row = rows.iter_mut().skip(full * W as usize);
                for (x, o) in row.take(W as usize).enumerate() {
                    let i = first + line * LINE + x / PX;
                    let slot = dy / 2;
                    *o = if i < n && slot < SLOTS {
                        ink.get(i % COLS)
                            .and_then(|c| c.get(slot % TALL_ROWS))
                            .map_or(255, |&v| grey(v))
                    } else {
                        255
                    };
                }
                full += 1;
                if full == 8 || y == 0 {
                    if !put(rows.get(..full * W as usize).unwrap_or(&[])) {
                        return;
                    }
                    full = 0;
                }
            }
        })
    }

    fn save(&mut self, c: &mut Ctl) {
        if self.n == 0 {
            return;
        }
        let mut r = Err(CardError::Exists);
        for _ in 0..50 {
            let mut name = Text::<16>::new();
            name.put("SBXH").zeros(self.next_file as u32, 4).put(".BMP");
            let k = self.next_file;
            r = self.write(name.as_str());
            if r == Err(CardError::Missing) {
                break;
            }
            self.next_file = if k >= 9999 { 1 } else { k + 1 };
            c.set(c"next", self.next_file);
            if r.is_ok() {
                self.saved = Some(k);
            }
            if r != Err(CardError::Exists) {
                break;
            }
        }
        c.card(r);
    }

    fn paint(&self, g: &mut Gfx, i: usize) {
        let page = LINE * LINES;
        let (line, x) = (i % page / LINE, (i % LINE * PX) as u32);
        let y = TOP + (line * LINE_H) as u32;
        let Some(c) = self.ink.get(i % COLS) else {
            return;
        };
        let at = |s: usize| c.get(s % TALL_ROWS).map_or(255, |&v| grey(v));
        let mut from = 0;
        for s in 1..=SLOTS {
            if s < SLOTS && at(s) == at(from) {
                continue;
            }
            let v = at(from) as u32;
            let r = Rect::new(x, y + 2 * from as u32, PX as u32, 2 * (s - from) as u32);
            g.fill(r, 0xFF00_0000 | v << 16 | v << 8 | v);
            from = s;
        }
    }
}

impl App for Hell {
    const NAME: &'static str = "HELL";
    const HELP: &'static [&'static str] = &[
        "FELD HELL: LETTERS SENT AS DOTS.",
        "YOU READ THEM FROM THE PAPER.",
        "1 SET THE RADIO TO USB.",
        "2 TUNE A HELL SIGNAL (A RATTLING TONE,",
        "  OFTEN NEAR 14.063 OR 7.077) TO THE",
        "  TONE SHOWN, OR MOVE IT: TONE - AND +.",
        "AUTO STRAIGHTENS THE LETTERS.",
        "SHIFT MOVES THEM UP BY HAND.",
        "SAVE WRITES THE LAST 2 MINUTES TO THE",
        "CARD AS A PICTURE, SBXH0001.BMP AND ON.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 6;
    const STACK: u32 = 8192;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        // SAFETY: the memory is all zeros (the trait's promise), and zeros
        // are valid numbers, `false` and arrays of them; the two fields for
        // which that is not certain are written here.
        unsafe {
            let p = slot.as_mut_ptr();
            (&raw mut (*p).rx).write(None);
            (&raw mut (*p).saved).write(None);
            slot.assume_init_mut()
        }
    }

    fn start(&mut self, c: &mut Ctl) {
        self.tone = c.setting(c"tone").clamp(TONE_MIN, TONE_MAX);
        self.auto = c.setting(c"auto") != 0;
        self.next_file = c.setting(c"next").clamp(1, 9999);
        self.saved = None;
        self.listen();
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, _: &mut Ctl, _: u32, x: &[i16]) {
        let Some(rx) = self.rx.as_mut() else { return };
        let (n, ink, saved) = (&mut self.n, &mut self.ink, &mut self.saved);
        rx.push(x, &mut |c| {
            if let Some(o) = ink.get_mut(*n % COLS) {
                *o = *c;
            }
            *n += 1;
            *saved = None;
        });
    }

    fn second(&mut self, _: &mut Ctl, _: u32, _: &Clock) {}

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.turn(c, -TONE_STEP),
            1 => self.turn(c, TONE_STEP),
            2 => {
                if let Some(rx) = self.rx.as_mut() {
                    rx.slip_one();
                }
            }
            3 => {
                self.auto = !self.auto;
                c.set(c"auto", self.auto as i32);
                if let Some(rx) = self.rx.as_mut() {
                    rx.set_auto(self.auto);
                }
            }
            4 => {
                self.n = 0;
                self.drawn = 0;
                self.saved = None;
                self.cleared = true;
            }
            _ => self.save(c),
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        w.put(match i {
            0 => "TONE-",
            1 => "TONE+",
            2 => "SHIFT",
            3 => "AUTO",
            4 => "CLEAR",
            _ => "SAVE",
        });
        i == 3 && self.auto
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        if let Some(k) = self.saved {
            line.put("SAVED AS SBXH").zeros(k as u32, 4).put(".BMP");
            return;
        }
        line.put("TONE ").num(self.tone).put(" HZ   ");
        let on = self.rx.as_ref().is_some_and(|r| r.signal_present());
        line.put(if on {
            "PRINTING"
        } else {
            "WAITING FOR A SIGNAL"
        });
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        let page = LINE * LINES;
        if all || core::mem::take(&mut self.cleared) {
            for l in 0..LINES {
                let y = TOP + (l * LINE_H) as u32;
                g.fill(Rect::new(0, y, W, 2 * SLOTS as u32), 0xFFFF_FFFF);
            }
            self.drawn = self.n.saturating_sub(page - 2);
        }
        self.drawn = self.drawn.max(self.n.saturating_sub(page - 2));
        while self.drawn < self.n {
            self.paint(g, self.drawn);
            self.drawn += 1;
            // Two clean columns before the oldest: where the paper is now.
            let gap = self.drawn + 1;
            if gap >= page {
                let (line, x) = (gap % page / LINE, (gap % LINE * PX) as u32);
                let y = TOP + (line * LINE_H) as u32;
                g.fill(Rect::new(x, y, PX as u32, 2 * SLOTS as u32), 0xFFFF_FFFF);
            }
        }
    }
}

kit::app!(Hell, 32768);
