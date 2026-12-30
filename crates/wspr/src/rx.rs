//! WSPR receive front end: audio in, decoded spots out.
//!
//! Audio is 12 kHz, 16-bit, from the start of a two-minute slot (the
//! caller starts a [`Receiver`] on an even UTC minute). Nothing is kept but
//! a spectrogram, so the audio streams through:
//!
//! 1. The audio is mixed down by 1500 Hz (at 12 kHz that is an eight-entry
//!    table) and low-pass filtered and decimated by 32 to a complex stream
//!    at 375 Hz. One WSPR symbol, 8192 samples at 12 kHz, is then exactly
//!    256 samples.
//! 2. Every quarter symbol, the last 256 samples go through a 512-point FFT.
//!    The bins are 0.732 Hz apart and the four tones sit two bins apart, so
//!    the spectrogram has a tone's energy at every quarter symbol of timing
//!    and every half tone of frequency.
//! 3. [`Receiver::finish`] scores every start time and frequency against
//!    the known 162-bit sync pattern (the low bit of each symbol tells odd
//!    tones from even), takes the best peaks, reads the four tone energies
//!    of each symbol and gives them to [`crate::decode`].
//!
//! Not handled: frequency drift during the two minutes, and signals closer
//! than about 3 Hz. Both cost some decodes.
//!
//! No allocation. The struct is large (about 1 MB); put it in static memory.

use crate::decode::{decode_raw, soft_from_energies};
use crate::{encode, unpack, Packed, SYMBOLS, SYNC};

/// Audio sample rate this front end expects.
pub const SAMPLE_RATE: u32 = 12_000;
const DECIM: usize = 32;
const TAPS: usize = 12 * DECIM;
/// Complex samples per symbol after decimation.
const SYM: usize = 256;
/// New spectrogram frame every quarter symbol.
const HOP: usize = SYM / 4;
const FFT_N: usize = 512;
/// Stored bins: 0 Hz at the middle, +-150 bins = +-110 Hz.
pub const BINS: usize = 301;
const CENTER: usize = 150;
/// Hz per bin.
pub const BIN_HZ: f32 = 375.0 / FFT_N as f32;
/// Frames held: a 120 s slot gives 700.
pub const FRAMES: usize = 700;
/// Latest start (in frames, 0.171 s each) tried: about 8 s after the slot
/// begins, 7 s later than the nominal 1 s.
const MAX_START: usize = 48;
/// Peaks tried per slot.
const MAX_CANDIDATES: usize = 24;
pub const MAX_SPOTS: usize = 16;
/// Search effort per decode attempt.
const STEPS: u32 = 60_000;
/// Linear-drift tracks tried per candidate, as the total frequency walk over
/// the whole transmission in half-tone bins (0.732 Hz each). A warming HF
/// oscillator can drift a few Hz over the two minutes; read at one fixed bin
/// the signal would walk off it and the decode fail, so the tones are read
/// along a drifting track and the best-matching track is decoded. +-6.5 bins
/// is about +-4.8 Hz, in 0.5-bin (0.37 Hz) steps.
const DRIFT_STEP: f32 = 0.5;
const N_DRIFT: usize = 27;
/// Drift tracks actually decoded, highest sync-match first (the rest only
/// scored). Keeping this small bounds the decode work.
const MAX_DRIFT_TRY: usize = 2;

/// One decoded signal.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Spot {
    pub message: crate::Message,
    /// Audio frequency of the lowest tone, Hz (add the dial frequency; the
    /// signal's centre is 2.2 Hz higher).
    pub freq_hz: f32,
    /// Start time relative to the nominal one second into the slot, seconds.
    pub dt_s: f32,
    /// Signal to noise in 2500 Hz, dB (estimated, like WSJT's number).
    pub snr_db: f32,
}

/// One decoded signal before its 50 bits are read as a WSPR message (see
/// [`Receiver::finish_raw`]).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct RawSpot {
    pub packed: Packed,
    /// As [`Spot::freq_hz`].
    pub freq_hz: f32,
    /// As [`Spot::dt_s`].
    pub dt_s: f32,
    /// As [`Spot::snr_db`].
    pub snr_db: f32,
}

