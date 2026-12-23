//! JT65 receiver: one minute of 12 kHz audio in, decoded messages out.
//!
//! 1. The audio is read at 11025 Hz (cubic interpolation between the
//!    12 kHz samples, positions found with exact integer arithmetic), so a
//!    symbol is exactly 4096 samples and the JT65A tones fall on bins of a
//!    4096-point transform. Three times a symbol the last symbol's worth
//!    is zero-padded to 8192 points and transformed: bins half a tone apart
//!    (1.346 Hz), kept as 8-bit decibels (0.5 dB steps). 420 frames cover
//!    51.9 s; no audio is kept. A signal is read at most a sixth of a
//!    symbol off its own timing.
//! 2. [`Receiver::finish`] scores every start (a third of a symbol apart,
//!    0 to 5.2 s into the minute) and frequency against the sync vector: the
//!    sync tone's power in the 63 sync symbols less that in the 63 data
//!    symbols, over the noise floor (bins' medians over time, their 30th
//!    percentile over +-128 bins). The best start per bin, local peaks over
//!    +-3 bins, strongest first, are the candidates. Each decoded signal is
//!    cleared from the spectrogram (with its leakage) before the next.
//! 3. For a candidate the 64 tone powers of each data symbol are read; the
//!    strongest gives a hard decision, the ratio of the two strongest its
//!    reliability. Gray code and interleave are undone and the
//!    Reed-Solomon decoder runs: first without erasures, then erasing the
//!    least reliable symbols in steps, then many random erasure patterns
//!    that favour unreliable symbols (`trials`). The idea of random
//!    erasures weighted by reliability is published (Franke and Taylor's
//!    JT65 decoder, QEX 2016); this is our own simple form of it.
//! 4. JT65 has no CRC, so a codeword is accepted only when the signal
//!    carries it: the power at each of its 63 tones over its symbol's mean
//!    (clipped at 8) must average at least [`ACCEPT_ALL`], and at least
//!    [`ACCEPT_FREE`] over the tones the decoder chose freely (erased or
//!    changed). A tone picked at random averages 1 there. Constant words
//!    (codewords, given by flat rows) are refused. Overlapping decodes
//!    within 10 dB of each other keep the stronger: the weaker is a ghost
//!    (a few tones off a strong signal, part of its symbols read through
//!    the Gray code as another codeword).
//!
//! No allocation; all fields are numbers, bools and arrays, so zeroed
//! memory is a valid receiver with the settings of [`Receiver::new`].

use crate::message::{unpack, Packed, Text};
use crate::{
    deinterleave, gray, interleaved_index, rs, ungray, Submode, CODE_SYMBOLS, DATA_AT, SYMBOLS,
    SYNC,
};

pub const SAMPLE_RATE: u32 = 12_000;
const WIN: usize = 4096;
const NFFT: usize = 8192;
/// Frames a symbol.
const PER_SYM: usize = 3;
/// Frames kept (thirds of a symbol): 51.9 s.
pub const HOPS: usize = 420;
/// Half-tone bins kept: 2412 Hz.
pub const BINS: usize = 1792;
const RING: usize = 8192;
/// Frames start this many 11025 Hz samples later than `h * 4096 / 3`, so
/// that 1 s into the minute (11025 samples), the nominal start, is a frame
/// start (frame 8): a signal on time is read without straddling symbols.
const PHASE: usize = 11025 - 8 * 4096 / PER_SYM;

