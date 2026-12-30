//! CW decoder: audio in, text out.
//!
//! 1. A Goertzel filter at the CW pitch over short blocks (about 4 ms)
//!    gives the tone's level.
//! 2. The level is averaged (as power) over a window that follows the dot
//!    length, so slow sending gets a narrower effective filter. Two slow
//!    percentile trackers follow the result: a low one (the noise floor,
//!    the level the key-up blocks sit at) and a high one (the tone). The
//!    squelch opens only when the tone stands clearly above the floor: noise
//!    alone gives a fixed small ratio between the two, and nothing is
//!    decoded below it. Between the two levels, a threshold with hysteresis
//!    and a one-block debounce gives key down or up.
//! 3. Mark and gap lengths, measured in blocks, are sorted by running
//!    averages that follow the sender: dot and dah lengths (the split is
//!    their geometric mean). A gap under two dots joins elements; longer
//!    ends a character; longer than 1.7 character gaps (and at least five
//!    dots) ends a word. The character gap is the median of the last eight
//!    gaps of two dots or more (most of them are character gaps), which
//!    keeps Farnsworth spacing from reading as word gaps once it has been
//!    heard for a few characters.

use crate::morse::{text_of, Code};

/// Longest averaging window, blocks.
const SMOOTH_MAX: usize = 16;
/// Percentile trackers: which percentiles, and how fast they move.
const Q_LO: f32 = 0.25;
const Q_HI: f32 = 0.75;
const TRACK_RATE: f32 = 0.01;
/// Squelch: hi/lo ratio to open and to stay open. Smoothed noise alone sits
/// near 1.6 with the longest window and a little over 2 with the shortest.
const SQUELCH_OPEN: f32 = 2.3;
const SQUELCH_CLOSE: f32 = 1.9;
/// The floor never goes below this (amplitude units), so a silent line
/// does not leave a level that any whisper opens.
const FLOOR: f32 = 0.5;
/// Blocks before the squelch may open (the trackers need to settle).
const SETTLE: u32 = 60;
/// Where between floor and tone power the key goes down, and comes back up.
const ON_AT: f32 = 0.50;
const OFF_AT: f32 = 0.40;

pub struct Decoder {
    // Filter
    block: usize,
    coeff: f32,
    s1: f32,
    s2: f32,
    n: usize,
    block_s: f32,
    // Levels
    lo: f32,    // noise floor (low percentile of the smoothed level)
    hi: f32,    // tone level (high percentile)
    open: bool, // squelch: a signal is present
    // Key state and timing (blocks)
    down: bool,
    pending: u32,   // blocks the candidate new state has lasted
    run: u32,       // blocks in the current state
    dit: f32,       // dot length
    dah: f32,       // dah length
    gaps: [f32; 8], // recent gaps of two dots or more, in dots, for the character gap
    n_gaps: usize,
    smooth: [f32; SMOOTH_MAX], // last block powers, averaged against noise
    i_smooth: usize,
    blocks: u32,
    // Character being received
    code: Code,
    have_char: bool,
    sent_space: bool,
    printed_any: bool,
    last_mark: f32, // length of the element just added (0 = none to take back)
    carry: f32,     // length of an element taken back, to join to the next mark
}

impl Decoder {
    /// A decoder for audio at `sample_rate` with the CW tone at `pitch_hz`.
    pub fn new(sample_rate: u32, pitch_hz: f32) -> Self {
        let block = ((sample_rate as f32) * 0.004) as usize;
        let block = block.max(8);
        // The filter sits on the pitch itself, not on the nearest bin: with
        // 4 ms blocks the bins are 250 Hz apart, and a tone between two of
        // them would lose up to 3.9 dB.
        let w = 2.0 * core::f32::consts::PI * pitch_hz / sample_rate as f32;
        let block_s = block as f32 / sample_rate as f32;
        Self::with_filter(block, 2.0 * libm::cosf(w), block_s)
    }

    /// A decoder fed tone levels instead of audio: one level (the tone's
    /// amplitude after the caller's own filter, in the units [`push`]
    /// would give: half the tone's peak amplitude) every `block_s` seconds,
    /// through [`push_level`]. For a front end that filters many signals at
    /// once (a skimmer); about 4 ms blocks suit the timing constants.
    ///
    /// [`push`]: Decoder::push
    /// [`push_level`]: Decoder::push_level
    pub fn from_levels(block_s: f32) -> Self {
        Self::with_filter(0, 0.0, block_s.max(1e-4))
    }

