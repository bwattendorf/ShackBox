//! Slow-scan TV: a picture in, audio out; audio in, the picture a line at a
//! time out. No allocation, and the decoder never holds the picture: each
//! finished line is handed over and the caller paints it.
//!
//! Modes: Martin M1, M2, M3 and M4, Scottie S1, S2, S3, S4 and DX, Robot 36
//! and 72, Wraase SC2-180, and PD50, PD90, PD120, PD160, PD180 and PD240.
//! Timings and VIS codes are from J. L. Barber N7CXI's "Proposal for SSTV
//! Mode Specifications" (the Dayton Paper, 2000), read 2026-12-17 (M1/M2/S1/
//! S2/DX/Robot/PD90/120/180) and 2026-12-22 (Wraase SC2-180 and PD50/160/240
//! from the same paper; M3/M4/S3/S4 are the half-height, 128-line versions of
//! M1/M2/S1/S2, their VIS codes and sizes from sstv.org.uk's spec sheet); the
//! colour formulas are ITU-R BT.601's (the paper's Appendix B uses the same
//! studio-range Y, R-Y, B-Y). See docs/PROVENANCE.md. **This decoder has not
//! been checked against a real SSTV station, recording or program**: the
//! encoder and decoder agree with each other and with these figures only.
//! (The firmware's own receiver, of the same figures, took part of one
//! Robot 36 picture from the ISS.)
//!
//! Every transmission: 1900 Hz leader (300 ms), 1200 Hz break (10 ms), 1900 Hz
//! leader (300 ms), then the VIS code in bits of 30 ms (start 1200 Hz, seven
//! data bits least significant first with 1100 Hz for 1 and 1300 Hz for 0,
//! an even parity bit, a stop bit at 1200 Hz). Then the first sync pulse and
//! the picture. A pixel is a tone from 1500 Hz (0) to 2300 Hz (255).
//!
//! Inside, a picture is a run of *segments*, each from the end of one sync
//! pulse to the end of the next (the last has no sync after it):
//! - Martin: porch 0.572 ms, G, B, R scans each followed by a 0.572 ms
//!   separator, all at 1500 Hz; sync 4.862 ms. Scans 146.432 (M1, M3),
//!   73.216 ms (M2, M4). 320 x 256 (M1, M2), 320 x 128 (M3, M4).
//! - Scottie: separator 1.5 ms, G scan, separator 1.5 ms, B scan, sync 9 ms,
//!   porch 1.5 ms, R scan. The first line has a 9 ms starting sync before it,
//!   so the red of line n comes after the sync that the green and blue of
//!   line n came before. Scans 138.240 (S1, S3), 88.064 (S2, S4),
//!   345.6 ms (DX). 320 x 256 (S1, S2, DX), 320 x 128 (S3, S4).
//! - Wraase SC2-180: porch 0.5 ms at 1500 Hz, then R, G, B scans of 235 ms
//!   (no separators between them); sync 5.5225 ms. 320 x 256.
//! - Robot 36: sync 9 ms, porch 3 ms at 1500 Hz, Y 88 ms, separator 4.5 ms
//!   (1500 Hz on even lines, 2300 Hz on odd), porch 1.5 ms at 1900 Hz, then
//!   R-Y (even lines) or B-Y (odd lines), 44 ms. 320 x 240; each colour
//!   difference serves two lines.
//! - Robot 72: sync 9 ms, porch 3 ms (1500 Hz), Y 138 ms, separator 4.5 ms
//!   (1500 Hz), porch 1.5 ms (1900 Hz), R-Y 69 ms, separator 4.5 ms (2300 Hz),
//!   porch 1.5 ms (1500 Hz), B-Y 69 ms. 320 x 240.
//! - PD: a pair of lines per sync: sync 20 ms, porch 2.08 ms (1500 Hz), Y of
//!   the first line, R-Y and B-Y of the pair, Y of the second line, all scans
//!   the same length: 91.520 (PD50, 320 x 256), 170.240 (PD90, 320 x 256),
//!   121.600 (PD120, 640 x 496), 195.584 (PD160, 512 x 400), 183.040
//!   (PD180, 640 x 496) and 244.480 ms (PD240, 640 x 496).
//!
//! Pictures cross this interface as R, G, B bytes, `Mode::width()` pixels a
//! line (960 bytes for the 320-wide modes, 1920 for PD120 and PD180).
#![cfg_attr(not(test), no_std)]

use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;

mod track;
use track::{sixteenths, Clock, VisWatch, Watch, KEEP};

/// Width of the Martin, Scottie, Robot and PD90 pictures.
pub const WIDTH: usize = 320;
/// Height of the Martin pictures.
pub const HEIGHT: usize = 256;
/// Bytes in a line of a 320-wide picture.
pub const LINE_BYTES: usize = WIDTH * 3;
/// The widest picture (PD120, PD180).
pub const MAX_WIDTH: usize = 640;
/// Bytes in the longest line.
pub const MAX_LINE_BYTES: usize = MAX_WIDTH * 3;
/// The tallest picture (PD120, PD180).
pub const MAX_HEIGHT: usize = 496;
/// Audio rate of the decoder.
pub const RX_RATE: u32 = 12_000;

const BIT_NS: u64 = 30_000_000;
const LEADER_NS: u64 = 300_000_000;
const BREAK_NS: u64 = 10_000_000;
const F_SYNC: f32 = 1200.0;
const F_BLACK: f32 = 1500.0;
const F_WHITE: f32 = 2300.0;
const F_LEADER: f32 = 1900.0;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Mode {
    M1,
    M2,
    S1,
    S2,
    SDX,
    R36,
    R72,
    PD90,
    PD120,
    PD180,
    M3,
    M4,
    S3,
    S4,
    SC2180,
    PD50,
    PD160,
    PD240,
}

/// Every mode, in the order of their codes (1..=18).
pub const ALL_MODES: [Mode; 18] = [
    Mode::M1,
    Mode::M2,
    Mode::S1,
    Mode::S2,
    Mode::SDX,
    Mode::R36,
    Mode::R72,
    Mode::PD90,
    Mode::PD120,
    Mode::PD180,
    Mode::M3,
    Mode::M4,
    Mode::S3,
    Mode::S4,
    Mode::SC2180,
    Mode::PD50,
    Mode::PD160,
    Mode::PD240,
];

/// How a mode lays out its colours.
#[derive(Clone, Copy, PartialEq, Eq)]
enum Family {
    Martin,
    Scottie,
    Robot36,
    Robot72,
    Pd,
    Wraase,
}

/// A colour component of a scan.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Comp {
    R,
    G,
    B,
    Y,
    Cr,
    Cb,
}

/// One part of a segment: a steady tone, or a scan of `comp` along picture
/// line `line` (with `pair`, the mean of lines `line` and `line + 1`) that
/// the decoder keeps in store `slot`.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Part {
    Tone {
        hz: u16,
        ns: u64,
    },
    Scan {
        comp: Comp,
        line: u16,
        pair: bool,
        slot: u8,
        ns: u64,
    },
}

impl Part {
    fn ns(self) -> u64 {
        match self {
            Part::Tone { ns, .. } | Part::Scan { ns, .. } => ns,
        }
    }
}

const MAX_PARTS: usize = 9;

/// The parts of one segment, from the end of a sync pulse to the end of the
/// next (or to the end of the picture for the last).
#[derive(Clone, Copy)]
struct Seg {
    parts: [Part; MAX_PARTS],
    n: usize,
}

impl Seg {
    const EMPTY: Seg = Seg {
        parts: [Part::Tone { hz: 0, ns: 0 }; MAX_PARTS],
        n: 0,
    };

