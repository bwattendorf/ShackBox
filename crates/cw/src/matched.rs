//! A matched-filter CW decoder with its own symbol-timing recovery, an
//! alternative front end to [`crate::decoder::Decoder`].
//!
//! Why a second decoder. The adaptive [`Decoder`] takes a Goertzel
//! magnitude every ~4 ms, then averages that *power* over a third of a dot
//! before thresholding. Averaging power after the magnitude does not narrow
//! the noise bandwidth the way integrating the tone itself does, and
//! widening the power window blurs the element edges (so dots lose their
//! timing); that trade-off is why the plain decoder falls off a cliff below
//! about 9 dB.
//!
//! This decoder instead integrates the *complex* baseband coherently over
//! one dot length and takes the magnitude of that sum. Over a window of `W`
//! blocks a steady tone's complex sum grows like `W` while independent
//! noise grows like `sqrt(W)`, so the signal-to-noise ratio of the envelope
//! improves by `sqrt(W)` (about 7-8 dB at 20 WPM in a 250 Hz input) — a real
//! matched filter to a dot-length on-pulse, not a smoother. The window is a
//! symmetric box, so its triangular/trapezoidal response keeps the half-level
//! crossings at the true element boundaries: a dot reads `W` wide, a dash
//! `3W`, an element gap `W`, a character gap `3W`. A decision-directed timing
//! loop sets `W` to the current dot estimate and tracks the sender's speed,
//! so the matched filter and the element parser lock to the keying together.
//!
//! Limitation: the coherent integration assumes the receiver is tuned close
//! to the pitch. A tuning error `df` costs coherent gain once `df * W *
//! block_s` approaches 0.5, so the window is capped at [`COH_MAX_S`] seconds
//! and at slow speeds the extra dot length past the cap is not integrated
//! coherently. Measured only on synthetic audio at the exact pitch; real
//! receiver audio (AGC, QSB, drift, mistuning) is not yet tested.
//!
//! `no_std`, no allocation.

use crate::morse::{text_of, Code};

/// Block length, seconds (finer than the plain decoder's 4 ms, for timing
/// resolution; the matched window does the noise averaging).
const BLOCK_S: f32 = 0.002;
/// Longest matched window, blocks (covers a dot down to ~5 WPM at 2 ms).
const MAXW: usize = 128;
/// Longest short post-average, blocks.
const SMOOTH_MAX: usize = 16;
/// Longest coherent integration, seconds (tuning-error guard; see above).
const COH_MAX_S: f32 = 0.045;
/// Percentile trackers: which percentiles, and how fast they move.
const Q_LO: f32 = 0.25;
const Q_HI: f32 = 0.75;
const TRACK_RATE: f32 = 0.006;
/// Squelch: hi/lo ratio to open and to stay open. The matched envelope's
/// noise floor sits far below a real tone, so a wider margin than the plain
/// decoder is safe and keeps noise from opening it.
const SQUELCH_OPEN: f32 = 3.6;
const SQUELCH_CLOSE: f32 = 2.3;
/// The floor never goes below this (amplitude units).
const FLOOR: f32 = 0.25;
/// Blocks before the squelch may open (the trackers need to settle).
const SETTLE: u32 = 120;
/// Consecutive blocks the open ratio must hold before the squelch opens, so
/// a brief noise peak cannot open it (a real tone lasts a dot or more).
const OPEN_HOLD: u32 = 8;
/// Where between floor and tone power the key goes down, and comes back up.
const ON_AT: f32 = 0.50;
const OFF_AT: f32 = 0.40;