pub struct Receiver {
    // Front end
    h: [f32; TAPS],
    hist_i: [f32; TAPS],
    hist_q: [f32; TAPS],
    head: usize,
    n_in: usize,
    // Baseband ring for the FFT
    ring_i: [f32; SYM],
    ring_q: [f32; SYM],
    n_bb: usize,
    tw: [(f32, f32); FFT_N / 2],
    // Spectrogram
    spec: [[f32; BINS]; FRAMES],
    frames: usize,
    // Search scratch
    score: [[f32; BINS]; MAX_START + 1],
    ready: bool,
}

/// The value that would be at `k` if `v` were sorted (`v` is reordered).
/// Without recursion, so that the stack it takes is known.
fn kth(v: &mut [f32], k: usize) -> f32 {
    let (mut lo, mut hi) = (0, v.len() - 1);
    while lo < hi {
        let pivot = v[lo + (hi - lo) / 2];
        // Three parts: less, equal (lt..i) and greater.
        let (mut lt, mut i, mut gt) = (lo, lo, hi + 1);
        while i < gt {
            if v[i] < pivot {
                v.swap(lt, i);
                lt += 1;
                i += 1;
            } else if v[i] > pivot {
                gt -= 1;
                v.swap(i, gt);
            } else {
                i += 1;
            }
        }
        if k < lt {
            hi = lt - 1;
        } else if k >= gt {
            lo = gt;
        } else {
            return pivot;
        }
    }
    v[k]
}

impl Receiver {
    pub const fn new() -> Self {
        Receiver {
            h: [0.0; TAPS],
            hist_i: [0.0; TAPS],
            hist_q: [0.0; TAPS],
            head: 0,
            n_in: 0,
            ring_i: [0.0; SYM],
            ring_q: [0.0; SYM],
            n_bb: 0,
            tw: [(0.0, 0.0); FFT_N / 2],
            spec: [[0.0; BINS]; FRAMES],
            frames: 0,
            score: [[0.0; BINS]; MAX_START + 1],
            ready: false,
        }
    }

    /// Prepare for a new slot (call once at the start of every two minutes,
    /// on an even UTC minute, then feed audio from that instant).
    pub fn start(&mut self) {
        if !self.ready {
            // Hamming-windowed sinc, cut-off 187.5 Hz, unity gain at DC.
            let fc = 187.5 / SAMPLE_RATE as f32;
            let m = (TAPS - 1) as f32 / 2.0;
            let mut sum = 0.0;
            for (k, h) in self.h.iter_mut().enumerate() {
                let x = k as f32 - m;
                let sinc = if x == 0.0 {
                    2.0 * fc
                } else {
                    libm::sinf(2.0 * core::f32::consts::PI * fc * x) / (core::f32::consts::PI * x)
                };
                let w = 0.54
                    - 0.46 * libm::cosf(2.0 * core::f32::consts::PI * k as f32 / (TAPS - 1) as f32);
                *h = sinc * w;
                sum += *h;
            }
            for h in self.h.iter_mut() {
                *h /= sum;
            }
            for (k, t) in self.tw.iter_mut().enumerate() {
                let a = -2.0 * core::f32::consts::PI * k as f32 / FFT_N as f32;
                *t = (libm::cosf(a), libm::sinf(a));
            }
            self.ready = true;
        }
        self.hist_i = [0.0; TAPS];
        self.hist_q = [0.0; TAPS];
        self.ring_i = [0.0; SYM];
        self.ring_q = [0.0; SYM];
        self.head = 0;
        self.n_in = 0;
        self.n_bb = 0;
        self.frames = 0;
    }

    /// Seconds of audio taken so far.
    pub fn seconds(&self) -> u32 {
        (self.n_in / SAMPLE_RATE as usize) as u32
    }