    fn tone(&mut self, hz: u16, ns: u64) {
        self.push(Part::Tone { hz, ns });
    }
    fn scan(&mut self, comp: Comp, line: u16, pair: bool, slot: u8, ns: u64) {
        self.push(Part::Scan {
            comp,
            line,
            pair,
            slot,
            ns,
        });
    }
    fn push(&mut self, p: Part) {
        if let Some(slot) = self.parts.get_mut(self.n) {
            *slot = p;
            self.n += 1;
        }
    }
    fn parts(&self) -> &[Part] {
        &self.parts[..self.n]
    }
    fn total_ns(&self) -> u64 {
        self.parts().iter().map(|p| p.ns()).sum()
    }
}

impl Mode {
    pub fn vis(self) -> u8 {
        match self {
            Mode::M1 => 44,
            Mode::M2 => 40,
            Mode::S1 => 60,
            Mode::S2 => 56,
            Mode::SDX => 76,
            Mode::R36 => 8,
            Mode::R72 => 12,
            Mode::PD90 => 99,
            Mode::PD120 => 95,
            Mode::PD180 => 96,
            Mode::M3 => 36,
            Mode::M4 => 32,
            Mode::S3 => 52,
            Mode::S4 => 48,
            Mode::SC2180 => 55,
            Mode::PD50 => 93,
            Mode::PD160 => 98,
            Mode::PD240 => 97,
        }
    }
    pub fn from_vis(v: u8) -> Option<Mode> {
        ALL_MODES.iter().copied().find(|m| m.vis() == v)
    }
    /// The number this interface uses for the mode (1..=10).
    pub fn code(self) -> u8 {
        match self {
            Mode::M1 => 1,
            Mode::M2 => 2,
            Mode::S1 => 3,
            Mode::S2 => 4,
            Mode::SDX => 5,
            Mode::R36 => 6,
            Mode::R72 => 7,
            Mode::PD90 => 8,
            Mode::PD120 => 9,
            Mode::PD180 => 10,
            Mode::M3 => 11,
            Mode::M4 => 12,
            Mode::S3 => 13,
            Mode::S4 => 14,
            Mode::SC2180 => 15,
            Mode::PD50 => 16,
            Mode::PD160 => 17,
            Mode::PD240 => 18,
        }
    }
    pub fn from_code(c: u8) -> Option<Mode> {
        ALL_MODES.iter().copied().find(|m| m.code() == c)
    }
    pub fn name(self) -> &'static str {
        match self {
            Mode::M1 => "Martin M1",
            Mode::M2 => "Martin M2",
            Mode::S1 => "Scottie S1",
            Mode::S2 => "Scottie S2",
            Mode::SDX => "Scottie DX",
            Mode::R36 => "Robot 36",
            Mode::R72 => "Robot 72",
            Mode::PD90 => "PD90",
            Mode::PD120 => "PD120",
            Mode::PD180 => "PD180",
            Mode::M3 => "Martin M3",
            Mode::M4 => "Martin M4",
            Mode::S3 => "Scottie S3",
            Mode::S4 => "Scottie S4",
            Mode::SC2180 => "Wraase SC2-180",
            Mode::PD50 => "PD50",
            Mode::PD160 => "PD160",
            Mode::PD240 => "PD240",
        }
    }
    pub fn width(self) -> usize {
        match self {
            Mode::PD120 | Mode::PD180 | Mode::PD240 => 640,
            Mode::PD160 => 512,
            _ => 320,
        }
    }
    pub fn height(self) -> usize {
        match self {
            Mode::R36 | Mode::R72 => 240,
            Mode::PD120 | Mode::PD180 | Mode::PD240 => 496,
            Mode::PD160 => 400,
            Mode::M3 | Mode::M4 | Mode::S3 | Mode::S4 => 128,
            _ => 256,
        }
    }
    fn family(self) -> Family {
        match self {
            Mode::M1 | Mode::M2 | Mode::M3 | Mode::M4 => Family::Martin,
            Mode::S1 | Mode::S2 | Mode::SDX | Mode::S3 | Mode::S4 => Family::Scottie,
            Mode::R36 => Family::Robot36,
            Mode::R72 => Family::Robot72,
            Mode::PD90 | Mode::PD120 | Mode::PD180 | Mode::PD50 | Mode::PD160 | Mode::PD240 => {
                Family::Pd
            }
            Mode::SC2180 => Family::Wraase,
        }
    }
    /// Nanoseconds of the main scan (the colour scans, or Y in Robot).
    fn scan_ns(self) -> u64 {
        match self {
            Mode::M1 => 146_432_000,
            Mode::M2 => 73_216_000,
            Mode::S1 => 138_240_000,
            Mode::S2 => 88_064_000,
            Mode::SDX => 345_600_000,
            Mode::R36 => 88_000_000,
            Mode::R72 => 138_000_000,
            Mode::PD90 => 170_240_000,
            Mode::PD120 => 121_600_000,
            Mode::PD180 => 183_040_000,
            Mode::M3 => 146_432_000,
            Mode::M4 => 73_216_000,
            Mode::S3 => 138_240_000,
            Mode::S4 => 88_064_000,
            Mode::SC2180 => 235_000_000,
            Mode::PD50 => 91_520_000,
            Mode::PD160 => 195_584_000,
            Mode::PD240 => 244_480_000,
        }
    }
    fn sync_ns(self) -> u64 {
        match self.family() {
            Family::Martin => 4_862_000,
            Family::Scottie | Family::Robot36 | Family::Robot72 => 9_000_000,
            Family::Pd => 20_000_000,
            Family::Wraase => 5_522_500,
        }
    }
    /// Segments in a picture.
    fn segments(self) -> usize {
        match self.family() {
            Family::Martin | Family::Robot36 | Family::Robot72 | Family::Wraase => self.height(),
            Family::Scottie => self.height() + 1,
            Family::Pd => self.height() / 2,
        }
    }
    /// Frequency samples a decoder must keep for this mode: the VIS, or the
    /// longest segment plus the room to find the sync after it.
    fn rx_need(self) -> usize {
        let vis = ns_to_samples(10 * BIT_NS);
        (0..self.segments())
            .map(|k| ns_to_samples(self.segment(k).total_ns()) + GUARD)
            .fold(vis, usize::max)
    }

    /// The parts of segment `k`.
    fn segment(self, k: usize) -> Seg {
        let mut s = Seg::EMPTY;
        let last = k + 1 >= self.segments();
        let scan = self.scan_ns();
        let k16 = k as u16;
        match self.family() {
            Family::Martin => {
                const SEP: u64 = 572_000;
                s.tone(1500, SEP);
                s.scan(Comp::G, k16, false, 0, scan);
                s.tone(1500, SEP);
                s.scan(Comp::B, k16, false, 1, scan);
                s.tone(1500, SEP);
                s.scan(Comp::R, k16, false, 2, scan);
                s.tone(1500, SEP);
            }
            Family::Scottie => {
                const SEP: u64 = 1_500_000;
                if k > 0 {
                    s.tone(1500, SEP); // porch
                    s.scan(Comp::R, k16 - 1, false, 2, scan);
                }
                if !last {
                    s.tone(1500, SEP);
                    s.scan(Comp::G, k16, false, 3, scan);
                    s.tone(1500, SEP);
                    s.scan(Comp::B, k16, false, 4, scan);
                }
            }
            Family::Robot36 => {
                let even = k.is_multiple_of(2);
                s.tone(1500, 3_000_000);
                s.scan(Comp::Y, k16, false, if even { 0 } else { 2 }, scan);
                s.tone(if even { 1500 } else { 2300 }, 4_500_000);
                s.tone(1900, 1_500_000);
                if even {
                    s.scan(Comp::Cr, k16, true, 1, scan / 2);
                } else {
                    s.scan(Comp::Cb, k16 - 1, true, 3, scan / 2);
                }
            }
            Family::Robot72 => {
                s.tone(1500, 3_000_000);
                s.scan(Comp::Y, k16, false, 0, scan);
                s.tone(1500, 4_500_000);
                s.tone(1900, 1_500_000);
                s.scan(Comp::Cr, k16, false, 1, scan / 2);
                s.tone(2300, 4_500_000);
                s.tone(1500, 1_500_000);
                s.scan(Comp::Cb, k16, false, 2, scan / 2);
            }
            Family::Pd => {
                let y = 2 * k16;
                s.tone(1500, 2_080_000);
                s.scan(Comp::Y, y, false, 0, scan);
                s.scan(Comp::Cr, y, true, 1, scan);
                s.scan(Comp::Cb, y, true, 2, scan);
                s.scan(Comp::Y, y + 1, false, 3, scan);
            }
            Family::Wraase => {
                const PORCH: u64 = 500_000;
                s.tone(1500, PORCH);
                s.scan(Comp::R, k16, false, 0, scan);
                s.scan(Comp::G, k16, false, 1, scan);
                s.scan(Comp::B, k16, false, 2, scan);
            }
        }
        if !last {
            s.tone(1200, self.sync_ns());
        }
        s
    }
    /// Nanoseconds of one line (a pair of lines in PD), sync to sync.
    pub fn line_ns(self) -> u64 {
        self.segment(1).total_ns()
    }
    /// Nanoseconds from the end of the VIS code to the end of the picture.
    pub fn picture_ns(self) -> u64 {
        self.sync_ns()
            + (0..self.segments())
                .map(|k| self.segment(k).total_ns())
                .sum::<u64>()
    }
    /// Seconds a whole picture takes (for a progress bar).
    pub fn picture_seconds(self) -> u32 {
        (self.picture_ns() / 1_000_000_000) as u32 + 1
    }
}