/// First 11025 Hz sample of frame `h`. Frame `h + 3 k` starts exactly `k`
/// symbols after frame `h`.
const fn frame_start(h: usize) -> usize {
    h * 4096 / PER_SYM + PHASE
}
/// Hz per bin (half the JT65A tone spacing).
pub const BIN_HZ: f32 = 11025.0 / NFFT as f32;
/// Frames one transmission spans.
const TX_HOPS: usize = PER_SYM * (SYMBOLS - 1) + 1;
/// Decodes kept per minute.
pub const MAX_DECODES: usize = 16;
/// Candidates tried per minute.
pub const MAX_CANDIDATES: usize = 64;
/// Weakest sync score tried.
pub const SYNC_MIN: f32 = 1.4;
/// Half-width, in bins, of the window the noise floor is taken over.
const FLOOR_HALF: usize = 128;
/// Least mean of a codeword's tone powers, each over its symbol's mean.
pub const ACCEPT_ALL: f32 = 2.5;
/// The same over the symbols the decoder chose freely (erased or changed),
/// when there are at least [`FREE_MIN`] of them.
pub const ACCEPT_FREE: f32 = 2.0;
pub const FREE_MIN: u32 = 8;
/// Each tone's share is clipped here, so a few cells of a strong
/// neighbouring signal cannot carry a wrong codeword.
const ZCLIP: f32 = 8.0;

/// Most erasures a trial uses.
const MAX_ERASURES: usize = 48;
/// Random erasure patterns tried per candidate by default.
pub const DEFAULT_TRIALS: u32 = 3000;

/// One decoded message.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Decode {
    pub text: Text,
    /// Audio frequency of the sync tone, Hz.
    pub freq_hz: f32,
    /// Start against the nominal 1 s into the minute, seconds.
    pub dt_s: f32,
    /// Signal to noise in 2500 Hz, dB (estimate).
    pub snr_db: f32,
    /// Sync score of the candidate.
    pub sync: f32,
    /// Erasures in the decoding that succeeded, and hard decisions it
    /// changed (outside and inside the erasures).
    pub erasures: u8,
    pub hard_errors: u8,
}

const EMPTY: Decode = Decode {
    text: Text::EMPTY,
    freq_hz: 0.0,
    dt_s: 0.0,
    snr_db: 0.0,
    sync: 0.0,
    erasures: 0,
    hard_errors: 0,
};

#[derive(Clone, Copy)]
struct Candidate {
    col: usize,
    t0: usize,
    score: f32,
}

/// A decode overlapping a stronger one is taken for its ghost when its
/// level is at least this share of the stronger one's.
const GHOST: f32 = 0.1;

/// The receiver. About 900 kB; put it in static memory.
pub struct Receiver {
    ring: [i16; RING],
    n_in: u32,
    hops: usize,
    wf: [[u8; BINS]; HOPS],
    re: [f32; NFFT],
    im: [f32; NFFT],
    tw: [(f32, f32); NFFT / 2],
    lin: [f32; 256],
    noise: [f32; BINS],
    best_t0: [u16; BINS],
    best: [f32; BINS],
    med: [u8; BINS],
    levels: [f32; MAX_DECODES],
    pw: [[f32; 64]; CODE_SYMBOLS],
    row_mean: [f32; CODE_SYMBOLS],
    ready: bool,
    init: bool,
    spacing: u32,
    bin0: usize,
    search_lo: usize,
    search_hi: usize,
    trials: u32,
    sync_min: f32,
    seed: u32,
    decodes: [Decode; MAX_DECODES],
    n_dec: usize,
    n_cand: usize,
}

impl Receiver {
    /// A JT65A receiver searching 300..2400 Hz. Large: prefer zeroed
    /// static memory and [`configure`](Self::configure).
    pub const fn new() -> Self {
        let mut r = Receiver {
            ring: [0; RING],
            n_in: 0,
            hops: 0,
            wf: [[0; BINS]; HOPS],
            re: [0.0; NFFT],
            im: [0.0; NFFT],
            tw: [(0.0, 0.0); NFFT / 2],
            lin: [0.0; 256],
            noise: [0.0; BINS],
            best_t0: [0; BINS],
            best: [0.0; BINS],
            med: [0; BINS],
            levels: [0.0; MAX_DECODES],
            pw: [[0.0; 64]; CODE_SYMBOLS],
            row_mean: [0.0; CODE_SYMBOLS],
            ready: false,
            init: true,
            spacing: 1,
            bin0: 0,
            search_lo: 0,
            search_hi: 0,
            trials: DEFAULT_TRIALS,
            sync_min: SYNC_MIN,
            seed: 0,
            decodes: [EMPTY; MAX_DECODES],
            n_dec: 0,
            n_cand: 0,
        };
        r.set_range(Submode::A, 300, 2400);
        r
    }

