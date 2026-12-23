//! JT9 receiver: one minute of 12 kHz audio in, decoded messages out.
//!
//! 1. The audio is read at 12000 x 8192 / 6912 Hz (cubic interpolation at
//!    exact positions: sample `m` is at 12 kHz position `27 m / 32`), so a
//!    symbol is exactly 8192 samples and the tones fall on bins of an
//!    8192-point transform. Three times a symbol the last symbol's worth is
//!    zero-padded to 16384 points and transformed: bins half a tone apart
//!    (0.868 Hz), kept as 8-bit decibels. 285 frames cover 55 s; 2048 bins
//!    cover 1778 Hz; no audio is kept.
//! 2. [`Receiver::finish`] scores every start (a third of a symbol apart,
//!    0 to 5.8 s into the minute) and frequency against the 16 sync
//!    symbols: the sync tone's mean power in them less its mean in the 69
//!    data symbols, over the noise floor. Local peaks over +-3 bins,
//!    strongest first, are the candidates.
//! 3. For a candidate the eight data tones of each data symbol give three
//!    soft bits (Gray code undone: for each bit, the strongest tone
//!    amplitude among values with the bit set less that among values with
//!    it clear), which the Fano decoder ([`crate::fano`]) turns into the
//!    72 message bits.
//! 4. JT9 has no CRC: a decode is kept only if it unpacks, the Fano path
//!    scores at least [`MIN_SCORE`] a bit, and the re-encoded tones carry
//!    the signal (each over its symbol's mean, clipped at 8, averaging at
//!    least [`ACCEPT`]). Decodes are cleared from the spectrogram, and an
//!    overlapping one within 10 dB of a stronger one is dropped as a ghost.
//!
//! No allocation; zeroed memory is a valid receiver with the settings of
//! [`Receiver::new`].

use crate::message::{unpack, Text};
use crate::{fano, gray, packed_of, tones, CHANNEL_BITS, DATA_AT, DATA_SYMBOLS, SYMBOLS, SYNC_AT};

pub const SAMPLE_RATE: u32 = 12_000;
const WIN: usize = 8192;
const NFFT: usize = 16384;
const PER_SYM: usize = 3;
/// Frames kept (thirds of a symbol).
pub const HOPS: usize = 285;
/// Half-tone bins kept: 1778 Hz.
pub const BINS: usize = 2048;
const RING: usize = 8192;
/// Internal sample rate (8192 samples a symbol).
const RATE: f32 = 12_000.0 * 8192.0 / 6912.0;
/// Hz per bin (half the tone spacing).
pub const BIN_HZ: f32 = RATE / NFFT as f32;
/// Frame 5 starts 1 s into the minute (14222 internal samples).
const PHASE: usize = 14_222 - 5 * WIN / PER_SYM;
const TX_HOPS: usize = PER_SYM * (SYMBOLS - 1) + 1;
pub const MAX_DECODES: usize = 16;
pub const MAX_CANDIDATES: usize = 64;
/// Weakest sync score tried by default.
pub const SYNC_MIN: f32 = 1.5;
/// Least Fano path score per input bit.
pub const MIN_SCORE: f32 = -0.1;
/// Least mean of a decode's tones over their symbols' means.
pub const ACCEPT: f32 = 2.0;
const ZCLIP: f32 = 8.0;
const GHOST: f32 = 0.1;
/// Fano steps per candidate by default.
pub const DEFAULT_STEPS: u32 = 200_000;
const LLR_SCALE: f32 = 2.5;
const FLOOR_HALF: usize = 128;

const fn frame_start(h: usize) -> usize {
    h * WIN / PER_SYM + PHASE
}

/// One decoded message.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Decode {
    pub text: Text,
    /// Audio frequency of the sync tone, Hz.
    pub freq_hz: f32,
    /// Start against 1 s into the minute, seconds.
    pub dt_s: f32,
    /// Signal to noise in 2500 Hz, dB (estimate).
    pub snr_db: f32,
    pub sync: f32,
    /// Fano path score per bit.
    pub score: f32,
}