/// The value 0..255 of a colour component of an R, G, B pixel. Y, R-Y and
/// B-Y are ITU-R BT.601's studio range (Y 16..235, the others 16..240).
fn comp_of(px: &[u8], c: Comp) -> f32 {
    let (r, g, b) = match px {
        [r, g, b, ..] => (f32::from(*r), f32::from(*g), f32::from(*b)),
        _ => return 0.0,
    };
    match c {
        Comp::R => r,
        Comp::G => g,
        Comp::B => b,
        Comp::Y => 16.0 + (65.738 * r + 129.057 * g + 25.064 * b) / 256.0,
        Comp::Cb => 128.0 + (-37.945 * r - 74.494 * g + 112.439 * b) / 256.0,
        Comp::Cr => 128.0 + (112.439 * r - 94.154 * g - 18.285 * b) / 256.0,
    }
}

/// R, G, B from Y, R-Y (Cr) and B-Y (Cb), BT.601 studio range.
pub fn ycc_to_rgb(y: u8, cr: u8, cb: u8) -> [u8; 3] {
    let y = 1.164_383 * (f32::from(y) - 16.0);
    let cr = f32::from(cr) - 128.0;
    let cb = f32::from(cb) - 128.0;
    let r = y + 1.596_027 * cr;
    let g = y - 0.391_762 * cb - 0.812_968 * cr;
    let b = y + 2.017_232 * cb;
    let q = |v: f32| (v + 0.5).clamp(0.0, 255.0) as u8;
    [q(r), q(g), q(b)]
}

/// Y, R-Y and B-Y of an R, G, B pixel (rounded), for tests and callers.
pub fn rgb_to_ycc(rgb: [u8; 3]) -> [u8; 3] {
    let q = |v: f32| (v + 0.5).clamp(0.0, 255.0) as u8;
    [
        q(comp_of(&rgb, Comp::Y)),
        q(comp_of(&rgb, Comp::Cr)),
        q(comp_of(&rgb, Comp::Cb)),
    ]
}

/// Where the encoder gets its picture.
pub trait Image {
    /// Fill `rgb` (`width * 3` bytes) with line `y` of the picture: pixels of
    /// R, G, B.
    fn line(&mut self, y: usize, rgb: &mut [u8]);
}

// ---------------------------------------------------------------------------
// Encoder
// ---------------------------------------------------------------------------

/// The tones to send: audio samples at `rate`, a whole picture.
pub struct Encoder {
    mode: Mode,
    rate: u32,
    n: u64,
    phase: f64,
    cache: [[u8; MAX_LINE_BYTES]; 2],
    cached: [usize; 2],
    victim: usize,
    vis_bits: [bool; 10],
    /// The segment being sent, where it starts (ns after the first sync's
    /// end) and its parts.
    seg: usize,
    seg_start: u64,
    cur: Seg,
}

impl Encoder {
    pub const fn new() -> Self {
        Encoder {
            mode: Mode::M1,
            rate: 24_000,
            n: 0,
            phase: 0.0,
            cache: [[0; MAX_LINE_BYTES]; 2],
            cached: [usize::MAX; 2],
            victim: 0,
            vis_bits: [false; 10],
            seg: 0,
            seg_start: 0,
            cur: Seg::EMPTY,
        }
    }

    /// Start a picture. `rate` is the sample rate of the audio (8000 to 48000).
    pub fn start(&mut self, mode: Mode, rate: u32) -> bool {
        if !(8_000..=48_000).contains(&rate) {
            return false;
        }
        self.mode = mode;
        self.rate = rate;
        self.n = 0;
        self.phase = 0.0;
        self.cached = [usize::MAX; 2];
        self.seg = 0;
        self.seg_start = 0;
        self.cur = mode.segment(0);
        let v = mode.vis();
        let mut ones = 0;
        for k in 0..7 {
            let bit = (v >> k) & 1 == 1;
            self.vis_bits[k] = bit;
            ones += bit as u32;
        }
        self.vis_bits[7] = ones % 2 == 1; // even parity
        true
    }

    /// Which cache entry holds line `y`, loading it if needed but never into
    /// entry `keep`.
    fn load(&mut self, img: &mut impl Image, y: usize, keep: Option<usize>) -> usize {
        if let Some(i) = self.cached.iter().position(|&c| c == y) {
            return i;
        }
        let v = match keep {
            Some(0) => 1,
            Some(_) => 0,
            None => {
                self.victim ^= 1;
                self.victim
            }
        };
        let w = self.mode.width() * 3;
        img.line(y, &mut self.cache[v][..w]);
        self.cached[v] = y;
        v
    }

    fn pixel(&mut self, img: &mut impl Image, comp: Comp, line: u16, pair: bool, p: usize) -> f32 {
        let a = self.load(img, usize::from(line), None);
        let va = comp_of(&self.cache[a][p * 3..], comp);
        if pair {
            let b = self.load(img, usize::from(line) + 1, Some(a));
            (va + comp_of(&self.cache[b][p * 3..], comp)) / 2.0
        } else {
            va
        }
    }