    const fn set_range(&mut self, mode: Submode, fmin_hz: u32, fmax_hz: u32) {
        let spacing = mode.spacing();
        let lo = (fmin_hz as f32 / BIN_HZ) as usize;
        let bin0 = lo.saturating_sub(4);
        let hi = (fmax_hz as f32 / BIN_HZ) as usize;
        // The highest tone (65) must stay inside the kept bins.
        let top = BINS - 1 - 2 * 65 * spacing as usize - 1;
        let mut s_hi = hi.saturating_sub(bin0);
        if s_hi > top {
            s_hi = top;
        }
        let s_lo = lo - bin0;
        self.spacing = spacing;
        self.bin0 = bin0;
        self.search_lo = s_lo;
        self.search_hi = if s_hi < s_lo { s_lo } else { s_hi };
    }

    /// Choose the sub-mode and the sync tone's search range (Hz, 100..=5000).
    /// The top is lowered so that every tone stays within the 2412 Hz kept:
    /// see [`search_range_hz`](Self::search_range_hz).
    pub fn configure(&mut self, mode: Submode, fmin_hz: u32, fmax_hz: u32) {
        self.defaults();
        let lo = fmin_hz.clamp(100, 5000);
        let hi = fmax_hz.clamp(lo, 5000);
        self.set_range(mode, lo, hi);
    }

    /// Zeroed memory has no settings yet: give it those of `new`.
    fn defaults(&mut self) {
        if !self.init {
            self.set_range(Submode::A, 300, 2400);
            self.trials = DEFAULT_TRIALS;
            self.sync_min = SYNC_MIN;
            self.init = true;
        }
    }

    /// The sync tone frequencies searched, Hz.
    pub fn search_range_hz(&self) -> (f32, f32) {
        (
            (self.bin0 + self.search_lo) as f32 * BIN_HZ,
            (self.bin0 + self.search_hi) as f32 * BIN_HZ,
        )
    }

    /// Random erasure patterns tried per candidate (0..=100000). More finds
    /// weaker signals and costs time.
    pub fn set_trials(&mut self, n: u32) {
        self.defaults();
        self.trials = n.min(100_000);
    }

    /// The weakest sync score a candidate needs (default [`SYNC_MIN`]).
    /// Lower tries more candidates (slower); the codeword check, not this,
    /// is what keeps noise from decoding.
    pub fn set_sync_min(&mut self, score: f32) {
        self.defaults();
        self.sync_min = score.max(0.0);
    }

    /// Begin a minute: call at the UTC minute, then push audio from then.
    pub fn start(&mut self) {
        if !self.ready {
            for (k, t) in self.tw.iter_mut().enumerate() {
                let a = -2.0 * core::f32::consts::PI * k as f32 / NFFT as f32;
                *t = (libm::cosf(a), libm::sinf(a));
            }
            for (v, l) in self.lin.iter_mut().enumerate() {
                *l = libm::powf(10.0, (v as f32 * 0.5 + 20.0) / 10.0);
            }
            self.ready = true;
        }
        self.defaults();
        self.n_in = 0;
        self.hops = 0;
        self.n_dec = 0;
        self.ring = [0; RING];
    }

    /// Whole seconds of audio taken this minute.
    pub fn seconds(&self) -> u32 {
        self.n_in / SAMPLE_RATE
    }

    /// Frames made so far (of [`HOPS`]).
    pub fn frames(&self) -> usize {
        self.hops
    }

    /// The 12 kHz sample just after the last one frame `h` needs.
    fn needed(h: usize) -> u32 {
        let last = (frame_start(h) + WIN - 1) as u64;
        ((last * 480) / 441) as u32 + 3
    }

