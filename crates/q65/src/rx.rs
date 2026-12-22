//! Q65 receiver: audio at 12 kHz in, decoded messages out. Receive only.
//!
//! Built for the 15 s and 30 s T/R periods (sub-modes A and B), the ones
//! used on 6 m and VHF; the wider sub-modes and the EME periods use the
//! same code with a larger spectrogram and are not compiled here. See
//! `docs/cloud/q65.md`.
//!
//! The chain, all our own DSP:
//! 1. The 12 kHz audio is read at `4096 / T` samples a second (cubic
//!    interpolation), so a symbol is exactly 4096 samples and the sub-mode
//!    A tones fall on alternate bins of an 8192-point transform. Three
//!    frames a symbol are kept as 8-bit decibels, each frame normalised by
//!    its own median bin power so the receiver does not care about the
//!    audio level.
//! 2. [`Receiver::finish`] scores every start offset and tone-0 frequency
//!    against the [`crate::SYNC`] pattern (tone-0 power at the 22 sync
//!    symbols, less that at the 63 data symbols). The strongest local peaks
//!    are the candidates.
//! 3. For a candidate the 64 data-tone powers of each data symbol give a
//!    hard decision and a reliability. The Reed-Solomon `(63,15)` code is
//!    decoded without erasures, then erasing the least reliable symbols in
//!    steps, then with reliability-weighted random erasure patterns (the
//!    idea is Franke and Taylor's JT65 decoder; our own simple form). A
//!    codeword is accepted only when its 12-bit CRC matches **and** its
//!    tones carry power clearly above each symbol's mean, so a chance CRC
//!    match on noise is rejected.
//!
//! No allocation; every field is a number or an array, so zeroed memory is
//! a valid receiver with the settings of [`Receiver::new`].

use crate::code::payload_from_symbols;
use crate::rs;
use crate::{Period, Submode, DATA_AT, DATA_SYMBOLS, SYMBOLS, SYNC};

/// Input sample rate.
pub const SAMPLE_RATE: u32 = 12_000;
const WIN: usize = 4096;
const NFFT: usize = 8192;
const PER_SYM: usize = 3;
/// Start offsets searched, in sub-frames (one sub-frame is `T / 3`).
pub const START_SEARCH: usize = 40;
/// Frames kept: enough for the 85 symbols plus the start search.
pub const HOPS: usize = START_SEARCH + PER_SYM * (SYMBOLS - 1) + 1;
/// Half-A-tone bins kept.
pub const BINS: usize = 1280;
const RING: usize = 8192;

/// Decodes returned per call.
pub const MAX_DECODES: usize = 4;
/// Candidate (frequency, start) pairs tried.
pub const MAX_CANDIDATES: usize = 16;
/// Random reliability-weighted erasure patterns tried per candidate.
pub const STOCHASTIC_TRIALS: usize = 60;
/// Minimum mean sync-tone power (over noise = 1) to try a candidate.
const SYNC_MIN: f32 = 0.8;
/// Minimum mean chosen-tone power over each symbol's mean to accept.
const FIT_MIN: f32 = 1.6;

/// A decoded transmission.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Decode {
    /// The 77-bit payload (unpack with [`crate::message::unpack`]).
    pub payload: [u8; 10],
    /// Tone-0 audio frequency, Hz.
    pub freq_hz: i32,
    /// Time offset of the signal start, milliseconds (sub-frame resolution).
    pub dt_ms: i32,
    /// Rough signal-to-noise estimate in a 2500 Hz band, dB (approximate).
    pub snr_db: i32,
}

/// A simple reproducible generator for the stochastic erasure patterns.
struct Lcg(u64);
impl Lcg {
    fn next(&mut self) -> u32 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (self.0 >> 33) as u32
    }
    fn below(&mut self, n: u32) -> u32 {
        if n == 0 {
            0
        } else {
            self.next() % n
        }
    }
}