    /// The tone at a time since the start, or `None` past the end.
    fn tone(&mut self, t: u64, img: &mut impl Image) -> Option<f32> {
        // Preamble.
        let mut at = 0u64;
        if t < at + LEADER_NS {
            return Some(F_LEADER);
        }
        at += LEADER_NS;
        if t < at + BREAK_NS {
            return Some(F_SYNC);
        }
        at += BREAK_NS;
        if t < at + LEADER_NS {
            return Some(F_LEADER);
        }
        at += LEADER_NS;
        // Start bit, 8 bits (7 data and parity), stop bit: 10 slots.
        if t < at + 10 * BIT_NS {
            let slot = ((t - at) / BIT_NS) as usize;
            return Some(match slot {
                0 | 9 => F_SYNC,
                k => {
                    if self.vis_bits[k - 1] {
                        1100.0
                    } else {
                        1300.0
                    }
                }
            });
        }
        at += 10 * BIT_NS;
        // The first sync pulse.
        let sync = self.mode.sync_ns();
        if t < at + sync {
            return Some(F_SYNC);
        }
        at += sync;
        let ti = t - at;
        while ti >= self.seg_start + self.cur.total_ns() {
            if self.seg + 1 >= self.mode.segments() {
                return None;
            }
            self.seg_start += self.cur.total_ns();
            self.seg += 1;
            self.cur = self.mode.segment(self.seg);
        }
        let mut off = ti - self.seg_start;
        let w = self.mode.width();
        let cur = self.cur;
        for part in cur.parts() {
            let ns = part.ns();
            if off >= ns {
                off -= ns;
                continue;
            }
            return Some(match *part {
                Part::Tone { hz, .. } => f32::from(hz),
                Part::Scan {
                    comp,
                    line,
                    pair,
                    ns,
                    ..
                } => {
                    let p = ((off * w as u64 / ns) as usize).min(w - 1);
                    let v = self.pixel(img, comp, line, pair, p).clamp(0.0, 255.0);
                    F_BLACK + (F_WHITE - F_BLACK) * v / 255.0
                }
            });
        }
        None
    }

    /// The tone of the next sample, Hz, moving on by one sample; `None`
    /// when the picture is done.
    fn step(&mut self, img: &mut impl Image) -> Option<f32> {
        let t = self.n * 1_000_000_000 / u64::from(self.rate);
        let f = self.tone(t, img)?;
        self.n += 1;
        self.phase += core::f64::consts::TAU * f64::from(f) / f64::from(self.rate);
        if self.phase > core::f64::consts::TAU {
            self.phase -= core::f64::consts::TAU;
        }
        Some(f)
    }

    /// The next audio sample, or `None` when the picture is done.
    pub fn next_sample(&mut self, img: &mut impl Image) -> Option<i16> {
        self.step(img)?;
        Some((8000.0 * libm::sin(self.phase)) as i16)
    }

    /// The next sample as a frequency for Open705's transmit path, or
    /// `None` when the picture is done: Q15 of 4000 Hz (8.192 units a
    /// hertz), the tone the audio would have at this sample (1100 to
    /// 2300 Hz, so 9011 to 18842 units). Start the picture at 24000, the
    /// rate the SHARC's digital-mode FM modulator takes. SSTV is
    /// constant-envelope FM, so in USB a carrier at dial + this frequency
    /// is the same signal as the audio tone: no SSB audio path is needed.
    ///
    /// Use either this or [`Encoder::next_sample`] for a picture, not both
    /// (each moves on by a sample). Samples only: nothing here keys a
    /// radio; the firmware's transmit check (Transmit OFF by default, the
    /// power ceiling, the SWR trip, the watchdog) decides whether they go
    /// out. Not tried on a radio or against another SSTV program.
    pub fn next_freq_q15(&mut self, img: &mut impl Image) -> Option<i16> {
        let f = self.step(img)?;
        Some(libm::roundf(f * (32_768.0 / 4_000.0)) as i16)
    }

    /// Seconds sent so far.
    pub fn seconds(&self) -> u32 {
        (self.n / u64::from(self.rate)) as u32
    }

    pub fn mode(&self) -> Mode {
        self.mode
    }
}

impl Default for Encoder {
    fn default() -> Self {
        Self::new()
    }
}

// ---------------------------------------------------------------------------
// Decoder
// ---------------------------------------------------------------------------

/// What the decoder reports.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Event<'a> {
    /// A picture of this mode begins: the VIS code was read, or its syncs
    /// were recognised (`SizedDecoder::joined`).
    Start(Mode),
    /// Line `y` of the picture, `Mode::width()` pixels of R, G, B. Lines
    /// come in order; in Scottie a line is complete only after the next sync.
    Line { y: u16, rgb: &'a [u8] },
    /// The picture's length is over. Lines of a fade are in it, drawn from
    /// what was heard at their time.
    End,
    /// The signal went and nothing of it came back before the picture's
    /// length was over, or there never was more than the VIS code, or a new
    /// picture began and cut this one short.
    Lost,
}

/// Samples of frequency kept by [`Decoder`]: the longest segment (Scottie
/// DX, 1050.3 ms) plus room to find the next sync.
pub const FULL_BUF: usize = 12_800;
/// Samples of frequency kept by [`SmallDecoder`]: a Martin M1 segment
/// (446.4 ms) plus room to find the next sync, as before the other modes came.
pub const SMALL_BUF: usize = 5_600;
/// Samples past a segment's end at most, to find a sync that comes late.
const GUARD: usize = 150;
/// A sync is looked for this far before and after its place, until the line
/// clock is trained (then `Clock::spread`), samples.
const EARLY: i64 = 80;
const LATE: i64 = 54;
/// Lines running without sync: the signal is gone.
const LOST_AFTER: u8 = 4;
/// Syncs running in their place after that: it is back.
const BACK_AFTER: u16 = 4;
/// Samples at the end of a scan spoilt by a sync pulse right after it.
const SYNC_BLUR: usize = 6;
/// Signal power under which the frequency is not trusted (and held).
const MIN_POWER: f32 = 1e-4;

#[derive(Clone, Copy, PartialEq, Eq)]
enum State {
    /// Looking for a leader.
    Search,
    /// Leader heard; waiting for the start bit.
    Leader,
    /// Collecting the VIS bits.
    Vis,
    /// The stop bit and first sync are going by: waiting for the sync's end.
    FirstSync,
    /// Collecting the lines.
    Image,
}

/// The decoder with room for every mode (see [`SizedDecoder`]).
pub type Decoder = SizedDecoder<FULL_BUF, MAX_WIDTH>;

/// A decoder less than half the size of [`Decoder`], with room for the
/// 320-pixel modes whose segments fit `SMALL_BUF` samples: Martin M1 and M2,
/// Scottie S1 and S2, Robot 36 and 72. Scottie DX and the PD modes never
/// start a picture in it.
pub type SmallDecoder = SizedDecoder<SMALL_BUF, WIDTH>;

/// The streaming decoder, keeping up to `BUF` samples of frequency and lines
/// up to `W` pixels wide. Only a mode that fits (see `fits`) starts a
/// picture; for those it behaves exactly as [`Decoder`].
///
/// The work is done by one copy of the code for every size (`Dec<dyn
/// Bufs>`, the buffers reached through the store), so a program using two
/// sizes does not carry the decoder twice.
pub struct SizedDecoder<const BUF: usize, const W: usize>(Dec<Store<BUF, W>>);

/// The buffers of a decoder of one size.
struct Store<const BUF: usize, const W: usize> {
    /// Frequency samples (Hz minus 1700) since the start of a VIS, or of the
    /// current line in the image state.
    buf: [i16; BUF],
    /// The scans read so far (see `Part::Scan::slot`), and the line handed over.
    comp: [[u8; W]; 5],
    rgb: [[u8; 3]; W],
}

/// A store of any size, as the decoder's code sees it. `comp` is the five
/// scan stores one after another, `width()` bytes each.
trait Bufs {
    fn buf(&self) -> &[i16];
    fn buf_mut(&mut self) -> &mut [i16];
    fn width(&self) -> usize;
    fn comp(&mut self) -> &mut [u8];
    fn comp_rgb(&mut self) -> (&[u8], &mut [u8]);
}

