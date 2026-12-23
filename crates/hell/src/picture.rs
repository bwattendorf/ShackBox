//! The picture receiver: Feld Hell (one keyed tone) or FSK Hell (two tones)
//! read the way Hell has always been read, with a clock of our own.
//!
//! Hell is not a synchronous signal. A Hellschreiber printed the received
//! tone on a helix turning at the column rate, twice per column, and the
//! reader's eye did the rest; text came out whatever the sender's pixel
//! edges were. This receiver does the same: the tone's level is cut into
//! columns of 14 slots at 245 slots a second (17.5 columns a second; a slot
//! is a "half pixel" of the 14 x 7 Feld field, ZL1BPU's description,
//! qsl.net/zl1bpu/HELL/Feld.htm), from a clock of its own that the sender's
//! edges never move. Real senders' half pixels (4.08 ms) are kept.
//!
//! Two things remain for the reader, as on a real Hellschreiber:
//! - where a column starts (the letters may sit across two copies of the
//!   picture): [`PictureRx::slip_one`] moves it a slot;
//! - the sender's clock against ours (the text slants):
//!   [`PictureRx::set_trim_ppm`].
//!
//! Both can be left to [`PictureRx::set_auto`]: real Hell fonts leave a band
//! of blank slots at the top and bottom of each column (the 14 x 7 field is
//! taller than its letters). The receiver keeps a profile of where in the
//! column the ink falls, over the last few seconds, and moves the column's
//! start so that the blank band is at the column's edge (the letters stand
//! upright in one copy), and its clock so that the band stays there (no
//! slant). Text without that band (a font as tall as the column) gives no
//! profile to follow, and auto then changes nothing.
//!
//! FSK Hell: IZ8BLY's FSK-Hell sends ink on one tone and blank on another
//! 245 Hz away (980 Hz black, 1225 Hz white, silence or white between
//! characters). The level is the ink tone's envelope less the blank tone's.
//! This is not the MSK "FM-Hell" (105 or 245 baud, phase continuous), which
//! is not built.

use crate::tall::{SLOT_RATE, TALL_ROWS};

/// Profile bins a slot (the auto alignment's resolution).
const BINS_PER_SLOT: usize = 4;
/// Profile bins a column.
const BINS: usize = TALL_ROWS * BINS_PER_SLOT;
/// The blank band looked for, in bins (2 slots).
const GAP: usize = 2 * BINS_PER_SLOT;
/// Profile memory, columns (about 1.4 s).
const PROF_COLS: f32 = 24.0;
/// Columns of signal before auto takes the column's start at once.
const ACQUIRE_COLS: u32 = 24;
/// Auto's steps a column: phase (bins a bin of error) and clock (a fraction
/// a bin of error).
const AUTO_KP: f32 = 0.05;
const AUTO_KI: f32 = 0.000_012;
/// The furthest the clock is trimmed, either way.
pub const TRIM_MAX_PPM: i32 = 20_000;
/// A signal is held open this long after it stops looking like one.
const HANG_S: f32 = 1.5;

// Squelch on the keyed tone (Feld): percentile trackers as in
// `decoder::Decoder`.
const FLOOR: f32 = 20.0;
const OPEN_RATIO: f32 = 5.0;
const CLOSE_RATIO: f32 = 4.0;
// FSK: the tones' level against the noise beside them.
const FSK_OPEN: f32 = 1.8;
const FSK_CLOSE: f32 = 1.5;

/// What is keyed.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Keying {
    /// One tone, on for ink (Feld Hell).
    Tone,
    /// Ink on the tone, blank on `blank_hz` (FSK Hell).
    Fsk { blank_hz: f32 },
}

/// A tone mixed to zero and low-passed: its envelope.
struct Chan {
    w_c: f32,
    w_s: f32,
    c: f32,
    s: f32,
    st: [(f32, f32); 3],
    stages: usize,
    a: f32,
}

impl Chan {
    fn new(fs: f32, hz: f32, cutoff_hz: f32, stages: usize) -> Self {
        let w = 2.0 * core::f32::consts::PI * hz / fs;
        Chan {
            w_c: libm::cosf(w),
            w_s: libm::sinf(w),
            c: 1.0,
            s: 0.0,
            st: [(0.0, 0.0); 3],
            stages,
            a: 1.0 - libm::expf(-2.0 * core::f32::consts::PI * cutoff_hz / fs),
        }
    }

    fn renorm(&mut self) {
        let r = 1.0 / libm::sqrtf(self.c * self.c + self.s * self.s);
        self.c *= r;
        self.s *= r;
    }