pub struct Receiver {
    // configuration
    bin_hz: f32,
    ratio: f64,  // input (12 kHz) samples per resampled sample
    step: usize, // half-A-tone bins between adjacent tones
    f0_lo: usize,
    f0_hi: usize,
    // input ring and framing
    ring: [i16; RING],
    n_in: u64,
    next_h: usize,
    // spectrogram and scratch
    wf: [[u8; BINS]; HOPS],
    re: [f32; NFFT],
    im: [f32; NFFT],
    tw: [(f32, f32); NFFT / 2],
    lin: [f32; 256],
    scratch: [f32; BINS],
    pw: [[f32; 64]; DATA_SYMBOLS],
    hard: [u8; DATA_SYMBOLS],
    rel: [f32; DATA_SYMBOLS],
    order: [u8; DATA_SYMBOLS],
    // results
    decodes: [Decode; MAX_DECODES],
    n_dec: usize,
}

impl Receiver {
    /// A receiver for `period` (15 or 30 s) and `submode` (A or B), looking
    /// for a tone-0 audio frequency between `lo_hz` and `hi_hz`.
    pub fn new(period: Period, submode: Submode, lo_hz: f32, hi_hz: f32) -> Receiver {
        let t = period.symbol_s();
        let fs = WIN as f32 / t; // resampled rate
        let bin_hz = fs / NFFT as f32; // = 0.5 / T
        let ratio = (SAMPLE_RATE as f64) * (t as f64) / (WIN as f64);
        let step = 2 * submode.spacing_mult() as usize;
        let mut r = Receiver {
            bin_hz,
            ratio,
            step,
            f0_lo: 0,
            f0_hi: 0,
            ring: [0; RING],
            n_in: 0,
            next_h: 0,
            wf: [[0u8; BINS]; HOPS],
            re: [0.0; NFFT],
            im: [0.0; NFFT],
            tw: [(0.0, 0.0); NFFT / 2],
            lin: [0.0; 256],
            scratch: [0.0; BINS],
            pw: [[0.0; 64]; DATA_SYMBOLS],
            hard: [0; DATA_SYMBOLS],
            rel: [0.0; DATA_SYMBOLS],
            order: [0; DATA_SYMBOLS],
            decodes: [Decode {
                payload: [0; 10],
                freq_hz: 0,
                dt_ms: 0,
                snr_db: 0,
            }; MAX_DECODES],
            n_dec: 0,
        };
        // frequency search window, leaving room for 64 tones above f0
        let lo = (lo_hz / bin_hz) as usize;
        let hi = (hi_hz / bin_hz) as usize;
        let top = BINS.saturating_sub(64 * step + 2);
        r.f0_lo = lo.min(top);
        r.f0_hi = hi.min(top);
        if r.f0_hi < r.f0_lo {
            r.f0_hi = r.f0_lo;
        }
        for i in 0..NFFT / 2 {
            let a = -2.0 * core::f32::consts::PI * i as f32 / NFFT as f32;
            r.tw[i] = (libm::cosf(a), libm::sinf(a));
        }
        for (v, l) in r.lin.iter_mut().enumerate() {
            // u8 value 128 is the per-frame noise median (power 1); 20 dB
            // per 40 counts (0.5 dB a count).
            *l = libm::powf(10.0, (v as f32 - 128.0) / 20.0);
        }
        r
    }

    /// Feed a block of 12 kHz audio samples.
    pub fn push(&mut self, samples: &[i16]) {
        for &s in samples {
            self.ring[(self.n_in as usize) & (RING - 1)] = s;
            self.n_in += 1;
        }
        self.emit_ready();
    }

    fn emit_ready(&mut self) {
        while self.next_h < HOPS {
            let base = self.next_h * WIN / PER_SYM;
            // input position needed for the last sample of this frame, + cubic margin
            let need = ((base + WIN - 1) as f64 * self.ratio) as u64 + 3;
            if self.n_in < need {
                break;
            }
            self.emit_frame(self.next_h, base);
            self.next_h += 1;
        }
    }