impl<const BUF: usize, const W: usize> Bufs for Store<BUF, W> {
    fn buf(&self) -> &[i16] {
        &self.buf
    }
    fn buf_mut(&mut self) -> &mut [i16] {
        &mut self.buf
    }
    fn width(&self) -> usize {
        W
    }
    fn comp(&mut self) -> &mut [u8] {
        self.comp.as_flattened_mut()
    }
    fn comp_rgb(&mut self) -> (&[u8], &mut [u8]) {
        (self.comp.as_flattened(), self.rgb.as_flattened_mut())
    }
}

/// The decoder's state other than its buffers.
#[derive(Clone, Copy)]
struct Head {
    // Demodulator.
    c: f32,
    s: f32,
    i1: f32,
    q1: f32,
    hist: [f32; HILBERT],
    pi: f32,
    pq: f32,
    last_f: f32,
    // Sequencer.
    state: State,
    /// Frequency samples in the store's `buf`.
    have: usize,
    leader_run: u32,
    sync_run: u32,
    mode: Mode,
    /// Modes that may start a picture, one bit per code (bit 0 = code 1).
    enabled: u32,
    /// The next line to hand over, and the segment being collected.
    y: u16,
    seg: u16,
    cur: Seg,
    cur_len: usize,
    cur_need: usize,
    missed: u8,
    /// Samples in since the start, and where the store's first one is.
    n: i64,
    base: i64,
    /// Samples still to drop before segment 0 (a picture joined late).
    skip: usize,
    /// Where segment 0 began; the time from there to the next sync's end, ns.
    t0: i64,
    nom: i64,
    clock: Clock,
    watch: Watch,
    vis: VisWatch,
    gone: bool,
    resumed: bool,
    joined: bool,
    /// Tuning error in Hz measured on the sync tone.
    offset: f32,
    /// Smoothed and previous raw frequency, for the states that look for tones.
    fa: f32,
    prev: [f32; 2],
}

/// The decoder's state, and its buffers (`store`, last so that a
/// `&mut Dec<Store<..>>` becomes a `&mut Dec<dyn Bufs>`).
struct Dec<S: ?Sized> {
    h: Head,
    store: S,
}

/// True if `mode`'s pictures fit buffers of `buf` samples and `w` pixels.
fn fits_in(mode: Mode, buf: usize, w: usize) -> bool {
    mode.width() <= w && mode.rx_need() <= buf
}

/// The modes that fit, one bit per code.
fn fitting_in(buf: usize, w: usize) -> u32 {
    ALL_MODES
        .iter()
        .filter(|m| fits_in(**m, buf, w))
        .fold(0, |a, m| a | 1 << (m.code() - 1))
}

/// Every mode enabled.
pub const ALL_MODES_MASK: u32 = (1 << ALL_MODES.len()) - 1;

const FC: f32 = 1700.0;
/// Taps of the Hilbert filter (odd), and the magnitudes of its odd taps,
/// 2/(pi n) under a Hamming window, for n = 1, 3, 5, ...
const HILBERT: usize = 31;
const HILBERT_TAPS: [f32; 8] = hilbert_taps();

const fn hilbert_taps() -> [f32; 8] {
    // Computed once here with a series for cos, so that it is a constant.
    let mut t = [0.0f32; 8];
    let mut j = 0;
    while j < 8 {
        let n = (2 * j + 1) as f64;
        let x = core::f64::consts::PI * n / 16.0; // Hamming: 0.54 + 0.46 cos(pi n / 16)
                                                  // cos by Taylor series after reducing the argument to -pi..pi.
        let mut a = x;
        while a > core::f64::consts::PI {
            a -= 2.0 * core::f64::consts::PI;
        }
        let a2 = a * a;
        let mut term = 1.0;
        let mut sum = 1.0;
        let mut k = 1;
        while k < 14 {
            term *= -a2 / ((2 * k - 1) as f64 * (2 * k) as f64);
            sum += term;
            k += 1;
        }
        let w = 0.54 + 0.46 * sum;
        t[j] = (2.0 / (core::f64::consts::PI * n) * w) as f32;
        j += 1;
    }
    t
}

impl<const BUF: usize, const W: usize> Default for SizedDecoder<BUF, W> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const BUF: usize, const W: usize> SizedDecoder<BUF, W> {
    const HEAD: Head = Head {
        c: 1.0,
        s: 0.0,
        i1: 0.0,
        q1: 0.0,
        hist: [0.0; HILBERT],
        pi: 0.0,
        pq: 0.0,
        last_f: 0.0,
        state: State::Search,
        have: 0,
        leader_run: 0,
        sync_run: 0,
        mode: Mode::M1,
        enabled: ALL_MODES_MASK,
        y: 0,
        seg: 0,
        cur: Seg::EMPTY,
        cur_len: 0,
        cur_need: 0,
        missed: 0,
        n: 0,
        base: 0,
        skip: 0,
        t0: 0,
        nom: 0,
        clock: Clock::NEW,
        watch: Watch::NEW,
        vis: VisWatch::NEW,
        gone: false,
        resumed: false,
        joined: false,
        offset: 0.0,
        fa: 0.0,
        prev: [0.0; 2],
    };

    pub const fn new() -> Self {
        SizedDecoder(Dec {
            h: Self::HEAD,
            store: Store {
                buf: [0; BUF],
                comp: [[0; W]; 5],
                rgb: [[0; 3]; W],
            },
        })
    }

    /// Make a decoder in `slot` as `new` does, without building it on the
    /// stack first (the full one is about 31 kB, more than a small task's
    /// stack).
    pub fn init_in(slot: &mut MaybeUninit<Self>) -> &mut Self {
        let p = slot.as_mut_ptr();
        // SAFETY: `p` is valid for writes; the head is written whole and the
        // store, integers only, set to all zero bytes, as `new` makes it.
        unsafe {
            addr_of_mut!((*p).0.h).write(Self::HEAD);
            addr_of_mut!((*p).0.store).write_bytes(0, 1);
            slot.assume_init_mut()
        }
    }

    /// Choose the modes that may start a picture: bit `code - 1` for each
    /// (see `Mode::code`). Others' VIS codes are ignored. All by default.
    /// Modes that do not fit this decoder (see `fits`) stay off.
    pub fn set_modes(&mut self, mask: u32) {
        self.0.h.enabled = mask & Self::fitting();
    }

    pub fn modes(&self) -> u32 {
        self.dec().modes()
    }

    /// True if `mode`'s pictures fit: lines at most `W` pixels, and the VIS
    /// and every segment (with the room to find the next sync) within `BUF`
    /// samples.
    pub fn fits(mode: Mode) -> bool {
        fits_in(mode, BUF, W)
    }

    /// The modes that fit, one bit per code as in `set_modes`.
    pub fn fitting() -> u32 {
        fitting_in(BUF, W)
    }

    /// Forget any picture in progress and look for a new one.
    pub fn reset(&mut self) {
        self.dec_mut().reset();
        self.0.h.watch.forget();
    }

    /// The picture (the last one, if none is on) was joined late: started by
    /// its syncs, its VIS not heard. Its line 0 is the first line received;
    /// which line of the sender's that was cannot be known.
    pub fn joined(&self) -> bool {
        self.0.h.joined
    }

    /// The signal of the picture went for several lines and came back.
    pub fn resumed(&self) -> bool {
        self.0.h.resumed
    }

    /// The signal of the picture is gone now (or was at its end).
    pub fn gone(&self) -> bool {
        self.0.h.gone
    }

    /// A picture is on, and its last two syncs or more were not found.
    pub fn missing(&self) -> bool {
        self.busy() && self.0.h.missed >= 2
    }

    /// True while a picture is being received.
    pub fn busy(&self) -> bool {
        self.dec().busy()
    }

    pub fn mode(&self) -> Mode {
        self.0.h.mode
    }