    fn with_filter(block: usize, coeff: f32, block_s: f32) -> Self {
        Decoder {
            block,
            coeff,
            s1: 0.0,
            s2: 0.0,
            n: 0,
            block_s,
            lo: FLOOR,
            hi: FLOOR,
            open: false,
            down: false,
            pending: 0,
            run: 0,
            dit: 1.2 / 20.0 / block_s,
            dah: 3.0 * 1.2 / 20.0 / block_s,
            gaps: [0.0; 8],
            n_gaps: 0,
            smooth: [0.0; SMOOTH_MAX],
            i_smooth: 0,
            blocks: 0,
            code: Code { len: 0, bits: 0 },
            have_char: false,
            sent_space: true,
            printed_any: false,
            last_mark: 0.0,
            carry: 0.0,
        }
    }

    /// The sender's speed as the decoder judges it, WPM.
    pub fn wpm(&self) -> f32 {
        // From both clusters: (dot + dah) is four dits.
        1.2 / ((self.dit + self.dah) / 4.0 * self.block_s)
    }

    /// Feed audio; decoded text goes to `out`, a character at a time
    /// ('*' for a pattern not in the table, ' ' between words).
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(&str)) {
        for &s in x {
            let v = s as f32 + self.coeff * self.s1 - self.s2;
            self.s2 = self.s1;
            self.s1 = v;
            self.n += 1;
            if self.n == self.block {
                let p = self.s1 * self.s1 + self.s2 * self.s2 - self.coeff * self.s1 * self.s2;
                let mag = libm::sqrtf(p.max(0.0)) / self.block as f32;
                self.s1 = 0.0;
                self.s2 = 0.0;
                self.n = 0;
                self.level(mag, out);
            }
        }
    }

    /// Feed one tone level (see [`Decoder::from_levels`]); decoded text
    /// goes to `out` as with [`Decoder::push`].
    pub fn push_level(&mut self, level: f32, out: &mut dyn FnMut(&str)) {
        let level = if level.is_finite() {
            level.max(0.0)
        } else {
            0.0
        };
        self.level(level, out);
    }

    /// The tracked tone level and noise floor (amplitude units), and
    /// whether the squelch is open (a keyed signal is present).
    pub fn levels(&self) -> (f32, f32, bool) {
        (self.hi, self.lo, self.open)
    }

    fn level(&mut self, raw: f32, out: &mut dyn FnMut(&str)) {
        // Average power over a window of about a third of a dot.
        self.smooth[self.i_smooth] = raw * raw;
        self.i_smooth = (self.i_smooth + 1) % SMOOTH_MAX;
        let w = ((self.dit / 3.0 + 0.5) as usize).clamp(3, SMOOTH_MAX);
        let mut sum = 0.0;
        for k in 0..w {
            sum += self.smooth[(self.i_smooth + SMOOTH_MAX - 1 - k) % SMOOTH_MAX];
        }
        let m = libm::sqrtf(sum / w as f32);

        self.blocks = self.blocks.saturating_add(1);
        if self.blocks == 1 {
            self.lo = m.max(FLOOR);
            self.hi = self.lo;
        }
        // Percentile trackers: a step up of q*u when the level is above the
        // estimate, a step down of (1-q)*u when below, settle where the
        // fraction of levels below is q. Fast at first.
        let u = TRACK_RATE + 0.3 / (1.0 + self.blocks as f32 / 8.0);
        track(&mut self.lo, m, Q_LO, u);
        track(&mut self.hi, m, Q_HI, u);
        // A tone appearing out of nothing: don't wait for the slow climb.
        if m > 1.5 * self.hi {
            self.hi += (m - self.hi) * 0.3;
        }
        self.lo = self.lo.max(FLOOR);
        self.hi = self.hi.max(self.lo);

        let ratio = self.hi / self.lo;
        if self.open && ratio < SQUELCH_CLOSE {
            self.open = false;
        } else if !self.open && ratio > SQUELCH_OPEN && self.blocks > SETTLE {
            self.open = true;
        }
        // Thresholds on power, symmetric around the middle: a window average
        // of a pulse crosses 55% going up and 45% going down at the same
        // distance from the pulse's edges, so marks and gaps keep their
        // lengths (in magnitude they would not, and a squeezed gap reads as
        // part of a character).
        let (floor, tone) = (self.lo * self.lo, self.hi * self.hi);
        let span = tone - floor;
        let p = m * m;
        let on = p > floor + ON_AT * span;
        let off = p < floor + OFF_AT * span;
        let want = self.open && if self.down { !off } else { on };

        if want != self.down {
            self.pending += 1;
            if self.pending >= 2 {
                // The change happened `pending` blocks ago.
                let ended = self.run.saturating_sub(self.pending - 1).max(1);
                let was_down = self.down;
                self.down = want;
                self.run = self.pending;
                self.pending = 0;
                if was_down {
                    self.mark(ended);
                } else {
                    self.gap_ended(ended, out);
                }
            } else {
                self.run += 1;
            }
        } else {
            self.pending = 0;
            self.run += 1;
            if !self.down {
                self.gap_running(out);
            }
        }
    }

    fn mark(&mut self, len: u32) {
        let len = len as f32 + self.carry;
        self.carry = 0.0;
        if len < 0.3 * self.dit {
            self.last_mark = 0.0;
            return; // a click
        }
        let dah = len * len > self.dit * self.dah; // above the geometric mean
                                                   // Follow slowly when close, quickly when the speed has jumped. A
                                                   // speed change moves dots and dahs alike, so the other estimate is
                                                   // scaled by part of the same factor; the dot:dah ratio still adapts.
        let rate = |avg: f32| {
            if (len - avg).abs() > 0.4 * avg {
                0.6
            } else {
                0.25
            }
        };
        if dah {
            let old = self.dah;
            self.dah += (len - self.dah) * rate(self.dah);
            self.dit *= libm::sqrtf(self.dah / old);
        } else {
            let old = self.dit;
            self.dit += (len - self.dit) * rate(self.dit);
            self.dah *= libm::sqrtf(self.dit / old);
        }
        // Keep the two apart (a sender who only sent dots so far) and in range.
        let min = 1.2 / 60.0 / self.block_s;
        let max = 1.2 / 5.0 / self.block_s;
        self.dit = self.dit.clamp(min, max);
        self.dah = self.dah.clamp(2.0 * self.dit, 4.0 * self.dit);
        if self.code.len < 8 {
            if dah {
                self.code.bits |= 1 << self.code.len;
            }
            self.code.len += 1;
            self.have_char = true;
        }
        self.sent_space = false;
        self.last_mark = len;
    }

    /// The character gap: the median of recent long gaps, or three dots
    /// until a few have been heard.
    fn char_gap(&self) -> f32 {
        if self.n_gaps < 3 {
            return 3.0 * self.dit;
        }
        let n = self.n_gaps.min(self.gaps.len());
        let mut v = [0.0f32; 8];
        v[..n].copy_from_slice(&self.gaps[..n]);
        // By insertion: core's sort calls itself, and an app's stack
        // is counted from its code.
        for i in 1..n {
            let mut j = i;
            while j > 0 && v[j] < v[j - 1] {
                v.swap(j, j - 1);
                j -= 1;
            }
        }
        v[(n - 1) / 2] * self.dit
    }

    /// Gap ends a word: clearly longer than a character gap.
    fn is_word_gap(&self, g: f32) -> bool {
        g >= 5.0 * self.dit && g >= 1.7 * self.char_gap()
    }

    fn flush(&mut self, out: &mut dyn FnMut(&str)) {
        if self.have_char {
            out(text_of(self.code).unwrap_or("*"));
            self.printed_any = true;
        }
        self.code = Code { len: 0, bits: 0 };
        self.have_char = false;
    }

    /// Key up and still up: end the character, then the word, on time.
    fn gap_running(&mut self, out: &mut dyn FnMut(&str)) {
        let g = self.run as f32;
        if self.have_char && g >= 2.0 * self.dit {
            self.flush(out);
        }
        if !self.sent_space && self.printed_any && self.is_word_gap(g) {
            out(" ");
            self.sent_space = true;
        }
    }

    /// A gap ended (key down again): settle what it meant, and remember it
    /// for the character gap.
    fn gap_ended(&mut self, len: u32, out: &mut dyn FnMut(&str)) {
        let g = len as f32;
        // A dropout far shorter than any real gap, inside a character: noise
        // split a mark in two. Take the first part back and join them.
        if g < 0.25 * self.dit && self.code.len > 0 && self.last_mark > 0.0 {
            self.code.len -= 1;
            self.code.bits &= !(1 << self.code.len);
            self.have_char = self.code.len > 0;
            self.carry = self.last_mark + g;
            self.last_mark = 0.0;
            return;
        }
        self.last_mark = 0.0;
        if g >= 2.0 * self.dit {
            self.flush(out);
            if self.is_word_gap(g) && !self.sent_space && self.printed_any {
                out(" ");
                self.sent_space = true;
            }
            // Very long pauses (over 30 dots) say nothing about spacing.
            if g < 30.0 * self.dit {
                // In dots, so the median stays right when the sender speeds up
                // or slows down (old gaps in blocks would be the wrong length).
                self.gaps[self.n_gaps % self.gaps.len()] = g / self.dit;
                self.n_gaps += 1;
            }
        }
    }
}

/// One step of a percentile tracker.
fn track(x: &mut f32, m: f32, q: f32, u: f32) {
    if m > *x {
        *x *= 1.0 + q * u;
    } else {
        *x *= 1.0 - (1.0 - q) * u;
    }
}