/// Longest matched-filter decoder: audio in, text out.
pub struct MatchedDecoder {
    // Quadrature local oscillator (a rotating unit vector, renormalised each
    // block so it does not drift).
    osc_r: f32,
    osc_i: f32,
    rot_r: f32,
    rot_i: f32,
    // Per-block complex baseband accumulation.
    acc_r: f32,
    acc_i: f32,
    n: usize,
    block: usize,
    block_s: f32,
    // Matched filter: a ring of the last complex baseband blocks.
    zr: [f32; MAXW],
    zi: [f32; MAXW],
    widx: usize,
    filled: usize,
    coh_max: usize,
    // A short incoherent average of the matched power, to tame the
    // Rayleigh spikes of the coherent magnitude before thresholding.
    psm: [f32; SMOOTH_MAX],
    i_psm: usize,
    // Levels on the matched envelope.
    lo: f32,
    hi: f32,
    open: bool,
    open_cand: u32,
    blocks: u32,
    // Key state and timing (blocks), as in the plain decoder.
    down: bool,
    pending: u32,
    run: u32,
    dit: f32,
    dah: f32,
    gaps: [f32; 8],
    n_gaps: usize,
    // Character being received.
    code: Code,
    have_char: bool,
    sent_space: bool,
    printed_any: bool,
    last_mark: f32,
    carry: f32,
}

impl MatchedDecoder {
    /// A decoder for audio at `sample_rate` with the CW tone at `pitch_hz`.
    pub fn new(sample_rate: u32, pitch_hz: f32) -> Self {
        let block = ((sample_rate as f32) * BLOCK_S) as usize;
        let block = block.max(4);
        let block_s = block as f32 / sample_rate as f32;
        let w = 2.0 * core::f32::consts::PI * pitch_hz / sample_rate as f32;
        let coh_max = ((COH_MAX_S / block_s) as usize).clamp(4, MAXW);
        MatchedDecoder {
            osc_r: 1.0,
            osc_i: 0.0,
            rot_r: libm::cosf(w),
            rot_i: -libm::sinf(w),
            acc_r: 0.0,
            acc_i: 0.0,
            n: 0,
            block,
            block_s,
            zr: [0.0; MAXW],
            zi: [0.0; MAXW],
            widx: 0,
            filled: 0,
            coh_max,
            psm: [0.0; SMOOTH_MAX],
            i_psm: 0,
            lo: FLOOR,
            hi: FLOOR,
            open: false,
            open_cand: 0,
            blocks: 0,
            down: false,
            pending: 0,
            run: 0,
            dit: 1.2 / 20.0 / block_s,
            dah: 3.0 * 1.2 / 20.0 / block_s,
            gaps: [0.0; 8],
            n_gaps: 0,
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
        1.2 / ((self.dit + self.dah) / 4.0 * self.block_s)
    }

    /// The tracked tone level and noise floor (amplitude units), and
    /// whether the squelch is open (a keyed signal is present).
    pub fn levels(&self) -> (f32, f32, bool) {
        (self.hi, self.lo, self.open)
    }

    /// Feed audio; decoded text goes to `out`, a character at a time
    /// ('*' for a pattern not in the table, ' ' between words).
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(&str)) {
        for &s in x {
            // Mix to complex baseband with the rotating local oscillator.
            let fs = s as f32;
            self.acc_r += fs * self.osc_r;
            self.acc_i += fs * self.osc_i;
            // Rotate the oscillator by one sample.
            let nr = self.osc_r * self.rot_r - self.osc_i * self.rot_i;
            let ni = self.osc_r * self.rot_i + self.osc_i * self.rot_r;
            self.osc_r = nr;
            self.osc_i = ni;
            self.n += 1;
            if self.n == self.block {
                // Renormalise the oscillator so it stays a unit vector.
                let norm = libm::sqrtf(self.osc_r * self.osc_r + self.osc_i * self.osc_i);
                if norm > 1e-6 {
                    self.osc_r /= norm;
                    self.osc_i /= norm;
                }
                let zr = self.acc_r / self.block as f32;
                let zi = self.acc_i / self.block as f32;
                self.acc_r = 0.0;
                self.acc_i = 0.0;
                self.n = 0;
                self.block_done(zr, zi, out);
            }
        }
    }