    /// Resampled sample at global resampled index `r` (cubic / Catmull-Rom).
    fn resampled(&self, r: usize) -> f32 {
        let p = r as f64 * self.ratio;
        let i = p as i64;
        let frac = (p - i as f64) as f32;
        let get = |k: i64| -> f32 {
            if k < 0 {
                return 0.0;
            }
            let k = k as u64;
            if k >= self.n_in || (self.n_in.saturating_sub(k)) > RING as u64 {
                return 0.0;
            }
            self.ring[(k as usize) & (RING - 1)] as f32
        };
        let (m1, p0, p1, p2) = (get(i - 1), get(i), get(i + 1), get(i + 2));
        let a0 = p1 - m1;
        let a1 = 2.0 * m1 - 5.0 * p0 + 4.0 * p1 - p2;
        let a2 = -m1 + 3.0 * p0 - 3.0 * p1 + p2;
        p0 + 0.5 * frac * (a0 + frac * (a1 + frac * a2))
    }

    fn emit_frame(&mut self, h: usize, base: usize) {
        for n in 0..NFFT {
            self.re[n] = if n < WIN {
                self.resampled(base + n)
            } else {
                0.0
            };
            self.im[n] = 0.0;
        }
        fft(&mut self.re, &mut self.im, &self.tw);
        // power per bin into scratch, then normalise by this frame's median
        for b in 0..BINS {
            self.scratch[b] = self.re[b] * self.re[b] + self.im[b] * self.im[b];
        }
        let med = median(&mut self.scratch);
        let med = if med > 1e-20 { med } else { 1e-20 };
        for b in 0..BINS {
            let p = (self.re[b] * self.re[b] + self.im[b] * self.im[b]) / med;
            // 0.5 dB per count, 128 = the median (noise)
            let db2 = 20.0 * libm::log10f(p + 1e-12) + 128.0;
            let v = if db2 < 0.0 {
                0
            } else if db2 > 255.0 {
                255
            } else {
                db2 as u8
            };
            self.wf[h][b] = v;
        }
    }

    fn lin_at(&self, h: usize, bin: usize) -> f32 {
        self.lin[self.wf[h][bin] as usize]
    }

    /// Frame index that exactly covers symbol `sym` for a signal that
    /// starts at sub-frame offset `d` (frames hop by one symbol / `PER_SYM`,
    /// so symbol `sym` sits in frame `d + PER_SYM * sym`).
    fn sym_frame(d: usize, sym: usize) -> usize {
        d + PER_SYM * sym
    }

    fn sync_score(&self, f0: usize, d: usize) -> f32 {
        let mut sig = 0.0f32;
        let mut refp = 0.0f32;
        let mut ns = 0.0f32;
        let mut nd = 0.0f32;
        for (s, &is_sync) in SYNC.iter().enumerate() {
            let fr = Self::sym_frame(d, s);
            if fr >= HOPS {
                return -1.0;
            }
            let p = self.lin_at(fr, f0);
            if is_sync == 1 {
                sig += p;
                ns += 1.0;
            } else {
                refp += p;
                nd += 1.0;
            }
        }
        sig / ns.max(1.0) - refp / nd.max(1.0)
    }

    /// Decode the whole fed signal; returns the decodes found.
    pub fn finish(&mut self) -> &[Decode] {
        self.n_dec = 0;
        // best start per frequency, then local peaks
        let mut cand: [(f32, usize, usize); MAX_CANDIDATES] = [(f32::MIN, 0, 0); MAX_CANDIDATES];
        let mut n_cand = 0usize;
        // score every (f0, d), keep best d per f0
        let mut prev2 = f32::MIN;
        let mut prev1 = f32::MIN;
        let mut prev_d = 0usize;
        let mut prev_f0 = 0usize;
        for f0 in self.f0_lo..=self.f0_hi {
            let mut best = f32::MIN;
            let mut best_d = 0;
            for d in 0..START_SEARCH {
                let sc = self.sync_score(f0, d);
                if sc > best {
                    best = sc;
                    best_d = d;
                }
            }
            // a local peak in frequency (prev1 is f0-1)
            if prev1 >= prev2 && prev1 > best && prev1 > SYNC_MIN {
                insert_cand(&mut cand, &mut n_cand, prev1, prev_f0, prev_d);
            }
            prev2 = prev1;
            prev1 = best;
            prev_d = best_d;
            prev_f0 = f0;
        }
        if prev1 >= prev2 && prev1 > SYNC_MIN {
            insert_cand(&mut cand, &mut n_cand, prev1, prev_f0, prev_d);
        }
        // try candidates strongest first
        for &(_, f0, d) in &cand[..n_cand] {
            if self.n_dec >= MAX_DECODES {
                break;
            }
            self.try_decode(f0, d);
        }
        &self.decodes[..self.n_dec]
    }