    /// The tuning error measured on the sync tone, in tenths of a Hz.
    pub fn tuning_dhz(&self) -> i32 {
        (self.0.h.offset * 10.0) as i32
    }

    /// The line the next event will be about.
    pub fn line(&self) -> u16 {
        self.0.h.y
    }

    /// Feed audio at 12 kHz.
    pub fn push<F: FnMut(Event)>(&mut self, x: &[i16], mut out: F) {
        self.dec_mut().push(x, &mut out)
    }

    /// The state with the store of any size: the code below is shared.
    fn dec(&self) -> &Dec<dyn Bufs> {
        &self.0
    }

    fn dec_mut(&mut self) -> &mut Dec<dyn Bufs> {
        &mut self.0
    }
}

impl Dec<dyn Bufs> {
    fn modes(&self) -> u32 {
        self.h.enabled & fitting_in(self.store.buf().len(), self.store.width())
    }

    fn begin_segment(&mut self, k: u16) {
        self.h.seg = k;
        self.h.cur = self.h.mode.segment(usize::from(k));
        let total = ns_to_samples(self.h.cur.total_ns());
        let last = usize::from(k) + 1 >= self.h.mode.segments();
        if k == 0 {
            self.h.nom = 0;
        }
        self.h.nom += self.h.cur.total_ns() as i64;
        // Where the line clock has the next sync's end, and how much later
        // it may be.
        let place = self.h.t0 - self.h.base
            + (sixteenths(self.h.nom) + self.h.clock.at(i64::from(k) + 1) + 8).div_euclid(16);
        let room = self.store.buf().len() as i64;
        self.h.cur_len = place.clamp(EARLY + 42, room - LATE - 16) as usize;
        // The last has no sync after it to wait for.
        self.h.cur_need = if last {
            total
        } else {
            let late = self.reach().1;
            (self.h.cur_len + late as usize + 16).min(room as usize)
        };
    }

    /// How far before and after its place the next sync's end is looked for.
    fn reach(&self) -> (i64, i64) {
        let x = i64::from(self.h.seg) + 1;
        let c = &self.h.clock;
        let room = self.store.buf().len() as i64 - self.h.cur_len as i64 - 16;
        let (early, late) = if c.trained() {
            (c.spread(x), c.spread(x))
        } else if c.locked() {
            // Two clocks up to 300 ppm apart.
            let more = c.since(x) * ns_to_samples(self.h.mode.line_ns()) as i64 * 3 / 10_000;
            (EARLY + more, LATE + more)
        } else {
            (EARLY, LATE)
        };
        let top = (GUARD as i64 - 16).min(room).max(0);
        (early.min(GUARD as i64), late.min(top))
    }

    /// The picture `mode` begins: segment 0 is at sample `at`.
    fn prepare(&mut self, mode: Mode, offset: f32) {
        self.h.mode = mode;
        self.h.y = 0;
        self.h.missed = 0;
        self.h.offset = offset;
        self.h.have = 0;
        self.h.skip = 0;
        self.h.clock = Clock::NEW;
        self.h.vis = VisWatch::NEW;
        self.h.gone = false;
        self.h.resumed = false;
        self.h.joined = false;
    }

    /// A picture on is over, as a new one begins.
    fn cut_short(&mut self, out: &mut dyn FnMut(Event)) {
        if self.h.state == State::Image {
            out(if self.h.joined {
                Event::End
            } else {
                Event::Lost
            });
        }
    }

    /// The syncs just heard are a picture's that is on its way: take it
    /// from its next whole line (Robot 36: its next even line).
    fn join(&mut self, out: &mut dyn FnMut(Event)) {
        let Some(f) = self.h.watch.found(self.modes()) else {
            return;
        };
        self.cut_short(out);
        self.prepare(f.mode, f.off);
        self.h.joined = true;
        self.h.state = State::Image;
        let line = f.mode.line_ns();
        // Scottie's first segment begins after the red that ends the line.
        let skip_ns = if f.mode.family() == Family::Scottie {
            line - f.mode.segment(0).total_ns()
        } else if f.odd {
            line
        } else {
            0
        };
        let skip = ns_to_samples(skip_ns);
        self.h.t0 = f.end + skip as i64;
        self.h.base = self.h.t0;
        for i in (0..f.n).rev() {
            let nominal = sixteenths(-((i as u64 * line + skip_ns) as i64));
            let y = (self.h.watch.end_of(i) - self.h.t0) * 16 - nominal;
            self.h.clock.add(-(i as i64) - i64::from(f.odd), y);
        }
        self.begin_segment(0);
        // The samples since that sync's end: to drop, or the line's first.
        let since = (self.h.n - 1 - f.end) as usize;
        self.h.skip = skip.saturating_sub(since);
        if skip == 0 {
            for k in 0..since.min(KEEP) {
                let v = self.h.watch.f[(f.end + k as i64) as usize % KEEP];
                self.put(v);
            }
        }
        self.h.watch.forget();
        out(Event::Start(f.mode));
    }

    fn reset(&mut self) {
        self.h.state = State::Search;
        self.h.have = 0;
        self.h.leader_run = 0;
        self.h.sync_run = 0;
    }

    fn busy(&self) -> bool {
        matches!(self.h.state, State::Vis | State::FirstSync | State::Image)
    }

    /// Instantaneous frequency of the audio, Hz. The analytic signal is made
    /// with a 31-tap Hilbert filter (a real mixer leaves an image that makes
    /// the estimate ripple by hundreds of Hz), mixed down by `FC`, lightly
    /// low-passed, and the angle between successive samples is the frequency.
    fn demod(&mut self, x: i16) -> f32 {
        const A: f32 = 0.6;
        const W: f32 = core::f32::consts::TAU * FC / RX_RATE as f32;
        let v = f32::from(x) / 32768.0;
        self.h.hist.copy_within(0..HILBERT - 1, 1);
        self.h.hist[0] = v;
        // hist[k] is the sample k ago. The imaginary part is the Hilbert
        // transform at the centre tap; the real part is that same sample.
        let mut h = 0.0;
        for k in (0..HILBERT).step_by(2) {
            let n = k as i32 - (HILBERT as i32 - 1) / 2;
            h += HILBERT_TAPS[(n.unsigned_abs() as usize - 1) / 2]
                * if n > 0 { 1.0 } else { -1.0 }
                * self.h.hist[k];
        }
        let re = self.h.hist[(HILBERT - 1) / 2];
        // Mix down: (re + j h) * e^{-jwt}.
        let (c, sn) = (self.h.c, self.h.s);
        let (mi, mq) = (re * c + h * sn, h * c - re * sn);
        let nc = c * libm::cosf(W) - sn * libm::sinf(W);
        self.h.s = sn * libm::cosf(W) + c * libm::sinf(W);
        self.h.c = nc;
        let r = 1.5 - 0.5 * (self.h.c * self.h.c + self.h.s * self.h.s);
        self.h.c *= r;
        self.h.s *= r;
        self.h.i1 += (mi - self.h.i1) * A;
        self.h.q1 += (mq - self.h.q1) * A;
        let (i, q) = (self.h.i1, self.h.q1);
        let p = i * i + q * q;
        let f = if p < MIN_POWER * MIN_POWER {
            self.h.last_f
        } else {
            let re = i * self.h.pi + q * self.h.pq;
            let im = q * self.h.pi - i * self.h.pq;
            FC + libm::atan2f(im, re) * RX_RATE as f32 / core::f32::consts::TAU
        };
        self.h.pi = i;
        self.h.pq = q;
        self.h.last_f = f;
        f
    }

    fn push(&mut self, x: &[i16], out: &mut dyn FnMut(Event)) {
        for &s in x {
            let f = self.demod(s);
            self.step(f, out);
        }
    }