    /// Feed audio. Ignored before `start` and after the last frame.
    pub fn push(&mut self, x: &[i16]) {
        if !self.ready {
            return;
        }
        for &v in x {
            if self.hops >= HOPS {
                return;
            }
            self.ring[self.n_in as usize % RING] = v;
            self.n_in += 1;
            while self.hops < HOPS && Self::needed(self.hops) <= self.n_in {
                self.frame(self.hops);
                self.hops += 1;
            }
        }
    }

    fn sample(&self, i: i64) -> f32 {
        if i < 0 || i >= self.n_in as i64 {
            0.0
        } else {
            self.ring[i as usize % RING] as f32
        }
    }

    fn frame(&mut self, h: usize) {
        for k in 0..WIN {
            // Position at 12 kHz of 11025 Hz sample frame_start(h) + k.
            let m = ((frame_start(h) + k) as u64) * 480;
            let i = (m / 441) as i64;
            let t = (m % 441) as f32 / 441.0;
            let (y0, y1, y2, y3) = (
                self.sample(i - 1),
                self.sample(i),
                self.sample(i + 1),
                self.sample(i + 2),
            );
            self.re[k] = y1
                + 0.5
                    * t
                    * (y2 - y0
                        + t * (2.0 * y0 - 5.0 * y1 + 4.0 * y2 - y3
                            + t * (3.0 * (y1 - y2) + y3 - y0)));
        }
        for v in self.re[WIN..].iter_mut() {
            *v = 0.0;
        }
        for v in self.im.iter_mut() {
            *v = 0.0;
        }
        fft(&mut self.re, &mut self.im, &self.tw);
        for (c, o) in self.wf[h].iter_mut().enumerate() {
            let k = self.bin0 + c;
            if k >= NFFT / 2 {
                *o = 0;
                continue;
            }
            let e = self.re[k] * self.re[k] + self.im[k] * self.im[k];
            let db = 10.0 * libm::log10f(e / WIN as f32 + 1e-12);
            *o = (2.0 * (db - 20.0)).clamp(0.0, 255.0) as u8;
        }
    }