    #[inline]
    fn push(&mut self, v: f32) -> f32 {
        let (c, s) = (self.c, self.s);
        self.c = c * self.w_c - s * self.w_s;
        self.s = s * self.w_c + c * self.w_s;
        let (mut i, mut q) = (v * c, -v * s);
        for k in 0..self.stages {
            let p = &mut self.st[k];
            p.0 += (i - p.0) * self.a;
            p.1 += (q - p.1) * self.a;
            i = p.0;
            q = p.1;
        }
        2.0 * libm::sqrtf(i * i + q * q)
    }
}

pub struct PictureRx {
    keying: Keying,
    ink: Chan,
    blank: Chan,
    noise: [Chan; 2],
    n: u32,
    // squelch
    hi: f32,
    lo: f32,
    nz: f32,
    rate: f32,
    boost: f32,
    boost_decay: f32,
    mean_a: f32,
    settled: u32,
    warm: u32,
    open: bool,
    looks: bool,
    hang: u32,
    hang_n: u32,
    // level scale
    pk: f32,
    vl: f32,
    up_a: f32,
    hold: f32,
    // clock
    nominal: f32,
    trim: f32,
    manual_trim: f32,
    pos: f32,
    acc: [f32; TALL_ROWS],
    cnt: [u16; TALL_ROWS],
    drop_col: bool,
    column_pending: bool,
    // auto
    auto: bool,
    prof: [f32; BINS],
    prof_decay: f32,
    cols_open: u32,
    frac: f32,
    /// Where auto last saw the band, bins from the edge; NaN: not seen.
    band: f32,
}

impl PictureRx {
    /// `sample_rate` of 8000, 12000, 24000 or 48000 Hz; ink on `tone_hz`.
    pub fn new(sample_rate: u32, tone_hz: f32, keying: Keying) -> Self {
        let fs = sample_rate as f32;
        let (ink, blank, noise) = match keying {
            // The slot's own bandwidth: two poles at 0.653 of the slot rate.
            Keying::Tone => (
                Chan::new(fs, tone_hz, 0.653 * SLOT_RATE, 2),
                Chan::new(fs, tone_hz, 0.653 * SLOT_RATE, 0),
                [
                    Chan::new(fs, tone_hz, 1.0, 0),
                    Chan::new(fs, tone_hz, 1.0, 0),
                ],
            ),
            // Two tones a shift apart, each with the slot's own bandwidth
            // (the other tone leaks through about 10 dB down at 245 Hz;
            // the difference of the two takes it out); the noise measured
            // a shift beyond each.
            Keying::Fsk { blank_hz } => {
                let d = blank_hz - tone_hz;
                let cut = 0.653 * SLOT_RATE;
                (
                    Chan::new(fs, tone_hz, cut, 2),
                    Chan::new(fs, blank_hz, cut, 2),
                    [
                        Chan::new(fs, tone_hz - d, cut, 2),
                        Chan::new(fs, blank_hz + d, cut, 2),
                    ],
                )
            }
        };
        let hang_n = (HANG_S * fs) as u32;
        PictureRx {
            keying,
            ink,
            blank,
            noise,
            n: 0,
            hi: 0.0,
            lo: 0.0,
            nz: 0.0,
            rate: 1.0 / (fs * 3.0),
            boost: 0.05,
            boost_decay: libm::expf(-1.0 / (fs * 0.3)),
            mean_a: 1.0 - libm::expf(-1.0 / (fs * 0.3)),
            settled: 0,
            warm: (fs * 0.3) as u32,
            open: false,
            looks: false,
            hang: 0,
            hang_n,
            pk: 0.0,
            vl: 0.0,
            up_a: 1.0 - libm::expf(-1.0 / (fs * 0.004)),
            hold: 1.0 / (fs * 3.0),
            nominal: SLOT_RATE / fs,
            trim: 0.0,
            manual_trim: 0.0,
            pos: 0.0,
            acc: [0.0; TALL_ROWS],
            cnt: [0; TALL_ROWS],
            drop_col: true,
            column_pending: false,
            auto: false,
            prof: [0.0; BINS],
            prof_decay: 1.0 - 1.0 / PROF_COLS,
            cols_open: 0,
            frac: 0.0,
            band: f32::NAN,
        }
    }

    pub fn keying(&self) -> Keying {
        self.keying
    }

    /// Move the start of a column one slot later (14 slips come back round).
    pub fn slip_one(&mut self) {
        self.pos -= 1.0;
        if self.pos < -(TALL_ROWS as f32) {
            self.pos += TALL_ROWS as f32;
        }
        self.drop_col = true;
        self.acc = [0.0; TALL_ROWS];
        self.cnt = [0; TALL_ROWS];
        // What was at bin b is at b - 4 now.
        self.prof.rotate_left(BINS_PER_SLOT);
    }