    /// Feed audio. Samples past the end of the slot are ignored.
    pub fn push(&mut self, x: &[i16]) {
        // 1500 Hz at 12 kHz repeats every eight samples.
        use core::f32::consts::FRAC_1_SQRT_2 as H;
        const C: [f32; 8] = [1.0, H, 0.0, -H, -1.0, -H, 0.0, H];
        const S: [f32; 8] = [0.0, H, 1.0, H, 0.0, -H, -1.0, -H];
        for &v in x {
            if self.frames >= FRAMES {
                return;
            }
            let v = v as f32;
            let k = self.n_in & 7;
            self.hist_i[self.head] = v * C[k];
            self.hist_q[self.head] = -v * S[k];
            self.head = (self.head + 1) % TAPS;
            self.n_in += 1;
            if self.n_in.is_multiple_of(DECIM) {
                let (mut si, mut sq) = (0.0f32, 0.0f32);
                for j in 0..TAPS {
                    let idx = (self.head + TAPS - 1 - j) % TAPS;
                    si += self.h[j] * self.hist_i[idx];
                    sq += self.h[j] * self.hist_q[idx];
                }
                self.baseband(si, sq);
            }
        }
    }

    fn baseband(&mut self, i: f32, q: f32) {
        self.ring_i[self.n_bb % SYM] = i;
        self.ring_q[self.n_bb % SYM] = q;
        self.n_bb += 1;
        if self.n_bb >= SYM && (self.n_bb - SYM).is_multiple_of(HOP) {
            let f = (self.n_bb - SYM) / HOP;
            if f < FRAMES {
                self.frame(f);
                self.frames = f + 1;
            }
        }
    }

    /// FFT of the last symbol's worth of baseband samples into frame `f`.
    fn frame(&mut self, f: usize) {
        let mut re = [0.0f32; FFT_N];
        let mut im = [0.0f32; FFT_N];
        // Oldest sample first.
        for k in 0..SYM {
            let idx = (self.n_bb + k) % SYM;
            re[k] = self.ring_i[idx];
            im[k] = self.ring_q[idx];
        }
        fft(&mut re, &mut im, &self.tw);
        for (j, o) in self.spec[f].iter_mut().enumerate() {
            let k = (j + FFT_N - CENTER) % FFT_N;
            *o = re[k] * re[k] + im[k] * im[k];
        }
    }

    /// Frames of spectrogram so far.
    pub fn frames(&self) -> usize {
        self.frames
    }

    /// Search what has been heard and decode what can be. Spots are written
    /// to `out`; the count is returned.
    pub fn finish(&mut self, out: &mut [Option<Spot>; MAX_SPOTS]) -> usize {
        *out = [None; MAX_SPOTS];
        let mut raw = [None; MAX_SPOTS];
        let n = self.finish_raw(|p| unpack(p).is_some(), &mut raw);
        let mut k = 0;
        for r in raw.iter().take(n).flatten() {
            if let Some(message) = unpack(r.packed) {
                out[k] = Some(Spot {
                    message,
                    freq_hz: r.freq_hz,
                    dt_s: r.dt_s,
                    snr_db: r.snr_db,
                });
                k += 1;
            }
        }
        k
    }