const EMPTY: Decode = Decode {
    text: Text::EMPTY,
    freq_hz: 0.0,
    dt_s: 0.0,
    snr_db: 0.0,
    sync: 0.0,
    score: 0.0,
};

#[derive(Clone, Copy)]
struct Candidate {
    col: usize,
    t0: usize,
    score: f32,
}

/// The receiver. About 800 kB; put it in static memory.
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
    med: [u8; BINS],
    best: [f32; BINS],
    best_t0: [u16; BINS],
    ready: bool,
    init: bool,
    bin0: usize,
    search_lo: usize,
    search_hi: usize,
    steps: u32,
    sync_min: f32,
    decodes: [Decode; MAX_DECODES],
    levels: [f32; MAX_DECODES],
    n_dec: usize,
    n_cand: usize,
}

impl Receiver {
    /// A receiver searching 1000..2700 Hz. Large: prefer zeroed static
    /// memory.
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
            med: [0; BINS],
            best: [0.0; BINS],
            best_t0: [0; BINS],
            ready: false,
            init: true,
            bin0: 0,
            search_lo: 0,
            search_hi: 0,
            steps: DEFAULT_STEPS,
            sync_min: SYNC_MIN,
            decodes: [EMPTY; MAX_DECODES],
            levels: [0.0; MAX_DECODES],
            n_dec: 0,
            n_cand: 0,
        };
        r.set_range(1000, 2700);
        r
    }

    const fn set_range(&mut self, fmin_hz: u32, fmax_hz: u32) {
        let lo = (fmin_hz as f32 / BIN_HZ) as usize;
        let bin0 = lo.saturating_sub(4);
        let hi = (fmax_hz as f32 / BIN_HZ) as usize;
        let top = BINS - 1 - 2 * 8 - 2;
        let mut s_hi = hi.saturating_sub(bin0);
        if s_hi > top {
            s_hi = top;
        }
        let s_lo = lo - bin0;
        self.bin0 = bin0;
        self.search_lo = s_lo;
        self.search_hi = if s_hi < s_lo { s_lo } else { s_hi };
    }

    fn defaults(&mut self) {
        if !self.init {
            self.set_range(1000, 2700);
            self.steps = DEFAULT_STEPS;
            self.sync_min = SYNC_MIN;
            self.init = true;
        }
    }

    /// The sync tone's search range, Hz (100..=5500). The top is lowered
    /// to keep the 1778 Hz kept: see [`search_range_hz`](Self::search_range_hz).
    pub fn configure(&mut self, fmin_hz: u32, fmax_hz: u32) {
        self.defaults();
        let lo = fmin_hz.clamp(100, 5500);
        self.set_range(lo, fmax_hz.clamp(lo, 5500));
    }

    pub fn search_range_hz(&self) -> (f32, f32) {
        (
            (self.bin0 + self.search_lo) as f32 * BIN_HZ,
            (self.bin0 + self.search_hi) as f32 * BIN_HZ,
        )
    }

    /// Fano steps per candidate (1000..=5000000).
    pub fn set_steps(&mut self, n: u32) {
        self.defaults();
        self.steps = n.clamp(1000, 5_000_000);
    }

    /// The weakest sync score a candidate needs (default [`SYNC_MIN`]).
    pub fn set_sync_min(&mut self, score: f32) {
        self.defaults();
        self.sync_min = score.max(0.0);
    }

    /// Begin a minute: call at the UTC minute, then push audio.
    pub fn start(&mut self) {
        self.defaults();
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
        self.n_in = 0;
        self.hops = 0;
        self.n_dec = 0;
        self.n_cand = 0;
        self.ring = [0; RING];
    }

    pub fn seconds(&self) -> u32 {
        self.n_in / SAMPLE_RATE
    }

    pub fn frames(&self) -> usize {
        self.hops
    }

    pub fn candidates(&self) -> usize {
        self.n_cand
    }

    fn needed(h: usize) -> u32 {
        let last = (frame_start(h) + WIN - 1) as u64;
        ((last * 27) / 32) as u32 + 3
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
            let m = ((frame_start(h) + k) as u64) * 27;
            let i = (m / 32) as i64;
            let t = (m % 32) as f32 / 32.0;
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

    /// Decode the minute: how many messages (see [`decodes`](Self::decodes)).
    pub fn finish(&mut self) -> usize {
        self.n_dec = 0;
        self.n_cand = 0;
        if !self.ready || self.hops < TX_HOPS {
            return 0;
        }
        let hops = self.hops;
        // Noise floor: bins' medians over time, 30th percentile over +-128.
        for c in 0..BINS {
            let mut hist = [0u32; 256];
            for row in &self.wf[..hops] {
                hist[row[c] as usize] += 1;
            }
            let mut acc = 0u32;
            self.med[c] = 255;
            for (v, &n) in hist.iter().enumerate() {
                acc += n;
                if 2 * acc as usize >= hops {
                    self.med[c] = v as u8;
                    break;
                }
            }
        }
        let mut hist = [0u32; 256];
        let mut in_win = 0u32;
        let (mut a, mut b) = (0usize, 0usize);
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
        // Sync scores.
        let (lo, hi) = (self.search_lo, self.search_hi);
        for c in lo..=hi {
            self.best[c] = f32::MIN;
        }
        for t0 in 0..=hops - TX_HOPS {
            for c in lo..=hi {
                self.re[c] = 0.0;
                self.im[c] = 0.0;
            }
            for &k in SYNC_AT.iter() {
                let row = &self.wf[t0 + PER_SYM * k as usize];
                for (acc, &v) in self.re[lo..=hi].iter_mut().zip(&row[lo..=hi]) {
                    *acc += self.lin[v as usize];
                }
            }
            for &k in DATA_AT.iter() {
                let row = &self.wf[t0 + PER_SYM * k as usize];
                for (acc, &v) in self.im[lo..=hi].iter_mut().zip(&row[lo..=hi]) {
                    *acc += self.lin[v as usize];
                }
            }
            for c in lo..=hi {
                let m = (self.re[c] / 16.0 - self.im[c] / DATA_SYMBOLS as f32) / self.noise[c];
                if m > self.best[c] {
                    self.best[c] = m;
                    self.best_t0[c] = t0 as u16;
                }
            }
        }
        // Candidates.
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
            let cleared = SYNC_AT
                .iter()
                .filter(|&&k| self.wf[cand.t0 + PER_SYM * k as usize][cand.col] == 0)
                .count();
            if 2 * cleared > SYNC_AT.len() {
                continue;
            }
            let Some((mut d, t, level)) = self.decode_at(cand.col, cand.t0) else {
                continue;
            };
            self.wipe(cand.col, cand.t0, &t, level);
            d.sync = cand.score;
            self.add(d, level);
        }
        self.n_dec
    }

    /// The decodes of the last [`finish`](Self::finish).
    pub fn decodes(&self) -> &[Decode] {
        &self.decodes[..self.n_dec]
    }

    fn add(&mut self, d: Decode, level: f32) {
        let width = 9.0 * crate::TONE_HZ;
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

    /// Clear a decoded signal's cells (and its leakage, as for JT65).
    fn wipe(&mut self, col: usize, t0: usize, t: &[u8; SYMBOLS], level: f32) {
        let w = ((2.0 * libm::sqrtf(level.max(0.0)) / core::f32::consts::PI) as usize).clamp(2, 64);
        for (k, &tone) in t.iter().enumerate() {
            let c = col + 2 * tone as usize;
            let f = t0 + PER_SYM * k;
            for h in f.saturating_sub(PER_SYM - 1)..=(f + PER_SYM - 1).min(self.hops - 1) {
                for b in c.saturating_sub(w)..=(c + w).min(BINS - 1) {
                    self.wf[h][b] = 0;
                }
            }
        }
    }

    fn decode_at(&mut self, col: usize, t0: usize) -> Option<(Decode, [u8; SYMBOLS], f32)> {
        let mut p = [[0.0f32; 8]; DATA_SYMBOLS];
        for (i, &pos) in DATA_AT.iter().enumerate() {
            let row = &self.wf[t0 + PER_SYM * pos as usize];
            for (g, pg) in p[i].iter_mut().enumerate() {
                let v = row[col + 2 * (g + 1)];
                *pg = self.lin[v as usize];
            }
        }
        // Soft bits: tone amplitudes, Gray code undone.
        let mut soft = [0.0f32; CHANNEL_BITS];
        let mut sum = 0.0f32;
        for (i, pi) in p.iter().enumerate() {
            let mut a = [0.0f32; 8];
            for (v, av) in a.iter_mut().enumerate() {
                *av = libm::sqrtf(pi[gray(v as u8) as usize]);
            }
            for n in 0..3 {
                let (mut m1, mut m0) = (0.0f32, 0.0f32);
                for (v, &av) in a.iter().enumerate() {
                    if (v >> (2 - n)) & 1 == 1 {
                        m1 = m1.max(av);
                    } else {
                        m0 = m0.max(av);
                    }
                }
                soft[3 * i + n] = m1 - m0;
                sum += libm::fabsf(m1 - m0);
            }
        }
        let mean = sum / (3 * DATA_SYMBOLS) as f32;
        if mean <= 0.0 {
            return None;
        }
        for s in soft.iter_mut() {
            *s *= LLR_SCALE / mean;
        }
        let d = fano::decode(&soft, self.steps)?;
        if d.score < MIN_SCORE {
            return None;
        }
        let packed = packed_of(&d.bits);
        let text = unpack(packed).ok()?;
        // The re-encoded tones must carry the signal.
        let t = tones(packed);
        let mut z = 0.0f32;
        for (i, &pos) in DATA_AT.iter().enumerate() {
            let g = (t[pos as usize] - 1) as usize;
            let row_mean = p[i].iter().sum::<f32>() / 8.0;
            z += (p[i][g] / row_mean.max(1e-9)).min(ZCLIP);
        }
        z /= DATA_SYMBOLS as f32;
        if z < ACCEPT {
            return None;
        }
        // Signal power for the estimate: each tone's strongest neighbouring
        // half-bin (a tone between bins is not undercounted). Noise: the
        // median of the other tones' cells, leaving out the two next to the
        // signal's (its leakage), as the mean of an exponential.
        let mut s = 0.0f32;
        let mut hist = [0u32; 256];
        let mut cells = 0u32;
        for &pos in DATA_AT.iter() {
            let row = &self.wf[t0 + PER_SYM * pos as usize];
            let tone = t[pos as usize] as usize;
            let c = col + 2 * tone;
            let v = row[c - 1].max(row[c]).max(row[(c + 1).min(BINS - 1)]);
            s += self.lin[v as usize];
            for other in 1..=8usize {
                if other.abs_diff(tone) > 1 {
                    hist[row[col + 2 * other] as usize] += 1;
                    cells += 1;
                }
            }
        }
        let mut acc = 0u32;
        let mut med = 255usize;
        for (v, &n) in hist.iter().enumerate() {
            acc += n;
            if 2 * acc >= cells {
                med = v;
                break;
            }
        }
        let noise = self.lin[med] / core::f32::consts::LN_2;
        let level = s / DATA_SYMBOLS as f32 / noise - 1.0;
        let snr =
            10.0 * libm::log10f(level.max(1e-3)) + 10.0 * libm::log10f(crate::TONE_HZ / 2500.0);
        Some((
            Decode {
                text,
                freq_hz: (self.bin0 + col) as f32 * BIN_HZ,
                dt_s: frame_start(t0) as f32 / RATE - 1.0,
                snr_db: snr,
                sync: 0.0,
                score: d.score,
            },
            t,
            level,
        ))
    }
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

/// Radix-2 FFT of 16384 points, `tw[k] = e^{-2 pi j k / 16384}`.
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
