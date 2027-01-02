//! The WWV/WWVH receiver: AM audio in, decoded [`TimeCode`]s out.
//!
//! A real WWV signal has voice, tones, static and fading on top of a
//! subcarrier of only 18 % modulation, so nothing here decides on a single
//! 10 ms. The chain:
//!
//! 1. [`crate::tone`] gives the subcarrier every 10 ms with its phase. The
//!    phase is followed over seconds, and only the part in phase counts.
//! 2. The seconds are laid on top of each other. In every second the
//!    subcarrier is off from 800 ms to the next 30 ms and on from 30 to
//!    200 ms: where that step fits best, the second starts.
//! 3. Each second gives the evidence for its three parts ([`crate::soft`]),
//!    measured against the signal's own level and noise.
//! 4. The last eight minutes together give the top of the minute and the
//!    time.
//!
//! Receive only, `no_std`, no allocation, no floats across the C boundary
//! (see the FFI). Nothing here keys a radio.

use crate::code::{minute_of_day, TimeCode, FRAME_LEN};
use crate::soft::{Ev, Hist, NAT};
use crate::tone::{Block, Tone};
use libm::sqrtf;

/// Blocks (10 ms each) in one second.
const SEC: usize = 100;
/// The parts of a second, in blocks: off until 30 ms, always on to 200 ms,
/// on for a 1 and a marker to 500 ms, on for a marker to 800 ms, then off to
/// 30 ms into the next second.
const ON: usize = 3;
const A_END: usize = 20;
const B_END: usize = 50;
const C_END: usize = 80;
const OFF_END: usize = SEC + ON;
/// Blocks kept: a second and the start of the next, and slack.
const KEEP: usize = 128;
/// A second is read this many blocks after it started.
const READ_AT: u64 = OFF_END as u64;
/// Seconds laid on top of each other before the first answer, and the
/// longest memory of them.
const FOLD_MIN: u32 = 8;
const FOLD_MAX: f32 = 40.0;
/// The step must stand this many standard deviations above the noise.
const STEP_SIGMA: f32 = 6.0;
/// The noise (voice, static) is not white: its power counted this many
/// times.
const NOISE_MARGIN: f32 = 3.0;

/// A decoded frame and how fresh it is.
#[derive(Clone, Copy, Debug)]
pub struct Decode {
    /// The UTC time at the top of this frame's minute, with the date, the
    /// DST, leap-warning and UT1 fields and a confidence figure.
    pub tc: TimeCode,
    /// Milliseconds from the frame's second-0 reference (the top of the
    /// minute) to the moment the frame finished decoding (about 60 s). A
    /// caller timestamps the call and subtracts this to recover the instant
    /// of the minute.
    pub since_ref_ms: u32,
    /// How many frames in a row have made a consistent one-minute
    /// progression ending here (1 for the first). A caller wanting a
    /// trustworthy clock set waits for 2 or more.
    pub agree: u16,
}

/// Whether `cur` is exactly one minute after `prev` (same UTC day, or the
/// 23:59 -> 00:00 wrap). The day-of-year and year are allowed to change at
/// the wrap and are otherwise required equal.
fn follows(prev: (u16, u16, u16), cur: (u16, u16, u16)) -> bool {
    let (pm, pd, py) = prev;
    let (cm, cd, cy) = cur;
    if pm == 1439 {
        cm == 0
    } else {
        cm == pm + 1 && cd == pd && cy == py
    }
}

/// The streaming WWV/WWVH receiver.
pub struct Receiver {
    tone: Tone,
    core: Core,
}

struct Core {
    blk: u64,            // blocks seen
    carrier: (f32, f32), // the subcarrier's mean: its phase
    r: [f32; KEEP],      // the part in phase, the last blocks
    fold: [f32; SEC],    // the seconds on top of each other
    seconds: u32,        // laid on so far
    start: u64,          // the block the next second to read starts at
    off: f32,            // the level with the subcarrier off,
    step: f32,           // how much more when on,
    var: f32,            // and one block's noise power
    levels: u32,         // seconds those come from
    signal: bool,
    locked: bool,
    synced: bool,
    hist: Hist,
    last: Option<(u16, u16, u16)>, // (minute-of-day, doy, year) of the last decode
    last_sec: u32,                 // seconds since then
    agree: u16,
    frames: u32,
}

