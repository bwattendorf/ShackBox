//! The WWV/WWVH receiver: AM audio in, decoded [`TimeCode`]s out.
//!
//! The chain is: [`crate::tone`] gives the 100 Hz subcarrier power every
//! 10 ms; an envelope tracker decides each block on or off; a one-second
//! flywheel, nudged by the bursts' leading edges, cuts the stream into
//! one-second windows; the on-time within each window classifies the second
//! as a hole, a 0, a 1 or a position marker; and a frame assembler finds the
//! top of the minute (a marker then the hole) and decodes a full 60-second
//! frame ([`crate::code`]).
//!
//! Receive only, `no_std`, no allocation, no floats across the C boundary
//! (see the FFI). Nothing here keys a radio.

use crate::code::{decode_frame, minute_of_day, Sym, TimeCode, FRAME_LEN};
use crate::tone::{Block, Tone};

/// Blocks (10 ms each) in one second.
const BLOCKS_PER_SEC: u64 = 100;
/// The on-time point is 30 ms (3 blocks) into the second: the burst opens
/// after a 30 ms hole.
const HOLE_BLOCKS: u64 = 3;

// On-time (in 10 ms blocks) of each symbol, with the class boundaries at the
// midpoints: hole ~0, 0 = 170 ms (17), 1 = 470 ms (47), marker = 770 ms (77).
const MAX_DUR: u64 = 90; // 900 ms: longer than any real burst

/// A decoded frame and how fresh it is.
#[derive(Clone, Copy, Debug)]
pub struct Decode {
    /// The UTC time at the top of this frame's minute, with the date, the
    /// DST, leap-warning and UT1 fields and a confidence figure.
    pub tc: TimeCode,
    /// Milliseconds from the frame's second-0 reference (the top of the
    /// minute) to the moment the frame finished decoding (about 59 s). A
    /// caller timestamps the call and subtracts this to recover the instant
    /// of the minute.
    pub since_ref_ms: u32,
    /// How many frames in a row have made a consistent one-minute
    /// progression ending here (1 for the first). A caller wanting a
    /// trustworthy clock set waits for 2 or more.
    pub agree: u16,
}

/// Classify a burst's on-time (in blocks) into a symbol.
fn classify(dur: u64) -> Sym {
    match dur {
        0..=7 => Sym::Hole,
        8..=31 => Sym::Zero,
        32..=61 => Sym::One,
        62..=MAX_DUR => Sym::Marker,
        _ => Sym::Unknown,
    }
}

/// How much the burst power must beat the gap power for a signal to be
/// considered present (the real contrast on a clean signal is far larger).
const CONTRAST: f32 = 8.0;

/// Tracks the on/off envelope of the 100 Hz subcarrier power with a high
/// follower (the burst level) and a low follower (the gap/noise level), so a
/// strong or a weak signal both decode, the audio level does not matter, and
/// noise alone (low contrast) never reads as a burst.
struct Env {
    hi: f32,
    lo: f32,
    on: bool,
    primed: bool,
}

impl Env {
    const fn new() -> Self {
        Env {
            hi: 0.0,
            lo: 0.0,
            on: false,
            primed: false,
        }
    }

    /// Feed one block's 100 Hz power; returns whether the subcarrier is on.
    fn step(&mut self, p: f32) -> bool {
        if !self.primed {
            self.hi = p;
            self.lo = p;
            self.primed = true;
        }
        // Fast attack, slow release on the high follower; the reverse on the
        // low follower, so hi tracks the burst level and lo the gaps.
        if p > self.hi {
            self.hi = p;
        } else {
            self.hi += (p - self.hi) * 0.002;
        }
        if p < self.lo {
            self.lo = p;
        } else {
            self.lo += (p - self.lo) * 0.002;
        }
        // No burst to find unless the on level clearly beats the gap level.
        if self.hi < self.lo * CONTRAST {
            self.on = false;
            return false;
        }
        let thr = self.lo + 0.4 * (self.hi - self.lo);
        let band = 0.1 * (self.hi - self.lo);
        if self.on {
            if p < thr - band {
                self.on = false;
            }
        } else if p > thr + band {
            self.on = true;
        }
        self.on
    }