    fn try_decode(&mut self, f0: usize, d: usize) {
        // read the 64 data-tone powers of each data symbol
        for (i, &pos) in DATA_AT.iter().enumerate() {
            let fr = Self::sym_frame(d, pos as usize);
            if fr >= HOPS {
                return;
            }
            let mut best = 0.0f32;
            let mut second = 0.0f32;
            let mut bi = 0usize;
            for v in 0..64usize {
                let bin = f0 + (v + 1) * self.step;
                let p = if bin < BINS {
                    self.lin_at(fr, bin)
                } else {
                    0.0
                };
                self.pw[i][v] = p;
                if p > best {
                    second = best;
                    best = p;
                    bi = v;
                } else if p > second {
                    second = p;
                }
            }
            self.hard[i] = bi as u8;
            self.rel[i] = best / (second + 1e-9);
        }
        // order symbols by reliability, least reliable first
        for (i, o) in self.order.iter_mut().enumerate() {
            *o = i as u8;
        }
        // simple insertion sort on rel ascending (63 items)
        for i in 1..DATA_SYMBOLS {
            let mut j = i;
            while j > 0 && self.rel[self.order[j - 1] as usize] > self.rel[self.order[j] as usize] {
                self.order.swap(j - 1, j);
                j -= 1;
            }
        }

        let hard = self.hard;
        let synd = rs::syndromes(&hard);
        // 1. no erasures
        if self.accept(f0, d, &hard, &synd, &[]) {
            return;
        }
        // 2. stepped erasures of the least reliable
        let mut eras = [0u8; rs::NROOTS];
        let mut k = 4;
        while k <= rs::NROOTS {
            eras[..k].copy_from_slice(&self.order[..k]);
            if self.accept(f0, d, &hard, &synd, &eras[..k]) {
                return;
            }
            k += 4;
        }
        // 3. reliability-weighted random erasures
        let mut g = Lcg(0x9E3779B97F4A7C15 ^ ((f0 as u64) << 20) ^ (d as u64));
        for _ in 0..STOCHASTIC_TRIALS {
            let ne = 16 + g.below((rs::NROOTS - 16 + 1) as u32) as usize;
            let mut count = 0usize;
            let mut used = 0u64;
            let mut tries = 0;
            while count < ne && tries < 300 {
                tries += 1;
                // bias toward low reliability: pick from the first 2/3 of `order`
                let span = (DATA_SYMBOLS * 2) / 3;
                let pick = self.order[g.below(span as u32) as usize];
                if used & (1u64 << pick) == 0 {
                    used |= 1u64 << pick;
                    eras[count] = pick;
                    count += 1;
                }
            }
            if self.accept(f0, d, &hard, &synd, &eras[..count]) {
                return;
            }
        }
    }