impl Receiver {
    /// A receiver for audio at `rate` Hz (8000, 12000, 16000, 24000 or
    /// 48000; any multiple of 100 from 4000 to 48000). `None` otherwise.
    pub fn new(rate: u32) -> Option<Self> {
        Some(Receiver {
            tone: Tone::new(rate)?,
            core: Core::new(0, 0),
        })
    }

    /// Forget everything (a retune or a fresh start).
    pub fn reset(&mut self) {
        // blk keeps running so the timing stays monotonic.
        self.core = Core::new(self.core.blk, self.core.frames);
    }

    /// Whether the start of the seconds is found.
    pub fn locked(&self) -> bool {
        self.core.locked
    }
    /// Whether the top of the minute is found.
    pub fn synced(&self) -> bool {
        self.core.synced
    }
    /// Whether the keyed 100 Hz subcarrier stands clearly above the noise.
    pub fn signal(&self) -> bool {
        self.core.signal
    }
    /// Frames decoded since the receiver was made.
    pub fn frames(&self) -> u32 {
        self.core.frames
    }

    /// Feed audio; `out` is called for each decoded frame. A frame takes a
    /// minute, so at most one decode arrives even from a very long push, but
    /// the call is placed for any number.
    pub fn push(&mut self, x: &[i16], mut out: impl FnMut(Decode)) {
        let Receiver { tone, core } = self;
        tone.push(x, |b| {
            if let Some(d) = core.block(b) {
                out(d);
            }
        });
    }
}

impl Core {
    const fn new(blk: u64, frames: u32) -> Self {
        Core {
            blk,
            carrier: (0.0, 0.0),
            r: [0.0; KEEP],
            fold: [0.0; SEC],
            seconds: 0,
            start: blk,
            off: 0.0,
            step: 0.0,
            var: 0.0,
            levels: 0,
            signal: false,
            locked: false,
            synced: false,
            hist: Hist::new(),
            last: None,
            last_sec: 0,
            agree: 0,
            frames,
        }
    }

    fn block(&mut self, z: Block) -> Option<Decode> {
        // Its phase: the mean over about five seconds. With no subcarrier
        // the mean is near nothing, and so is what follows.
        const K: f32 = 1.0 / 500.0;
        self.carrier.0 += (z.re - self.carrier.0) * K;
        self.carrier.1 += (z.im - self.carrier.1) * K;
        let (c, s) = self.carrier;
        let m = sqrtf(c * c + s * s).max(1e-12);
        let r = (z.re * c + z.im * s) / m;

        let now = self.blk;
        self.blk += 1;
        self.r[now as usize % KEEP] = r;
        let k = 1.0 / (self.seconds as f32 + 1.0).min(FOLD_MAX);
        let f = &mut self.fold[now as usize % SEC];
        *f += (r - *f) * k;

        if now < self.start + READ_AT {
            return None;
        }
        let d = self.second(now);
        self.seconds = self.seconds.saturating_add(1);
        d
    }

    /// The mean of blocks `from..to` of the second at `self.start`, and the
    /// sum of the squares around it.
    fn part(&self, from: usize, to: usize) -> (f32, f32) {
        let at = |i: usize| self.r[(self.start as usize + i) % KEEP];
        let n = (to - from) as f32;
        let mean = (from..to).map(at).sum::<f32>() / n;
        let sq = (from..to)
            .map(|i| (at(i) - mean) * (at(i) - mean))
            .sum::<f32>();
        (mean, sq)
    }

    /// How well a second starting at place `p` fits the step.
    fn fit(&self, p: usize) -> f32 {
        let at = |i: usize| self.fold[(p + i) % SEC];
        let on = (ON..A_END).map(at).sum::<f32>() / (A_END - ON) as f32;
        let off = (C_END..OFF_END).map(at).sum::<f32>() / (OFF_END - C_END) as f32;
        on - off
    }