    /// As [`Receiver::finish`], for formats that carry other contents in
    /// WSPR's 50 bits: a decode counts when `accept` takes its bits (for
    /// plain WSPR, when they unpack as a type 1 message; `finish` is this
    /// with that test). The bits come back as decoded.
    pub fn finish_raw(
        &mut self,
        accept: impl Fn(Packed) -> bool,
        out: &mut [Option<RawSpot>; MAX_SPOTS],
    ) -> usize {
        *out = [None; MAX_SPOTS];
        let last_start = self
            .frames
            .saturating_sub(4 * (SYMBOLS - 1) + 1)
            .min(MAX_START);
        if self.frames < 4 * SYMBOLS {
            return 0;
        }
        // Score every start and frequency against the sync pattern.
        for s in 0..=last_start {
            for b in 0..BINS - 6 {
                let mut m = 0.0;
                for (i, &p) in SYNC.iter().enumerate() {
                    let r = &self.spec[s + 4 * i];
                    let p = p as usize;
                    // Tones of the sync parity against tones of the other.
                    m +=
                        r[b + 2 * p] + r[b + 2 * (p + 2)] - r[b + 2 * (1 - p)] - r[b + 2 * (3 - p)];
                }
                self.score[s][b] = m;
            }
        }
        let noise = self.noise_per_bin();
        let mut n_out = 0;
        for _ in 0..MAX_CANDIDATES {
            // Best remaining peak.
            let (mut bs, mut bb, mut best) = (0, 0, f32::MIN);
            for s in 0..=last_start {
                for b in 0..BINS - 6 {
                    if self.score[s][b] > best {
                        best = self.score[s][b];
                        bs = s;
                        bb = b;
                    }
                }
            }
            if best <= 0.0 {
                break;
            }
            // Take it out of the running, with its neighbours.
            for s in bs.saturating_sub(3)..=(bs + 3).min(last_start) {
                for b in bb.saturating_sub(3)..=(bb + 3).min(BINS - 7) {
                    self.score[s][b] = f32::MIN;
                }
            }
            // Try it, then its neighbours in time and frequency.
            let tries = [(0i32, 0i32), (1, 0), (-1, 0), (0, 1), (0, -1)];
            for (ds, db) in tries {
                let (s, b) = (bs as i32 + ds, bb as i32 + db);
                if s < 0
                    || b < 0
                    || s as usize + 4 * (SYMBOLS - 1) >= self.frames
                    || b as usize > BINS - 7
                {
                    continue;
                }
                if let Some(spot) = self.try_decode(s as usize, b as usize, noise, &accept) {
                    // The same bits are the same message (type 1 unpacking
                    // is one to one).
                    let dup = out.iter().flatten().any(|o| o.packed == spot.packed);
                    if !dup && n_out < MAX_SPOTS {
                        out[n_out] = Some(spot);
                        n_out += 1;
                    }
                    break;
                }
            }
        }
        n_out
    }

    /// Mean noise energy per bin: the median of a sample of the whole
    /// spectrogram (signals take up a small part of it) divided by ln 2,
    /// since noise energy is exponentially distributed.
    fn noise_per_bin(&self) -> f32 {
        let mut v = [0.0f32; 4096];
        let total = self.frames * BINS;
        let n = v.len();
        for (k, o) in v.iter_mut().enumerate() {
            let i = k * total / n;
            *o = self.spec[i / BINS][i % BINS];
        }
        (kth(&mut v, n / 2) / core::f32::consts::LN_2).max(1e-9)
    }

    /// Bin offset of symbol `i` on a track whose total frequency walk over
    /// the transmission is `shift` half-tone bins, centred so the mid symbol
    /// sits on bin 0 (the frequency a fixed-bin reading peaks at).
    fn drift_offset(shift: f32, i: usize) -> i32 {
        let center = (SYMBOLS - 1) as f32 / 2.0;
        libm::roundf(shift * (i as f32 - center) / (SYMBOLS - 1) as f32) as i32
    }

    /// How well a drift track at (`s`, `b`, `shift`) matches the sync vector:
    /// the sync tones' energy less the other pair's, summed over the symbols.
    /// `f32::NEG_INFINITY` if the track leaves the stored bins.
    fn drift_sync_score(&self, s: usize, b: usize, shift: f32) -> f32 {
        let mut m = 0.0;
        for (i, &p) in SYNC.iter().enumerate() {
            let off = Self::drift_offset(shift, i);
            let bi = b as i32 + off;
            if bi < 0 || bi as usize + 6 >= BINS {
                return f32::NEG_INFINITY;
            }
            let bi = bi as usize;
            let r = &self.spec[s + 4 * i];
            let p = p as usize;
            m += r[bi + 2 * p] + r[bi + 2 * (p + 2)] - r[bi + 2 * (1 - p)] - r[bi + 2 * (3 - p)];
        }
        m
    }