    /// Whether the subcarrier stands clearly above the noise.
    fn has_signal(&self) -> bool {
        self.primed && self.hi >= self.lo * CONTRAST
    }
}

/// Frame assembler: finds the minute's top and decodes a full frame.
struct Frame {
    buf: [Sym; FRAME_LEN],
    prev: Sym,
    pos: usize, // next second index to fill, or 60 when idle
    synced: bool,
    ref_blk: u64,                  // block at the start of this frame's second 0
    last: Option<(u16, u16, u16)>, // (minute-of-day, doy, year) of the last decode
    agree: u16,
}

impl Frame {
    const fn new() -> Self {
        Frame {
            buf: [Sym::Unknown; FRAME_LEN],
            prev: Sym::Unknown,
            pos: FRAME_LEN,
            synced: false,
            ref_blk: 0,
            last: None,
            agree: 0,
        }
    }

    /// Take one second's symbol (its window started at block `win_blk`).
    /// Returns a decode if a frame just completed.
    fn take(&mut self, sym: Sym, win_blk: u64, now_blk: u64) -> Option<Decode> {
        let mut out = None;
        // The P0 marker (second 59) immediately followed by the hole
        // (second 0) is the unique top-of-minute: re-anchor here.
        if self.prev == Sym::Marker && sym == Sym::Hole {
            self.buf = [Sym::Unknown; FRAME_LEN];
            self.buf[0] = Sym::Hole;
            self.pos = 1;
            self.synced = true;
            self.ref_blk = win_blk;
        } else if self.synced && self.pos < FRAME_LEN {
            self.buf[self.pos] = sym;
            if self.pos == FRAME_LEN - 1 {
                if let Some(tc) = decode_frame(&self.buf) {
                    let key = (minute_of_day(&tc), tc.day_of_year, tc.year);
                    self.agree = match self.last {
                        Some(prev) if follows(prev, key) => self.agree.saturating_add(1),
                        _ => 1,
                    };
                    self.last = Some(key);
                    let since = (now_blk - self.ref_blk) * 10; // 10 ms a block
                    out = Some(Decode {
                        tc,
                        since_ref_ms: since.min(u32::MAX as u64) as u32,
                        agree: self.agree,
                    });
                }
                // Wait for the next marker-then-hole to re-anchor.
                self.synced = false;
                self.pos = FRAME_LEN;
            } else {
                self.pos += 1;
            }
        }
        self.prev = sym;
        out
    }
}

/// Whether `cur` is exactly one minute after `prev` (same UTC day, or the
/// 23:59 -> 00:00 wrap). The day-of-year and year are allowed to change at
/// the wrap and are otherwise required equal.
fn follows(prev: (u16, u16, u16), cur: (u16, u16, u16)) -> bool {
    let (pm, pd, py) = prev;
    let (cm, cd, cy) = cur;
    if pm == 1439 {
        // 23:59 -> 00:00: the minute wraps and the date advances (not
        // range-checked across the wrap), so accept any 00:00.
        let _ = (pd, py, cd, cy);
        cm == 0
    } else {
        cm == pm + 1 && cd == pd && cy == py
    }
}

/// The streaming WWV/WWVH receiver.
pub struct Receiver {
    tone: Tone,
    env: Env,
    frame: Frame,
    blk: u64,          // blocks seen since reset
    locked: bool,      // the one-second flywheel is anchored
    sec_start: u64,    // block at the start of the current second window
    win_len: u64,      // current window length (nominally 100 blocks)
    oncount: u64,      // on-blocks so far this window
    rise: Option<u64>, // first rising edge this window
    prev_on: bool,
    signal: bool, // the envelope has usable contrast
    frames: u32,
}

impl Receiver {
    /// A receiver for audio at `rate` Hz (8000, 12000, 16000, 24000 or
    /// 48000; any multiple of 100 from 4000 to 48000). `None` otherwise.
    pub fn new(rate: u32) -> Option<Self> {
        Some(Receiver {
            tone: Tone::new(rate)?,
            env: Env::new(),
            frame: Frame::new(),
            blk: 0,
            locked: false,
            sec_start: 0,
            win_len: BLOCKS_PER_SEC,
            oncount: 0,
            rise: None,
            prev_on: false,
            signal: false,
            frames: 0,
        })
    }