    /// The clock against the nominal 245 slots a second, parts per million
    /// (positive: faster, for a sender whose clock is fast), within
    /// +-[`TRIM_MAX_PPM`]. Auto starts from here.
    pub fn set_trim_ppm(&mut self, ppm: i32) {
        let ppm = ppm.clamp(-TRIM_MAX_PPM, TRIM_MAX_PPM);
        self.manual_trim = ppm as f32 * 1e-6;
        self.trim = self.manual_trim;
    }

    /// The clock trim in use, ppm (auto's, when it is on).
    pub fn trim_ppm(&self) -> i32 {
        libm::roundf(self.trim * 1e6) as i32
    }

    /// Follow the blank band between the lines: column start and clock.
    pub fn set_auto(&mut self, on: bool) {
        if on && !self.auto {
            self.cols_open = 0;
        }
        if !on {
            self.trim = self.manual_trim;
        }
        self.auto = on;
    }

    pub fn auto(&self) -> bool {
        self.auto
    }

    /// Auto has the blank band between the lines (it is following text).
    pub fn auto_locked(&self) -> bool {
        self.auto && !self.band.is_nan()
    }

    /// Where the blank band's middle was last seen, slots from the column's
    /// edge (up positive); `None` when there is none to see.
    pub fn band_slots(&self) -> Option<f32> {
        (!self.band.is_nan()).then(|| self.band / BINS_PER_SLOT as f32)
    }

    /// True while a signal stands above the noise.
    pub fn signal_present(&self) -> bool {
        self.open
    }

    /// The level (0 no ink .. 1 ink) of one sample, and the squelch.
    #[inline]
    fn level(&mut self, v: f32) -> f32 {
        self.n += 1;
        if self.n >= 256 {
            self.n = 0;
            self.ink.renorm();
            if self.keying != Keying::Tone {
                self.blank.renorm();
                self.noise[0].renorm();
                self.noise[1].renorm();
            }
        }
        let e = self.ink.push(v);
        self.settled = self.settled.saturating_add(1);
        self.boost *= self.boost_decay;
        let u = self.rate + self.boost;
        let (d, looks) = match self.keying {
            Keying::Tone => {
                if self.settled == 1 {
                    self.hi = e.max(1.0);
                    self.lo = self.hi;
                }
                // Percentiles: the high one where 10% of levels are above
                // it (text is ink a fifth to a third of the time), the low
                // one where 20% are below. Noise alone puts them about 3.2
                // apart.
                self.hi *= if e > self.hi {
                    1.0 + 0.9 * u
                } else {
                    1.0 - 0.1 * u
                };
                self.lo *= if e > self.lo {
                    1.0 + 0.2 * u
                } else {
                    1.0 - 0.8 * u
                };
                // A tone appearing out of nothing: do not wait for the climb.
                if e > 4.0 * self.hi {
                    self.hi += (e - self.hi) * self.up_a;
                }
                self.lo = self.lo.max(1.0);
                self.hi = self.hi.max(self.lo);
                let ratio = self.hi / self.lo.max(FLOOR);
                let th = if self.open { CLOSE_RATIO } else { OPEN_RATIO };
                (e, ratio > th)
            }
            Keying::Fsk { .. } => {
                let b = self.blank.push(v);
                let nz = 0.5 * (self.noise[0].push(v) + self.noise[1].push(v));
                let s = e.max(b);
                if self.settled == 1 {
                    self.hi = s;
                    self.nz = nz;
                }
                // The stronger tone's mean against the noise's, over about
                // 0.3 s (noise alone: about 1.3).
                self.hi += (s - self.hi) * self.mean_a;
                self.nz += (nz - self.nz) * self.mean_a;
                let th = if self.open { FSK_CLOSE } else { FSK_OPEN };
                (e - b, self.hi > th * self.nz.max(FLOOR))
            }
        };
        self.looks = looks;
        if looks && self.settled > self.warm {
            self.open = true;
            self.hang = self.hang_n;
        } else if self.open {
            if self.hang > 0 {
                self.hang -= 1;
            } else {
                self.open = false;
            }
        }
        // Scale: peak and valley, fast one way and slow the other.
        if self.settled == 1 {
            self.pk = d;
            self.vl = d;
        }
        if d > self.pk {
            self.pk += (d - self.pk) * self.up_a;
        } else {
            self.pk -= (self.pk - d) * self.hold;
        }
        if d < self.vl {
            self.vl += (d - self.vl) * self.up_a;
        } else {
            self.vl += (d - self.vl) * self.hold;
        }
        match self.keying {
            Keying::Tone => ((d - self.vl) / (self.pk - self.vl).max(1.0)).clamp(0.0, 1.0),
            // Blank and silence are both no ink.
            Keying::Fsk { .. } => (d / self.pk.max(1.0)).clamp(0.0, 1.0),
        }
    }