    fn put(&mut self, f: f32) -> bool {
        let have = self.h.have;
        match self.store.buf_mut().get_mut(have) {
            Some(b) => {
                *b = (f - FC).clamp(-1500.0, 1500.0) as i16;
                self.h.have += 1;
                true
            }
            None => false,
        }
    }

    fn at(&self, i: usize) -> f32 {
        f32::from(self.store.buf()[i]) + FC
    }

    fn step(&mut self, f: f32, out: &mut dyn FnMut(Event)) {
        // Noise makes the raw frequency jump by hundreds of Hz: the states that
        // look for tones use a smoothed value (a delay of about two samples).
        self.h.fa += 0.25 * (f - self.h.fa);
        let fraw = f;
        let (f_prev0, f_prev1) = (self.h.prev[0], self.h.prev[1]);
        self.h.prev = [f, f_prev0];
        let f = if matches!(self.h.state, State::Vis | State::Image) {
            f
        } else {
            self.h.fa
        };
        // The syncs of a picture whose VIS was not heard, while there is no
        // picture, or none of its signal.
        let i = self.h.n;
        self.h.n += 1;
        if self.h.watch.push(i, fraw)
            && (matches!(self.h.state, State::Search | State::Leader)
                || (self.h.state == State::Image && self.h.gone))
        {
            self.join(out);
        }
        let in_leader = (1800.0..2010.0).contains(&f);
        let in_sync = (1120.0..1290.0).contains(&f);
        match self.h.state {
            State::Search => {
                self.h.leader_run = if in_leader {
                    self.h.leader_run + 1
                } else {
                    self.h.leader_run.saturating_sub(3)
                };
                if self.h.leader_run >= ns_to_samples(150_000_000) as u32 {
                    self.h.state = State::Leader;
                    self.h.sync_run = 0;
                }
            }
            State::Leader => {
                if in_leader {
                    self.h.leader_run = (self.h.leader_run + 1).min(100_000);
                    self.h.sync_run = 0;
                } else if in_sync {
                    self.h.sync_run += 1;
                    // The break is 10 ms; the start bit is 30 ms: past 18 ms
                    // it can only be the start bit.
                    if self.h.sync_run >= ns_to_samples(18_000_000) as u32 {
                        self.h.state = State::Vis;
                        // Keep the start bit's own samples: it began sync_run ago.
                        self.h.have = 0;
                        for _ in 0..self.h.sync_run {
                            self.put(1200.0);
                        }
                    }
                } else {
                    // Neither leader nor sync: a short glitch is forgiven.
                    self.h.sync_run = self.h.sync_run.saturating_sub(2);
                    self.h.leader_run = self.h.leader_run.saturating_sub(6);
                    if self.h.leader_run == 0 {
                        self.h.state = State::Search;
                    }
                }
            }
            State::Vis => {
                self.put(f);
                // Start bit and the 9 slots that follow: 10 bits of 30 ms.
                if self.h.have >= ns_to_samples(10 * BIT_NS) {
                    self.finish_vis(out);
                }
            }
            State::FirstSync => {
                // The stop bit and the sync pulse run together at 1200 Hz;
                // the picture's timing starts where the tone leaves it.
                if in_sync {
                    self.h.sync_run += 1;
                    self.h.leader_run = 0;
                } else if f > 1350.0 {
                    if self.h.sync_run >= ns_to_samples(10_000_000) as u32 {
                        self.h.state = State::Image;
                        self.h.have = 0;
                        self.h.t0 = self.h.n - 3;
                        self.h.base = self.h.t0;
                        self.begin_segment(0);
                        // The smoothed value crossed about two samples late.
                        self.put(f_prev1);
                        self.put(f_prev0);
                        self.put(fraw);
                    } else {
                        self.reset();
                    }
                } else {
                    // Between: a glitch. Give up if it goes on.
                    self.h.leader_run += 1;
                    if self.h.leader_run > ns_to_samples(20_000_000) as u32 {
                        self.reset();
                    }
                }
            }
            State::Image => {
                if let Some((v, tune)) = self.h.vis.push(f) {
                    // A new picture's VIS, in a fade of this one.
                    if let Some(mode) = self.enabled_vis(v) {
                        self.cut_short(out);
                        self.begin_vis(mode, tune, out);
                        return;
                    }
                }
                if self.h.skip > 0 {
                    self.h.skip -= 1;
                    return;
                }
                if !self.put(f) {
                    self.reset();
                    out(Event::Lost);
                    return;
                }
                if self.h.have >= self.h.cur_need {
                    self.finish_segment(out);
                }
            }
        }
    }

    /// The ten bit slots are in `buf`; read them.
    fn finish_vis(&mut self, out: &mut dyn FnMut(Event)) {
        let slot = ns_to_samples(BIT_NS);
        // Mean over the middle half of each slot.
        let mean = |d: &Self, k: usize| -> f32 {
            let (a, b) = (k * slot + slot / 4, k * slot + 3 * slot / 4);
            let mut s = 0.0;
            for i in a..b {
                s += d.at(i);
            }
            s / (b - a) as f32
        };
        let start = mean(self, 0);
        let stop = mean(self, 9);
        let tune = ((start - F_SYNC) + (stop - F_SYNC)) / 2.0;
        let mut v = 0u8;
        let mut ones = 0;
        let mut ok = (start - F_SYNC).abs() < 100.0 && (stop - F_SYNC).abs() < 100.0;
        for k in 0..8 {
            let m = mean(self, k + 1) - tune;
            let bit = m < 1200.0;
            if (m - if bit { 1100.0 } else { 1300.0 }).abs() > 70.0 {
                ok = false;
            }
            ones += bit as u32;
            if k < 7 && bit {
                v |= 1 << k;
            }
        }
        match self.enabled_vis(v) {
            Some(mode) if ok && ones % 2 == 0 => self.begin_vis(mode, tune, out),
            _ => self.reset(),
        }
    }

    fn enabled_vis(&self, v: u8) -> Option<Mode> {
        Mode::from_vis(v).filter(|m| self.modes() & (1 << (m.code() - 1)) != 0)
    }

    /// A VIS code was read: its picture begins after the first sync.
    fn begin_vis(&mut self, mode: Mode, tune: f32, out: &mut dyn FnMut(Event)) {
        self.prepare(mode, tune);
        self.h.state = State::FirstSync;
        self.h.sync_run = ns_to_samples(BIT_NS) as u32; // the stop bit
        self.h.leader_run = 0;
        self.h.watch.forget();
        out(Event::Start(mode));
    }

    /// The end of a sync pulse between samples `lo` and `hi`: the middle of
    /// the step up from the sync tone. The step is the mean of 12 samples
    /// after a place less the mean of 12 before it, the "after" mean capped
    /// at black: every tone that can follow a sync (porch, separator,
    /// picture) is at black or above, so the cap makes the step the same
    /// whatever the picture holds and a bright picture cannot pull the edge
    /// late. The sync must also be there 12 to 40 samples before (its level
    /// tracks the tuning). Means, not single samples, so noise does not hide
    /// it. The place, the step (Hz) and the sync's tone.
    fn find_sync(&self, lo: i64, hi: i64) -> Option<(usize, f32, f32)> {
        let off = self.h.offset;
        let lo = lo.max(42) as usize;
        let hi = (hi.max(0) as usize).min(self.h.have.saturating_sub(16));
        let mut best: Option<(usize, f32, f32)> = None;
        for e in lo..hi.max(lo) {
            let mut sync = 0.0;
            for i in e - 40..e - 12 {
                sync += self.at(i);
            }
            sync /= 28.0;
            if (sync - F_SYNC - off).abs() >= 120.0 {
                continue;
            }
            let mut before = 0.0;
            for i in e - 14..e - 2 {
                before += self.at(i);
            }
            let mut after = 0.0;
            for i in e + 2..e + 14 {
                after += self.at(i);
            }
            let step = (after / 12.0).min(F_BLACK + off) - before / 12.0;
            if step > 150.0 && best.is_none_or(|(_, s, _)| step > s) {
                best = Some((e, step, sync));
            }
        }
        best
    }