    /// Forget everything (a retune or a fresh start).
    pub fn reset(&mut self) {
        self.env = Env::new();
        self.frame = Frame::new();
        self.locked = false;
        self.win_len = BLOCKS_PER_SEC;
        self.oncount = 0;
        self.rise = None;
        self.prev_on = false;
        self.signal = false;
        // blk keeps running so since_ref timing stays monotonic.
    }

    /// Whether the one-second flywheel is locked to the bursts.
    pub fn locked(&self) -> bool {
        self.locked
    }
    /// Whether a frame top (the reference hole) has been found.
    pub fn synced(&self) -> bool {
        self.frame.synced || self.frame.pos < FRAME_LEN
    }
    /// Whether the 100 Hz subcarrier stands clearly above the noise.
    pub fn signal(&self) -> bool {
        self.signal
    }
    /// Frames decoded since the receiver was made.
    pub fn frames(&self) -> u32 {
        self.frames
    }

    /// Feed audio; `out` is called for each decoded frame. A frame takes a
    /// minute, so at most one decode arrives even from a very long push, but
    /// the call is placed for any number.
    pub fn push(&mut self, x: &[i16], mut out: impl FnMut(Decode)) {
        // Destructure so the per-block step gets each field without
        // borrowing all of `self` through the closure at once.
        let Receiver {
            tone,
            env,
            frame,
            blk,
            locked,
            sec_start,
            win_len,
            oncount,
            rise,
            prev_on,
            signal,
            frames,
        } = self;
        tone.push(x, |b: Block| {
            if let Some(dec) = step_block(
                b, env, frame, blk, locked, sec_start, win_len, oncount, rise, prev_on, signal,
                frames,
            ) {
                out(dec);
            }
        });
    }
}

/// One block of the flywheel. Split out so `push` can hand it the fields
/// without borrowing all of `self`.
#[allow(clippy::too_many_arguments)]
fn step_block(
    b: Block,
    env: &mut Env,
    frame: &mut Frame,
    blk: &mut u64,
    locked: &mut bool,
    sec_start: &mut u64,
    win_len: &mut u64,
    oncount: &mut u64,
    rise: &mut Option<u64>,
    prev_on: &mut bool,
    signal: &mut bool,
    frames: &mut u32,
) -> Option<Decode> {
    let now = *blk;
    *blk += 1;

    let on = env.step(b.p100);
    *signal = env.has_signal();

    let rising = on && !*prev_on;
    *prev_on = on;

    if !*locked {
        // Acquire on the first rising edge: put the burst's leading edge
        // HOLE_BLOCKS into a fresh second window.
        if rising {
            *locked = true;
            *sec_start = now.saturating_sub(HOLE_BLOCKS);
            *win_len = BLOCKS_PER_SEC;
            *oncount = if on { 1 } else { 0 };
            *rise = Some(now);
        }
        return None;
    }

    if on {
        *oncount += 1;
    }
    if rising && rise.is_none() {
        *rise = Some(now);
    }

    // Window complete?
    if now + 1 >= *sec_start + *win_len {
        let dur = *oncount;
        let sym = classify(dur);
        let win_blk = *sec_start;

        // Phase: the rising edge should sit HOLE_BLOCKS into the window.
        let mut next_start = *sec_start + BLOCKS_PER_SEC;
        if let Some(r) = *rise {
            let ideal = *sec_start + HOLE_BLOCKS;
            let err = r as i64 - ideal as i64;
            // Pull a quarter of the error into the next window, clamped so a
            // spurious edge cannot yank the clock.
            let adj = (err / 4).clamp(-4, 4);
            next_start = (next_start as i64 + adj).max(0) as u64;
        }
        *sec_start = next_start;
        *win_len = BLOCKS_PER_SEC;
        *oncount = 0;
        *rise = None;

        let dec = frame.take(sym, win_blk, now);
        if dec.is_some() {
            *frames += 1;
        }
        return dec;
    }
    None
}