    fn median_code<'a>(vals: impl Iterator<Item = &'a u8>, n: usize) -> u8 {
        let mut hist = [0u32; 256];
        for &v in vals {
            hist[v as usize] += 1;
        }
        let mut acc = 0u32;
        for (v, &c) in hist.iter().enumerate() {
            acc += c;
            if 2 * acc as usize >= n {
                return v as u8;
            }
        }
        255
    }

    /// Decode the minute. Returns how many messages were found (see
    /// [`decodes`](Self::decodes)); 0 before a whole transmission's worth of
    /// audio has come.
    pub fn finish(&mut self) -> usize {
        self.n_dec = 0;
        if !self.ready || self.hops < TX_HOPS {
            return 0;
        }
        let hops = self.hops;
        // Noise floor: each bin's median over time, then the 30th
        // percentile of those over +-128 bins, so a strong signal's own
        // leakage does not raise the floor its sync is measured against.
        for c in 0..BINS {
            self.med[c] = Self::median_code(self.wf[..hops].iter().map(|row| &row[c]), hops);
        }
        let mut hist = [0u32; 256];
        let mut in_win = 0u32;
        let (mut a, mut b) = (0usize, 0usize); // window [a, b)
        for c in 0..BINS {
            let (wa, wb) = (c.saturating_sub(FLOOR_HALF), (c + FLOOR_HALF + 1).min(BINS));
            while b < wb {
                hist[self.med[b] as usize] += 1;
                in_win += 1;
                b += 1;
            }
            while a < wa {
                hist[self.med[a] as usize] -= 1;
                in_win -= 1;
                a += 1;
            }
            let want = (in_win * 3).div_ceil(10);
            let mut acc = 0u32;
            let mut code = 255usize;
            for (v, &n) in hist.iter().enumerate() {
                acc += n;
                if acc >= want {
                    code = v;
                    break;
                }
            }
            self.noise[c] = self.lin[code].max(1e-6);
        }
        // Sync scores: the sync tone's power in the sync symbols less that
        // in the data symbols, over the floor; the best start per bin.
        let (lo, hi) = (self.search_lo, self.search_hi);
        for c in lo..=hi {
            self.best[c] = f32::MIN;
        }
        for t0 in 0..=hops - TX_HOPS {
            for c in lo..=hi {
                self.re[c] = 0.0;
            }
            for (k, &s) in SYNC.iter().enumerate() {
                let row = &self.wf[t0 + PER_SYM * k];
                let sign = if s == 1 { 1.0 } else { -1.0 };
                for (acc, &v) in self.re[lo..=hi].iter_mut().zip(&row[lo..=hi]) {
                    *acc += sign * self.lin[v as usize];
                }
            }
            for c in lo..=hi {
                let m = self.re[c] / 63.0 / self.noise[c];
                if m > self.best[c] {
                    self.best[c] = m;
                    self.best_t0[c] = t0 as u16;
                }
            }
        }
        // Candidates: local peaks over +-3 bins, strongest first.
        let mut cands = [Candidate {
            col: 0,
            t0: 0,
            score: 0.0,
        }; MAX_CANDIDATES];
        let mut nc = 0;
        for c in lo..=hi {
            let s = self.best[c];
            if s < self.sync_min {
                continue;
            }
            let a = c.saturating_sub(3).max(lo);
            let b = (c + 3).min(hi);
            if (a..=b).any(|j| j != c && (self.best[j] > s || (self.best[j] == s && j < c))) {
                continue;
            }
            let mut at = nc;
            while at > 0 && s > cands[at - 1].score {
                at -= 1;
            }
            if at >= MAX_CANDIDATES {
                continue;
            }
            let mut j = nc.min(MAX_CANDIDATES - 1);
            while j > at {
                cands[j] = cands[j - 1];
                j -= 1;
            }
            cands[at] = Candidate {
                col: c,
                t0: self.best_t0[c] as usize,
                score: s,
            };
            nc = (nc + 1).min(MAX_CANDIDATES);
        }
        self.n_cand = nc;
        for cand in cands.iter().take(nc) {
            // Inside a signal already decoded and cleared: nothing left.
            let cleared = SYNC
                .iter()
                .enumerate()
                .filter(|&(k, &s)| s == 1 && self.wf[cand.t0 + PER_SYM * k][cand.col] == 0)
                .count();
            if 2 * cleared > 63 {
                continue;
            }
            let Some((mut d, msg, level)) = self.decode_at(cand.col, cand.t0) else {
                continue;
            };
            self.wipe(cand.col, cand.t0, &msg, level);
            d.sync = cand.score;
            self.add(d, level);
        }
        self.n_dec
    }

    /// Keep a decode unless it repeats one, or overlaps a much stronger
    /// one in time and frequency (a ghost: a few tones off a strong signal,
    /// part of its symbols read as another codeword). A stronger overlapping
    /// one replaces the weaker.
    fn add(&mut self, d: Decode, level: f32) {
        let width = 66.0 * self.spacing as f32 * crate::TONE_HZ;
        for i in 0..self.n_dec {
            let o = self.decodes[i];
            let near = (o.freq_hz - d.freq_hz).abs() < width && (o.dt_s - d.dt_s).abs() < 40.0;
            if o.text == d.text
                || (near && level.min(self.levels[i]) >= GHOST * level.max(self.levels[i]))
            {
                if level > self.levels[i] && o.text != d.text {
                    self.decodes[i] = d;
                    self.levels[i] = level;
                }
                return;
            }
        }
        if self.n_dec < MAX_DECODES {
            self.decodes[self.n_dec] = d;
            self.levels[self.n_dec] = level;
            self.n_dec += 1;
        }
    }

    /// Candidates tried in the last [`finish`](Self::finish).
    pub fn candidates(&self) -> usize {
        self.n_cand
    }

    /// The decodes of the last [`finish`](Self::finish).
    pub fn decodes(&self) -> &[Decode] {
        &self.decodes[..self.n_dec]
    }

    fn rand(&mut self) -> u32 {
        // xorshift32
        let mut x = self.seed | 1;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        self.seed = x;
        x
    }

    /// Clear a decoded signal's cells, so later candidates do not see it:
    /// around each tone, over its symbol's frames and the ones overlapping
    /// them, as many bins either side as its leakage (a rectangular window's
    /// side lobes, power about 4 / (pi d)^2 at d bins) stays above the
    /// noise. `level` is its power over the noise per bin.
    fn wipe(&mut self, col: usize, t0: usize, msg: &[u8; crate::MESSAGE_SYMBOLS], level: f32) {
        let tones = crate::tones(msg);
        let step = 2 * self.spacing as usize;
        let w = (2.0 * libm::sqrtf(level.max(0.0)) / core::f32::consts::PI) as usize;
        let w = w.clamp(2, 96);
        for (k, &t) in tones.iter().enumerate() {
            let c = col + step * t as usize;
            let f = t0 + PER_SYM * k;
            for h in f.saturating_sub(PER_SYM - 1)..=(f + PER_SYM - 1).min(self.hops - 1) {
                for b in c.saturating_sub(w)..=(c + w).min(BINS - 1) {
                    self.wf[h][b] = 0;
                }
            }
        }
    }

    fn decode_at(
        &mut self,
        col: usize,
        t0: usize,
    ) -> Option<(Decode, [u8; crate::MESSAGE_SYMBOLS], f32)> {
        let step = 2 * self.spacing as usize;
        let mut codes_hist = [0u32; 256];
        for (i, &pos) in DATA_AT.iter().enumerate() {
            let row = &self.wf[t0 + PER_SYM * pos as usize];
            for j in 0..64 {
                let v = row[col + step * (j + 2)];
                codes_hist[v as usize] += 1;
                self.pw[i][j] = self.lin[v as usize];
            }
        }
        // Noise per bin: median of the 4032 cells, as a mean (exponential).
        let mut acc = 0u32;
        let mut med = 255usize;
        for (v, &c) in codes_hist.iter().enumerate() {
            acc += c;
            if 2 * acc >= 63 * 64 {
                med = v;
                break;
            }
        }
        let noise = self.lin[med] / core::f32::consts::LN_2;

        // Hard decisions and reliabilities in codeword order.
        let mut hard_ch = [0u8; CODE_SYMBOLS];
        let mut rel_ch = [0f32; CODE_SYMBOLS];
        for (i, p) in self.pw.iter().enumerate() {
            let (mut b1, mut p1, mut p2) = (0usize, -1.0f32, -1.0f32);
            for (j, &v) in p.iter().enumerate() {
                if v > p1 {
                    p2 = p1;
                    p1 = v;
                    b1 = j;
                } else if v > p2 {
                    p2 = v;
                }
            }
            hard_ch[i] = ungray(b1 as u8);
            self.row_mean[i] = p.iter().sum::<f32>() / 64.0;
            rel_ch[i] = p1 / p2.max(1e-9);
        }
        let hard = deinterleave(&hard_ch);
        let mut order = [0u8; CODE_SYMBOLS]; // positions, least reliable first
        for (k, o) in order.iter_mut().enumerate() {
            *o = k as u8;
        }
        let rel = |k: u8| rel_ch[interleaved_index(k as usize)];
        for i in 1..CODE_SYMBOLS {
            let mut j = i;
            while j > 0 && rel(order[j - 1]) > rel(order[j]) {
                order.swap(j - 1, j);
                j -= 1;
            }
        }
        let synd = rs::syndromes(&hard);
        self.seed = (col as u32).wrapping_mul(2_654_435_761) ^ (t0 as u32 + 1);

        let mut eras = [0u8; MAX_ERASURES];
        let fixed = MAX_ERASURES / 4 + 1; // 0, 4, ... 48
        let total = fixed as u32 + self.trials;
        for trial in 0..total {
            let ne = if (trial as usize) < fixed {
                let n = 4 * trial as usize;
                eras[..n].copy_from_slice(&order[..n]);
                n
            } else {
                let mut n = 0;
                for (r, &k) in order.iter().enumerate() {
                    // Erase the unreliable often and the reliable rarely.
                    let p = if r < 30 {
                        245
                    } else if r < 57 {
                        245 - (r as u32 - 30) * 9
                    } else {
                        0
                    };
                    if n < MAX_ERASURES && (self.rand() & 255) < p {
                        eras[n] = k;
                        n += 1;
                    }
                }
                n
            };
            let Some(d) = rs::decode(&hard, &synd, &eras[..ne]) else {
                continue;
            };
            let cw = d.codeword;
            // A constant word is a codeword; flat rows (cleared cells) give it.
            if cw.iter().all(|&v| v == cw[0]) {
                continue;
            }
            // Each tone's power over its symbol's mean: 1 on average for a
            // tone chosen at random, whatever else is on the band.
            let mut zall = 0.0f32;
            let mut zfree = 0.0f32;
            let mut nfree = 0u32;
            let mut sum = 0.0f32;
            let mut nhard = 0u8;
            let mut erased = 0u64;
            for &e in &eras[..ne] {
                erased |= 1u64 << e;
            }
            for k in 0..CODE_SYMBOLS {
                let i = interleaved_index(k);
                let p = self.pw[i][gray(cw[k]) as usize];
                let z = (p / self.row_mean[i].max(1e-9)).min(ZCLIP);
                sum += p;
                zall += z;
                let changed = cw[k] != hard[k];
                if changed {
                    nhard += 1;
                }
                if changed || erased & (1u64 << k) != 0 {
                    zfree += z;
                    nfree += 1;
                }
            }
            zall /= CODE_SYMBOLS as f32;
            if nfree > 0 {
                zfree /= nfree as f32;
            }
            if zall < ACCEPT_ALL || (nfree >= FREE_MIN && zfree < ACCEPT_FREE) {
                continue;
            }
            let ratio = sum / CODE_SYMBOLS as f32 / noise;
            let msg = rs::message_of(&cw);
            let Ok(text) = unpack(Packed::from_symbols(&msg)) else {
                continue;
            };
            let snr = 10.0 * libm::log10f((ratio - 1.0).max(1e-3))
                + 10.0 * libm::log10f(crate::TONE_HZ / 2500.0);
            return Some((
                Decode {
                    text,
                    freq_hz: (self.bin0 + col) as f32 * BIN_HZ,
                    dt_s: frame_start(t0) as f32 / 11025.0 - crate::START_S,
                    snr_db: snr,
                    sync: 0.0,
                    erasures: ne as u8,
                    hard_errors: nhard,
                },
                msg,
                ratio - 1.0,
            ));
        }
        None
    }
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

/// Radix-2 FFT of 8192 points, `tw[k] = e^{-2 pi j k / 8192}`.
fn fft(re: &mut [f32; NFFT], im: &mut [f32; NFFT], tw: &[(f32, f32); NFFT / 2]) {
    let bits = NFFT.trailing_zeros();
    for i in 0..NFFT {
        let j = ((i as u32).reverse_bits() >> (32 - bits)) as usize;
        if j > i {
            re.swap(i, j);
            im.swap(i, j);
        }
    }
    let mut len = 2;
    while len <= NFFT {
        let step = NFFT / len;
        for start in (0..NFFT).step_by(len) {
            for k in 0..len / 2 {
                let (wr, wi) = tw[k * step];
                let (a, b) = (start + k, start + k + len / 2);
                let tr = re[b] * wr - im[b] * wi;
                let ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
        len *= 2;
    }
}
