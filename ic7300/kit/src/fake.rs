//! A made-up radio for the host tests: the same calls as `sys`, on a
//! picture in memory, a clock that the test turns, and a card that can be
//! missing or full. One radio per test thread.
//!
//! The letters are the SDK's own 5x7 font (see kit/font/README.md), so a
//! saved page shows what the radio's screen would.

use crate::gfx::{H, W};
use std::cell::RefCell;
use std::collections::BTreeMap;
use std::ffi::{c_void, CStr, CString};

const FONT: &str = include_str!("../font/font5x7.txt");

#[derive(Clone, Copy, Default)]
pub struct RawClock {
    pub sec: u8,
    pub min: u8,
    pub hour: u8,
    pub day: u8,
    pub month: u8,
    pub year: u16,
}
pub type ThreadFn = extern "C" fn(*mut c_void);

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Card {
    Good,
    Missing,
    /// Room for this many more bytes.
    Room(usize),
}

/// The radio as a test sees and sets it.
pub struct Radio {
    pub pixels: Vec<u32>,
    /// Which text each pixel's letter cell belongs to (0: none).
    owner: Vec<u32>,
    texts: u32,
    /// Every text on the screen now or before, with its place.
    pub faults: Vec<String>,
    pub shown: bool,
    pub grabbed: bool,
    pub grabs: Vec<bool>,
    pub launcher: bool,
    pub epoch: u32,
    pub overlay_ok: bool,
    pub thread_ok: bool,
    pub stopping: bool,
    pub threads: u32,
    pub finger: Option<(u32, u32)>,
    pub freq: u32,
    pub tunes: Vec<u32>,
    pub clock: RawClock,
    pub card: Card,
    pub files: BTreeMap<String, Vec<u8>>,
    open: Vec<String>,
    pub most_open: usize,
    pub settings: BTreeMap<CString, i32>,
    pub saves: u32,
}

impl Radio {
    fn new() -> Self {
        Radio {
            pixels: vec![0; (W * H) as usize],
            owner: vec![0; (W * H) as usize],
            texts: 0,
            faults: vec![],
            shown: false,
            grabbed: false,
            grabs: vec![],
            launcher: false,
            epoch: 1,
            overlay_ok: true,
            thread_ok: true,
            stopping: false,
            threads: 0,
            finger: None,
            freq: 7_100_000,
            tunes: vec![],
            clock: RawClock {
                sec: 0,
                min: 0,
                hour: 12,
                day: 26,
                month: 12,
                year: 2026,
            },
            card: Card::Good,
            files: BTreeMap::new(),
            open: vec![],
            most_open: 0,
            settings: BTreeMap::new(),
            saves: 0,
        }
    }

    /// Turn the clock on by one second (within a day).
    pub fn next_second(&mut self) {
        let k = &mut self.clock;
        k.sec += 1;
        if k.sec == 60 {
            k.sec = 0;
            k.min += 1;
        }
        if k.min == 60 {
            k.min = 0;
            k.hour = (k.hour + 1) % 24;
        }
    }

    /// The picture as a PNG.
    pub fn png(&self) -> Vec<u8> {
        let mut raw = Vec::new();
        for row in self.pixels.chunks(W as usize) {
            raw.push(0);
            for &p in row {
                raw.extend([(p >> 16) as u8, (p >> 8) as u8, p as u8]);
            }
        }
        let mut z = vec![0x78, 0x01];
        let n = raw.chunks(65_535).count();
        for (i, c) in raw.chunks(65_535).enumerate() {
            z.push((i + 1 == n) as u8);
            z.extend((c.len() as u16).to_le_bytes());
            z.extend((!(c.len() as u16)).to_le_bytes());
            z.extend(c);
        }
        let (mut a, mut b) = (1u32, 0u32);
        for &x in &raw {
            a = (a + x as u32) % 65_521;
            b = (b + a) % 65_521;
        }
        z.extend((b << 16 | a).to_be_bytes());
        let mut out = b"\x89PNG\r\n\x1a\n".to_vec();
        let mut chunk = |name: &[u8], body: &[u8]| {
            out.extend((body.len() as u32).to_be_bytes());
            let all = [name, body].concat();
            let mut crc = !0u32;
            for &x in &all {
                crc ^= x as u32;
                for _ in 0..8 {
                    crc = crc >> 1 ^ (0xEDB8_8320 & (crc & 1).wrapping_neg());
                }
            }
            out.extend(&all);
            out.extend((!crc).to_be_bytes());
        };
        let mut head = vec![];
        head.extend(W.to_be_bytes());
        head.extend(H.to_be_bytes());
        head.extend([8, 2, 0, 0, 0]);
        chunk(b"IHDR", &head);
        chunk(b"IDAT", &z);
        chunk(b"IEND", &[]);
        out
    }
}

thread_local! {
    static RADIO: RefCell<Radio> = RefCell::new(Radio::new());
}

/// Look at the radio or change it.
pub fn with<R>(f: impl FnOnce(&mut Radio) -> R) -> R {
    RADIO.with(|r| f(&mut r.borrow_mut()))
}