    /// Read a scan of `n` pixels starting `start_ns` after the segment's
    /// start into store `slot`.
    fn read_scan(&mut self, start_ns: u64, ns: u64, slot: usize, n: usize) {
        let off = self.h.offset;
        for p in 0..n {
            let a = ns_to_samples(start_ns + p as u64 * ns / n as u64);
            let b = ns_to_samples(start_ns + (p as u64 + 1) * ns / n as u64);
            // The middle half of the pixel; a short pixel (under 6 samples:
            // Robot's and PD's scans) takes the 3 samples around its middle
            // instead, a little blur for much less noise.
            let (a2, b2) = if b - a >= 6 {
                (a + (b - a) / 4, b - (b - a) / 4)
            } else {
                let mid = (a + b) / 2;
                (mid.saturating_sub(1), mid + 2)
            };
            let b2 = b2.min(self.h.have);
            let mut s = 0.0;
            for i in a2..b2 {
                s += self.at(i);
            }
            let f = s / b2.saturating_sub(a2).max(1) as f32 - off;
            let v = (f - F_BLACK) * 255.0 / (F_WHITE - F_BLACK);
            let w = self.store.width();
            if slot < 5 && p < w {
                if let Some(c) = self.store.comp().get_mut(slot * w + p) {
                    *c = v.clamp(0.0, 255.0) as u8;
                }
            }
        }
    }

    /// Hand over line `y` made from the stores: R, G, B, or Y, R-Y, B-Y.
    fn emit(&mut self, y: u16, s: [usize; 3], ycc: bool, out: &mut dyn FnMut(Event)) {
        let cw = self.store.width();
        let w = self.h.mode.width().min(cw);
        self.h.y = y + 1;
        let (comp, rgb) = self.store.comp_rgb();
        for p in 0..w {
            let (a, b, c) = (
                comp[s[0] * cw + p],
                comp[s[1] * cw + p],
                comp[s[2] * cw + p],
            );
            let px = if ycc { ycc_to_rgb(a, b, c) } else { [a, b, c] };
            rgb[p * 3..p * 3 + 3].copy_from_slice(&px);
        }
        out(Event::Line {
            y,
            rgb: &rgb[..w * 3],
        });
    }

    /// A whole segment (and the start of the next sync) is in `buf`: turn it
    /// into pixels, hand over the lines it completes, find the next sync.
    fn finish_segment(&mut self, out: &mut dyn FnMut(Event)) {
        let mode = self.h.mode;
        let cw = self.store.width();
        let w = mode.width().min(cw);
        let cur = self.h.cur;
        let mut at = 0u64;
        for (i, part) in cur.parts().iter().enumerate() {
            if let Part::Scan { slot, ns, .. } = *part {
                let slot = usize::from(slot);
                self.read_scan(at, ns, slot, w);
                // A scan that runs straight into the sync pulse: the
                // demodulator's blur (about SYNC_BLUR samples) drags its last
                // pixels down towards 1200 Hz. Hold the last clean one there.
                if let Some(Part::Tone { hz, .. }) = cur.parts().get(i + 1) {
                    if f32::from(*hz) < F_BLACK {
                        let per_px = ns_to_samples(ns).max(1) as f32 / w as f32;
                        let n = (SYNC_BLUR as f32 / per_px + 0.999) as usize;
                        if n > 0 && n < w / 4 {
                            let comp = self.store.comp();
                            let keep = comp[slot * cw + w - 1 - n];
                            comp[slot * cw + w - n..slot * cw + w].fill(keep);
                        }
                    }
                }
            }
            at += part.ns();
        }
        let k = self.h.seg;
        match mode.family() {
            Family::Martin => self.emit(k, [2, 0, 1], false, out),
            Family::Scottie => {
                if k > 0 {
                    self.emit(k - 1, [2, 0, 1], false, out);
                }
                self.store.comp().copy_within(3 * cw..5 * cw, 0);
            }
            Family::Robot36 => {
                if k % 2 == 1 {
                    self.emit(k - 1, [0, 1, 3], true, out);
                    self.emit(k, [2, 1, 3], true, out);
                }
            }
            Family::Robot72 => self.emit(k, [0, 1, 2], true, out),
            Family::Pd => {
                self.emit(2 * k, [0, 1, 2], true, out);
                self.emit(2 * k + 1, [3, 1, 2], true, out);
            }
            Family::Wraase => self.emit(k, [0, 1, 2], false, out),
        }
        if usize::from(k) + 1 >= mode.segments() {
            self.reset();
            // Joined late, its end was before its last line's time here: no
            // sign of a loss.
            let lost = self.h.gone && !self.h.resumed && !self.h.joined;
            out(if lost { Event::Lost } else { Event::End });
            return;
        }
        // The next sync's end: about where the line clock has it. Found, the
        // next line begins there; not found, where the clock has it.
        let x = i64::from(k) + 1;
        let place = self.h.cur_len as i64;
        let (early, late) = self.reach();
        let line = sixteenths(mode.line_ns() as i64);
        let y_of = |h: &Head, r: usize| (h.base + r as i64 - h.t0) * 16 - sixteenths(h.nom);
        let mut r = (place as usize).min(self.h.have);
        if let Some((e, step, tone)) = self.find_sync(place - early, place + late) {
            r = e;
            // A sharp one, at the tone of those before.
            let sure = step > 200.0
                && (!self.h.clock.trained() || (tone - F_SYNC - self.h.offset).abs() < 60.0);
            if sure {
                let y = y_of(&self.h, r);
                self.h.clock.hit(x, y, line, self.h.gone);
            } else {
                self.h.clock.miss();
            }
            // The tuning only from syncs that agree: noise would lead it away.
            if !self.h.clock.locked() || (sure && self.h.clock.run >= BACK_AFTER) {
                self.h.offset += 0.3 * ((tone - F_SYNC) - self.h.offset);
            }
            if self.h.gone {
                if self.h.clock.run >= BACK_AFTER {
                    self.h.gone = false;
                    self.h.resumed = true;
                    self.h.missed = 0;
                }
            } else if self.h.clock.run >= 2 {
                self.h.missed = 0;
            }
        } else {
            self.h.missed = self.h.missed.saturating_add(1);
            self.h.clock.miss();
            if self.h.clock.trained() {
                if let Some((e, step, _)) = self.find_sync(place - EARLY, place + LATE) {
                    let y = y_of(&self.h, e);
                    if step > 200.0 && self.h.clock.elsewhere(x, y) {
                        r = e;
                        self.h.clock.hit(x, y, line, false);
                    }
                }
            }
        }
        if self.h.missed >= LOST_AFTER {
            self.h.gone = true;
            if !self.h.clock.locked() {
                // Never more than the VIS code.
                self.reset();
                out(Event::Lost);
                return;
            }
        }
        // Keep what follows the sync's end.
        let keep = self.h.have - r;
        self.store.buf_mut().copy_within(r..r + keep, 0);
        self.h.have = keep;
        self.h.base += r as i64;
        self.begin_segment(k + 1);
    }
}

/// Samples at the receive rate for a time in nanoseconds.
pub fn ns_to_samples(ns: u64) -> usize {
    ((ns * u64::from(RX_RATE) + 500_000_000) / 1_000_000_000) as usize
}