    fn block_done(&mut self, zr: f32, zi: f32, out: &mut dyn FnMut(&str)) {
        // Store this block's complex baseband in the ring.
        self.zr[self.widx] = zr;
        self.zi[self.widx] = zi;
        self.widx = (self.widx + 1) % MAXW;
        self.filled = (self.filled + 1).min(MAXW);

        // Matched filter: coherently sum the last `w` blocks (one dot long,
        // capped for tuning-error robustness), then take the magnitude. The
        // normalised magnitude is in the same units as a block's amplitude,
        // so a steady tone reads near its own level and the noise floor
        // falls by about sqrt(w).
        let w = (libm::roundf(self.dit) as usize).clamp(3, self.coh_max);
        let w = w.min(self.filled).max(1);
        let mut sr = 0.0f32;
        let mut si = 0.0f32;
        for k in 0..w {
            let idx = (self.widx + MAXW - 1 - k) % MAXW;
            sr += self.zr[idx];
            si += self.zi[idx];
        }
        let coh = libm::sqrtf(sr * sr + si * si) / w as f32;
        // Short incoherent average of the matched power over about a quarter
        // of a dot (never a whole dot, so element edges stay sharp): the
        // coherent sum above gives the weak-signal gain, and this only
        // steadies the Rayleigh spikes of its magnitude so the trackers and
        // the threshold do not fire on a noise peak.
        self.psm[self.i_psm] = coh * coh;
        self.i_psm = (self.i_psm + 1) % SMOOTH_MAX;
        let k = (w / 4).clamp(2, SMOOTH_MAX);
        let mut psum = 0.0f32;
        for j in 0..k {
            psum += self.psm[(self.i_psm + SMOOTH_MAX - 1 - j) % SMOOTH_MAX];
        }
        let m = libm::sqrtf(psum / k as f32);

        self.blocks = self.blocks.saturating_add(1);
        if self.blocks == 1 {
            self.lo = m.max(FLOOR);
            self.hi = self.lo;
        }
        let u = TRACK_RATE + 0.3 / (1.0 + self.blocks as f32 / 16.0);
        track(&mut self.lo, m, Q_LO, u);
        track(&mut self.hi, m, Q_HI, u);
        // A tone appearing out of nothing: don't wait for the slow climb, so
        // the tone estimate is right for thresholding the opening element.
        // Only for a level that stands well clear of the noise floor: a real
        // tone reaches many times the floor, a noise bump only a few, so this
        // catches a tone onset without the estimate ratcheting up on noise
        // (the sliding matched window makes noise bumps last about a dot, so
        // duration alone cannot tell them from a real element).
        if m > 1.5 * self.hi && m > 6.0 * self.lo {
            self.hi += (m - self.hi) * 0.3;
        }
        self.lo = self.lo.max(FLOOR);
        self.hi = self.hi.max(self.lo);

        // Squelch. Open on the tone estimate standing above the noise floor,
        // but only after the ratio has held for longer than a dot: because
        // the matched window slides, a run of noise keeps its envelope (and
        // so a lagging floor's ratio) up for about a dot, whereas a real
        // signal keeps a string of elements going, so the ratio holds far
        // longer. Requiring a bit more than a dot rejects a lone noise burst
        // while a real signal easily clears it. Close on the tone estimate,
        // which persists through a character's element gaps.
        let hold = ((1.3 * self.dit) as u32).clamp(OPEN_HOLD, 48);
        let ratio = self.hi / self.lo;
        if self.open {
            if ratio < SQUELCH_CLOSE {
                self.open = false;
            }
        } else if ratio > SQUELCH_OPEN && self.blocks > SETTLE {
            self.open_cand += 1;
            if self.open_cand >= hold {
                self.open = true;
            }
        } else {
            self.open_cand = 0;
        }

        // Threshold on power, symmetric about the middle, so a window
        // average crosses up and down the same distance from a pulse's
        // edges and marks and gaps keep their lengths.
        let (floor, tone) = (self.lo * self.lo, self.hi * self.hi);
        let span = tone - floor;
        let p = m * m;
        let on = p > floor + ON_AT * span;
        let off = p < floor + OFF_AT * span;
        let want = self.open && if self.down { !off } else { on };

        if want != self.down {
            self.pending += 1;
            if self.pending >= 2 {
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
        let dah = len * len > self.dit * self.dah;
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

    fn gap_ended(&mut self, len: u32, out: &mut dyn FnMut(&str)) {
        let g = len as f32;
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
            if g < 30.0 * self.dit {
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