/// The font's letters: 7 rows, bit 4 leftmost.
fn glyph(c: u8) -> [u8; 7] {
    let at = if (32..127).contains(&c) { c } else { b'?' } - 32;
    let line = FONT.lines().nth(at as usize).unwrap_or("");
    let mut g = [0; 7];
    for (o, h) in g.iter_mut().zip(line.split(' ')) {
        *o = u8::from_str_radix(h, 16).expect("the font file");
    }
    g
}

pub fn module_stopping() -> bool {
    with(|r| r.stopping)
}
pub fn launcher_open() -> bool {
    with(|r| r.launcher)
}
pub fn launcher_epoch() -> u32 {
    with(|r| r.epoch)
}
pub fn input_grab(on: bool) {
    with(|r| {
        r.grabbed = on;
        r.grabs.push(on);
    })
}
pub fn touch() -> Option<(u32, u32)> {
    with(|r| r.finger)
}
pub fn log(_: &CStr) {}
pub fn thread_start(_: ThreadFn, stack: u32) -> bool {
    assert!((1024..=65_536).contains(&stack));
    with(|r| {
        r.threads += r.thread_ok as u32;
        r.thread_ok
    })
}
pub fn sleep_ms(_: u32) {}
pub fn overlay_open() -> bool {
    with(|r| {
        if r.overlay_ok {
            r.pixels.fill(0);
            r.owner.fill(0);
        }
        r.overlay_ok
    })
}
pub fn overlay_show(on: bool) {
    with(|r| r.shown = on)
}
pub fn fill(x: u32, y: u32, w: u32, h: u32, argb: u32) {
    with(|r| {
        if x + w > W || y + h > H {
            r.faults
                .push(format!("box off the screen: {x},{y} {w}x{h}"));
            return;
        }
        for j in y..y + h {
            let at = (j * W) as usize;
            r.pixels[at + x as usize..at + (x + w) as usize].fill(argb);
            r.owner[at + x as usize..at + (x + w) as usize].fill(0);
        }
    })
}
pub fn text(x: u32, y: u32, s: &[u8], scale: u32, argb: u32) {
    with(|r| {
        assert_eq!(s.last(), Some(&0));
        assert!((1..=4).contains(&scale));
        let s = &s[..s.len() - 1];
        r.texts += 1;
        let me = r.texts;
        let name = String::from_utf8_lossy(s).into_owned();
        for (k, &c) in s.iter().enumerate() {
            let x0 = x + k as u32 * 6 * scale;
            for (j, row) in glyph(c).into_iter().enumerate() {
                for i in 0..5 {
                    for d in 0..scale * scale {
                        let (px, py) =
                            (x0 + i * scale + d % scale, y + j as u32 * scale + d / scale);
                        if px >= W || py >= H {
                            r.faults.push(format!("text off the screen: {name:?}"));
                            return;
                        }
                        let at = (py * W + px) as usize;
                        if r.owner[at] != 0 && r.owner[at] != me {
                            r.faults.push(format!("text over text: {name:?}"));
                            return;
                        }
                        r.owner[at] = me;
                        if row >> (4 - i) & 1 != 0 {
                            r.pixels[at] = argb;
                        }
                    }
                }
            }
        }
    })
}
pub fn clock() -> RawClock {
    with(|r| r.clock)
}
pub fn frequency() -> u32 {
    with(|r| r.freq)
}
pub fn tune(hz: u32) -> bool {
    with(|r| {
        let ok = (30_000..=74_800_000).contains(&hz);
        if ok {
            r.freq = hz;
            r.tunes.push(hz);
        }
        ok
    })
}
pub fn settings_load() {}
pub fn settings_save() -> bool {
    with(|r| {
        r.saves += 1;
        r.card == Card::Good
    })
}
pub fn setting(key: &CStr) -> i32 {
    with(|r| *r.settings.get(key).expect("a setting the test gave"))
}
pub fn setting_set(key: &CStr, value: &[u8]) -> bool {
    let v = std::str::from_utf8(&value[..value.len() - 1])
        .ok()
        .and_then(|t| t.parse().ok());
    with(|r| match (v, r.settings.get_mut(key)) {
        (Some(v), Some(s)) => {
            *s = v;
            true
        }
        _ => false,
    })
}
pub fn file_open(path: &[u8], mode: i32) -> i32 {
    let p = String::from_utf8_lossy(&path[..path.len() - 1]).into_owned();
    with(|r| {
        if r.card == Card::Missing || !p.starts_with("C:\\IC-705\\") {
            return -100;
        }
        match (mode, r.files.contains_key(&p)) {
            (1, false) => {
                r.files.insert(p.clone(), vec![]);
            }
            (2, true) => {}
            _ => return -4,
        }
        r.open.push(p);
        r.most_open = r.most_open.max(r.open.len());
        r.open.len() as i32 - 1
    })
}
pub fn file_write(h: i32, b: &[u8]) -> i32 {
    with(|r| {
        let n = match &mut r.card {
            Card::Good => b.len(),
            Card::Missing => return -5,
            Card::Room(left) => {
                let n = b.len().min(*left);
                *left -= n;
                n
            }
        };
        let name = r.open[h as usize].clone();
        r.files.get_mut(&name).expect("open").extend(&b[..n]);
        n as i32
    })
}
pub fn file_close(h: i32) -> i32 {
    with(|r| {
        assert_eq!(h as usize + 1, r.open.len(), "closed out of order");
        r.open.pop();
        0
    })
}