    /// Feed audio; each finished column goes to `out`, top slot first, 0
    /// (no ink) to 255 (ink). Nothing while there is no signal.
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(&[u8; TALL_ROWS])) {
        for &v in x {
            let level = self.level(v as f32);
            if self.pos >= 0.0 {
                let s = (self.pos as usize).min(TALL_ROWS - 1);
                self.acc[s] += level;
                self.cnt[s] = self.cnt[s].saturating_add(1);
                if self.open {
                    let b = ((self.pos * BINS_PER_SLOT as f32) as usize).min(BINS - 1);
                    self.prof[b] += level;
                }
            }
            self.pos += self.nominal * (1.0 + self.trim);
            if self.pos >= TALL_ROWS as f32 {
                self.pos -= TALL_ROWS as f32;
                self.column(out);
            }
            if core::mem::take(&mut self.column_pending) {
                self.column(out);
            }
        }
    }

    fn column(&mut self, out: &mut dyn FnMut(&[u8; TALL_ROWS])) {
        let mut col = [0u8; TALL_ROWS];
        for k in 0..TALL_ROWS {
            let m = if self.cnt[k] > 0 {
                self.acc[k] / self.cnt[k] as f32
            } else {
                0.0
            };
            // Slot 0 is the bottom and comes first.
            col[TALL_ROWS - 1 - k] = (m * 255.0 + 0.5) as u8;
        }
        let whole = !core::mem::take(&mut self.drop_col);
        self.acc = [0.0; TALL_ROWS];
        self.cnt = [0; TALL_ROWS];
        if self.open {
            if whole {
                out(&col);
            }
            self.cols_open = self.cols_open.saturating_add(1);
            for p in self.prof.iter_mut() {
                *p *= self.prof_decay;
            }
            if self.auto {
                self.follow();
            }
        } else {
            self.cols_open = 0;
            self.prof = [0.0; BINS];
            self.band = f32::NAN;
        }
    }

    /// Auto: the blank band to the column's edge, and kept there.
    fn follow(&mut self) {
        // The windows of GAP bins round the column, and the one with the
        // least ink.
        let mut win = [0.0f32; BINS];
        let mut w: f32 = self.prof[..GAP].iter().sum();
        for (i, slot) in win.iter_mut().enumerate() {
            *slot = w;
            w += self.prof[(i + GAP) % BINS] - self.prof[i];
        }
        let (mut best, mut best_at, mut most) = (win[0], 0usize, win[0]);
        for (i, &v) in win.iter().enumerate() {
            if v < best {
                best = v;
                best_at = i;
            }
            most = most.max(v);
        }
        // Not text with a blank band (or too little yet): nothing to follow.
        if self.cols_open < ACQUIRE_COLS / 2 || most <= 0.0 || best > 0.5 * most {
            self.band = f32::NAN;
            return;
        }
        // The band may be wider than the window: its middle is the middle
        // of the windows nearly as empty as the emptiest.
        let near = best + 0.1 * (most - best);
        let (mut lo, mut hi) = (0usize, 0usize);
        while lo < BINS / 2 && win[(best_at + BINS - lo - 1) % BINS] <= near {
            lo += 1;
        }
        while hi < BINS / 2 && win[(best_at + hi + 1) % BINS] <= near {
            hi += 1;
        }
        let first = best_at as f32 - lo as f32;
        let mid_f = first + (lo + hi) as f32 / 2.0 + GAP as f32 / 2.0;
        // The band's middle, from the column's edge, in bins (-28..28].
        let mut err = mid_f % BINS as f32;
        if err < 0.0 {
            err += BINS as f32;
        }
        if err > (BINS / 2) as f32 {
            err -= BINS as f32;
        }
        self.band = err;
        let step = if self.cols_open == ACQUIRE_COLS {
            err // the first time: all of it
        } else if self.cols_open > ACQUIRE_COLS {
            self.trim = (self.trim - AUTO_KI * err)
                .clamp(-(TRIM_MAX_PPM as f32) * 1e-6, TRIM_MAX_PPM as f32 * 1e-6);
            AUTO_KP * err
        } else {
            0.0
        };
        // Moved in whole bins, the profile with it, so that it stays true.
        self.frac += step;
        let bins = self.frac as i32;
        if bins != 0 {
            self.frac -= bins as f32;
            // The band at +b bins: the column starts b bins later.
            self.pos -= bins as f32 / BINS_PER_SLOT as f32;
            if bins > 0 {
                self.prof.rotate_left(bins as usize % BINS);
            } else {
                self.prof.rotate_right((-bins) as usize % BINS);
            }
            // A jump out of the column (the band was below its middle):
            // the column ends at once, and the next starts in its place.
            if self.pos >= TALL_ROWS as f32 {
                self.pos -= TALL_ROWS as f32;
                self.column_pending = true;
            }
        }
    }
}