    fn try_decode(
        &self,
        s: usize,
        b: usize,
        noise: f32,
        accept: &impl Fn(Packed) -> bool,
    ) -> Option<RawSpot> {
        // Score every drift track; decode the best few. A non-drifting signal
        // scores best at shift 0, so it is tried first and nothing is lost.
        let mut scored = [(0usize, f32::NEG_INFINITY); N_DRIFT];
        for (k, o) in scored.iter_mut().enumerate() {
            let shift = (k as f32 - (N_DRIFT - 1) as f32 / 2.0) * DRIFT_STEP;
            *o = (k, self.drift_sync_score(s, b, shift));
        }
        // Partial selection of the top MAX_DRIFT_TRY by score (small N).
        for i in 0..MAX_DRIFT_TRY.min(N_DRIFT) {
            let mut best = i;
            for j in i + 1..N_DRIFT {
                if scored[j].1 > scored[best].1 {
                    best = j;
                }
            }
            scored.swap(i, best);
        }
        for &(k, sc) in scored.iter().take(MAX_DRIFT_TRY) {
            if sc == f32::NEG_INFINITY {
                continue;
            }
            let shift = (k as f32 - (N_DRIFT - 1) as f32 / 2.0) * DRIFT_STEP;
            if let Some(spot) = self.try_decode_track(s, b, shift, noise, accept) {
                return Some(spot);
            }
        }
        None
    }

    /// Read the four tone energies of each symbol along the drift track and
    /// decode them.
    fn try_decode_track(
        &self,
        s: usize,
        b: usize,
        shift: f32,
        noise: f32,
        accept: &impl Fn(Packed) -> bool,
    ) -> Option<RawSpot> {
        let mut e = [[0.0f32; 4]; SYMBOLS];
        for (i, row) in e.iter_mut().enumerate() {
            let off = Self::drift_offset(shift, i);
            let bi = b as i32 + off;
            if bi < 0 || bi as usize + 6 >= BINS {
                return None;
            }
            let bi = bi as usize;
            let r = &self.spec[s + 4 * i];
            for (k, v) in row.iter_mut().enumerate() {
                *v = r[bi + 2 * k];
            }
        }
        let d = decode_raw(&soft_from_energies(&e), STEPS)?;
        if !accept(d.packed) {
            return None;
        }
        // Signal: mean energy at the tone actually sent, less the noise in it.
        let sent = encode(d.packed);
        let sig = e
            .iter()
            .zip(&sent)
            .map(|(row, &t)| row[t as usize])
            .sum::<f32>()
            / SYMBOLS as f32;
        // Tone energy over noise per 1.4648 Hz bin, referred to 2500 Hz.
        let snr = 10.0 * libm::log10f(((sig - noise) / noise).max(1e-3))
            - 10.0 * libm::log10f(2500.0 / 1.4648);
        Some(RawSpot {
            packed: d.packed,
            freq_hz: 1500.0 + (b as f32 - CENTER as f32) * BIN_HZ,
            // Start of symbol 0 is frame s's window start; the nominal start
            // is 1 s in. The FIR's delay is about 16 ms and is ignored.
            dt_s: (s * HOP * DECIM) as f32 / SAMPLE_RATE as f32 - 1.0,
            snr_db: snr,
        })
    }
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

/// In-place radix-2 FFT of `FFT_N` points.
fn fft(re: &mut [f32; FFT_N], im: &mut [f32; FFT_N], tw: &[(f32, f32); FFT_N / 2]) {
    // Bit-reversal order.
    let bits = FFT_N.trailing_zeros();
    for i in 0..FFT_N {
        let j = (i as u32).reverse_bits() >> (32 - bits);
        let j = j as usize;
        if j > i {
            re.swap(i, j);
            im.swap(i, j);
        }
    }
    let mut len = 2;
    while len <= FFT_N {
        let step = FFT_N / len;
        for start in (0..FFT_N).step_by(len) {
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