    /// The second at `self.start` is in: read it and set the next.
    fn second(&mut self, now: u64) -> Option<Decode> {
        let (a, a2) = self.part(ON, A_END);
        let (b, b2) = self.part(A_END, B_END);
        let (c, c2) = self.part(B_END, C_END);
        let (off, o2) = self.part(C_END, OFF_END);

        // The signal's level over about four seconds, the noise over ten.
        self.levels = (self.levels + 1).min(10);
        let k = 1.0 / self.levels.min(4) as f32;
        let var = (a2 + b2 + c2 + o2) / (OFF_END - ON - 4) as f32;
        self.off += (off - self.off) * k;
        self.step += (a - off - self.step) * k;
        self.var += (var - self.var) / self.levels as f32;
        let var = self.var.max(1e-14);
        // Fading is faster than that: against the level of four seconds a 1
        // in a fade reads as a 0, and surely so. Every second shows its own
        // level too, 30..200 ms on and 800 ms on off. It counts as far as it
        // differs from the mean by more than noise makes it, and what noise
        // is in it then makes the reading less sure.
        let own = a - off;
        let d = own - self.step;
        let noise = var * (1.0 / (A_END - ON) as f32 + 1.0 / (OFF_END - C_END) as f32);
        let w = d * d / (d * d + noise);
        let off = self.off + (off - self.off) * w;
        let step = self.step + (own - self.step) * w;
        let unsure = 0.25 * noise * w;

        let ev = |mean: f32, n: usize| {
            if step <= 0.0 {
                return 0i8;
            }
            let v = var * NOISE_MARGIN / n as f32 + unsure;
            let l = (mean - off - 0.5 * step) * step / v;
            (l * NAT as f32).clamp(-127.0, 127.0) as i8
        };
        let e = Ev {
            a: ev(a, A_END - ON),
            b: ev(b, B_END - A_END),
            c: ev(c, C_END - B_END),
        };
        let started = self.start;
        self.hist.push(e);
        self.last_sec = self.last_sec.saturating_add(1);

        // Where the seconds start: a small move follows the clocks' drift,
        // a large one means what came before was read wrong.
        let here = started as usize % SEC;
        let mut best = here;
        let mut fit = self.fit(here);
        let was = fit;
        for p in 0..SEC {
            let f = self.fit(p);
            if f > fit {
                best = p;
                fit = f;
            }
        }
        let mut moved = (best + SEC - here) % SEC;
        let back = moved > SEC / 2;
        if back {
            moved = SEC - moved;
        }
        let mut next = started + SEC as u64;
        if moved <= 2 {
            if back {
                next -= moved as u64;
            } else {
                next += moved as u64;
            }
        } else if fit > was * 1.25 + 1e-9 {
            next = started + (SEC + (best + SEC - here) % SEC) as u64;
            self.hist.clear();
            self.levels = 0;
            self.locked = false;
            self.synced = false;
        }
        self.start = next;

        // Is it there at all? The step against the noise left in it.
        let n = (self.seconds as f32 + 1.0).min(FOLD_MAX);
        let sigma = sqrtf(var / n * (1.0 / (A_END - ON) as f32 + 1.0 / (OFF_END - C_END) as f32));
        self.signal = self.seconds >= FOLD_MIN && fit > STEP_SIGMA * sigma;
        if !self.signal {
            self.locked = false;
            self.synced = false;
            return None;
        }
        self.locked = moved <= 2;
        let sec = self.hist.second();
        self.synced = self.locked && sec.is_some();
        if !self.synced || sec != Some(FRAME_LEN - 1) {
            return None;
        }

        let tc = self.hist.read()?;
        let key = (minute_of_day(&tc), tc.day_of_year, tc.year);
        self.agree = match self.last {
            Some(prev) if self.last_sec == FRAME_LEN as u32 && follows(prev, key) => {
                self.agree.saturating_add(1)
            }
            _ => 1,
        };
        self.last = Some(key);
        self.last_sec = 0;
        self.frames += 1;
        Some(Decode {
            tc,
            since_ref_ms: (now - started) as u32 * 10 + (FRAME_LEN as u32 - 1) * 1000,
            agree: self.agree,
        })
    }
}