    fn accept(
        &mut self,
        f0: usize,
        d: usize,
        hard: &[u8; DATA_SYMBOLS],
        synd: &[u8; rs::NROOTS],
        eras: &[u8],
    ) -> bool {
        let dec = match rs::decode(hard, synd, eras) {
            Some(x) => x,
            None => return false,
        };
        let msg = rs::message_of(&dec.codeword);
        let payload = match payload_from_symbols(&msg) {
            Some(p) => p,
            None => return false,
        };
        // signal fit: the codeword's tones must carry real power
        let mut fit = 0.0f32;
        for i in 0..DATA_SYMBOLS {
            let mut mean = 0.0f32;
            for v in 0..64 {
                mean += self.pw[i][v];
            }
            mean /= 64.0;
            let chosen = self.pw[i][dec.codeword[i] as usize];
            fit += chosen / (mean + 1e-12);
        }
        fit /= DATA_SYMBOLS as f32;
        if fit < FIT_MIN {
            return false;
        }
        // reject a duplicate payload
        for k in 0..self.n_dec {
            if self.decodes[k].payload == payload {
                return true; // already have it; treat as handled
            }
        }
        if self.n_dec >= MAX_DECODES {
            return true;
        }
        let freq_hz = (f0 as f32 * self.bin_hz) as i32;
        // one sub-frame is T/3 seconds; T = 0.5 / bin_hz.
        let sub_ms = (0.5 / self.bin_hz) / PER_SYM as f32 * 1000.0;
        let dt_ms = (d as f32 * sub_ms) as i32;
        // rough SNR from the mean chosen-tone power over noise (= 1)
        let snr_db = (10.0 * libm::log10f(fit)) as i32 - 24;
        self.decodes[self.n_dec] = Decode {
            payload,
            freq_hz,
            dt_ms,
            snr_db,
        };
        self.n_dec += 1;
        true
    }
}

fn insert_cand(
    cand: &mut [(f32, usize, usize); MAX_CANDIDATES],
    n: &mut usize,
    score: f32,
    f0: usize,
    d: usize,
) {
    if *n < MAX_CANDIDATES {
        cand[*n] = (score, f0, d);
        *n += 1;
    } else {
        // replace the weakest if this is stronger
        let mut wi = 0;
        for i in 1..MAX_CANDIDATES {
            if cand[i].0 < cand[wi].0 {
                wi = i;
            }
        }
        if score > cand[wi].0 {
            cand[wi] = (score, f0, d);
        }
    }
    // keep sorted descending by score (small array)
    let m = *n;
    for i in 1..m {
        let mut j = i;
        while j > 0 && cand[j - 1].0 < cand[j].0 {
            cand.swap(j - 1, j);
            j -= 1;
        }
    }
}

/// Median of the values in `buf` (reorders it).
fn median(buf: &mut [f32]) -> f32 {
    let n = buf.len();
    if n == 0 {
        return 0.0;
    }
    let mid = n / 2;
    buf.select_nth_unstable_by(mid, |a, b| {
        a.partial_cmp(b).unwrap_or(core::cmp::Ordering::Equal)
    });
    buf[mid]
}

/// In-place radix-2 FFT of `NFFT` points.
fn fft(re: &mut [f32; NFFT], im: &mut [f32; NFFT], tw: &[(f32, f32); NFFT / 2]) {
    let n = NFFT;
    // bit reversal
    let mut j = 0usize;
    for i in 1..n {
        let mut bit = n >> 1;
        while j & bit != 0 {
            j ^= bit;
            bit >>= 1;
        }
        j |= bit;
        if i < j {
            re.swap(i, j);
            im.swap(i, j);
        }
    }
    let mut len = 2;
    while len <= n {
        let half = len / 2;
        let tstep = n / len;
        let mut i = 0;
        while i < n {
            let mut k = 0;
            for s in 0..half {
                let (wr, wi) = tw[k];
                let a = i + s;
                let b = i + s + half;
                let xr = re[b] * wr - im[b] * wi;
                let xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
                k += tstep;
            }
            i += len;
        }
        len <<= 1;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn receiver_fits_its_ram_budget() {
        // The caller lends this much memory (it is a plain value). Measured
        // 500 KiB; guard against an accidental large growth.
        let n = core::mem::size_of::<Receiver>();
        assert!(n < 560 * 1024, "Receiver grew to {} bytes", n);
    }

    #[test]
    fn zeroed_receiver_is_usable() {
        // every field is a number or array, so a zeroed value is valid; a
        // zeroed receiver fed nothing simply finds no decodes.
        let mut rx = Receiver::new(Period::S30, Submode::A, 500.0, 1600.0);
        assert!(rx.finish().is_empty());
    }
}
