//! FT8 (and FT4) receiver: 12 kHz audio in, decoded messages out.
//!
//! The slot's audio is kept (360 KB for FT8) with a spectrogram of it
//! (360 KB), so decoded signals can be subtracted from the audio.
//!
//! 1. Every quarter symbol (40 ms for FT8) the last symbol's worth of
//!    samples (1920, 0.16 s) is zero-padded to twice that and Fourier
//!    transformed. The bins are half a tone apart (3.125 Hz), so the tones
//!    sit on every second bin and a signal falling between tones is still
//!    seen at half a tone's offset. Magnitudes are kept as 8-bit decibels.
//! 2. [`Rx::finish`] scores every start time and frequency against
//!    the Costas sync blocks (the expected tone against its
//!    neighbours in frequency and time), keeps the best, reads soft bits
//!    from the tone energies, and runs belief propagation (min-sum) and the
//!    CRC.
//! 3. Each signal that decodes is refined against the audio (start and
//!    frequency, using its Costas tones) and subtracted, one fitted
//!    amplitude and phase per symbol. The spectrogram is rebuilt and the
//!    search runs again, up to three rounds, so weaker signals that a strong
//!    neighbour had drowned come out.
//!
//! The same receiver serves both protocols: what differs (symbol length,
//! tones, sync blocks, where the data symbols are, the FT4 scrambling) is a
//! [`Proto`], and the buffer sizes are the const parameters of [`Rx`].
//! [`Receiver`] is the FT8 one; `crate::ft4::Receiver` the FT4 one.
//!
//! Written from the protocol description; the method follows what
//! kgoba/ft8_lib (MIT) does and was checked against its test recordings.
//!
//! No allocation. The struct is large; put it in static memory. All its
//! fields are integers, floats and a bool, and [`Rx::new`] is all zero
//! bytes, so zeroed memory is a new receiver.

use crate::ldpc::{decode_min_sum as decode, message_bits};
use crate::message::{unpack, Msg, Unpacked};
use crate::{check_crc, COSTAS, GRAY, N, SYNC_AT};

pub const SAMPLE_RATE: u32 = 12_000;
/// The most channel symbols a protocol has (FT4's 105).
pub const MAX_SYMBOLS: usize = 105;
/// The largest transform (FT8's 3840 points) and its factors' limits.
const MAX_FFT: usize = 3840;
const MAX_N1: usize = 256;
const MAX_TONES: usize = 8;
/// Candidates tried per slot at most, and the weakest sync score worth trying.
pub const MAX_CANDIDATES: usize = 120;
const MIN_SCORE: i32 = 5;
const BP_ITERS: u32 = 30;
/// Search-decode-erase rounds.
const PASSES: usize = 3;
pub const MAX_SPOTS: usize = 40;

/// What the receiver needs to know about a protocol.
pub struct Proto {
    /// Samples (12 kHz) in one symbol; the tones are `12000 / sym` Hz apart.
    pub sym: usize,
    /// Tones (8 or 4) and code bits per symbol (3 or 2).
    pub tones: usize,
    pub bits: usize,
    /// Channel symbols in a transmission.
    pub symbols: usize,
    /// Sync blocks: the symbol each starts at, and its tones.
    pub sync: &'static [(usize, &'static [u8])],
    /// Code bits (as a number) to tone.
    pub gray: &'static [u8],
    /// FT4 (else FT8): which layout the two functions below follow. A flag
    /// and not two function pointers, so that a build which counts its
    /// stack from the code can follow every call.
    pub ft4: bool,
    /// XORed into the 77 payload bits before the CRC (FT4), or none.
    pub scramble: Option<[u8; 10]>,
    /// The transform: `2 * sym` points as `n1` (a power of two up to 256)
    /// times `n2` (odd, up to 15).
    pub fft_n1: usize,
    pub fft_n2: usize,
    /// First bin kept (about 100 Hz).
    pub bin0: usize,
    /// Earliest and latest start tried, in frames (quarter symbols),
    /// relative to the slot's start.
    pub min_start: i32,
    pub max_start: i32,
    /// Candidates tried per round (at most [`MAX_CANDIDATES`]).
    pub candidates: usize,
}

impl Proto {
    /// The channel symbol that carries data symbol `k` (0..174 / bits).
    fn data_sym(&self, k: usize) -> usize {
        if self.ft4 {
            crate::ft4::data_symbol(k)
        } else {
            ft8_data_sym(k)
        }
    }
    /// The channel symbols of a payload (the first `symbols` used).
    fn tones_of(&self, p: &[u8; 10]) -> [u8; MAX_SYMBOLS] {
        if self.ft4 {
            crate::ft4::tones(p)
        } else {
            ft8_tones(p)
        }
    }
    fn hop(&self) -> usize {
        self.sym / 4
    }
    fn fft_n(&self) -> usize {
        2 * self.sym
    }
    /// Hz per bin.
    pub fn bin_hz(&self) -> f32 {
        SAMPLE_RATE as f32 / self.fft_n() as f32
    }
    fn tone_hz(&self) -> f32 {
        SAMPLE_RATE as f32 / self.sym as f32
    }
}

/// Frames (quarter symbols) in a slot of `slot_samples`.
pub const fn frames_for(slot_samples: usize, sym: usize) -> usize {
    (slot_samples - sym) / (sym / 4) + 1
}

/// Samples taken in a slot: whole frames only.
pub const fn samples_for(frames: usize, sym: usize) -> usize {
    (frames - 1) * (sym / 4) + sym
}

/// FT8's symbol length at 12 kHz.
const FT8_SYM: usize = 1920;
/// FT8: frames in a slot (15 s), samples kept, bins kept (100 to 3100 Hz),
/// transform size.
pub const FRAMES: usize = frames_for(15 * SAMPLE_RATE as usize, FT8_SYM);
const FT8_SAMPLES: usize = samples_for(FRAMES, FT8_SYM);
pub const BINS: usize = 960;
const FT8_FFT: usize = 2 * FT8_SYM;
/// Hz per bin (FT8).
pub const BIN_HZ: f32 = 12_000.0 / FT8_FFT as f32;

fn ft8_data_sym(k: usize) -> usize {
    k + if k < 29 { 7 } else { 14 }
}

fn ft8_tones(p: &[u8; 10]) -> [u8; MAX_SYMBOLS] {
    let mut t = [0u8; MAX_SYMBOLS];
    t[..crate::SYMBOLS].copy_from_slice(&crate::symbols(p));
    t
}

/// FT8 as the receiver sees it.
pub static FT8: Proto = Proto {
    sym: FT8_SYM,
    tones: 8,
    bits: 3,
    symbols: crate::SYMBOLS,
    sync: &[
        (SYNC_AT[0], &COSTAS),
        (SYNC_AT[1], &COSTAS),
        (SYNC_AT[2], &COSTAS),
    ],
    gray: &GRAY,
    ft4: false,
    scramble: None,
    fft_n1: 256,
    fft_n2: 15,
    bin0: 32,
    // Signals starting up to 2.3 s early and 3.5 s late.
    min_start: -45,
    max_start: 100,
    candidates: MAX_CANDIDATES,
};

/// The FT8 receiver.
pub type Receiver = Rx<FT8_SAMPLES, FRAMES, BINS, FT8_FFT>;

impl Receiver {
    pub const fn new() -> Self {
        Rx::with(&FT8)
    }
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

/// One decoded message.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Spot {
    pub text: Msg,
    /// Audio frequency of the lowest tone, Hz.
    pub freq_hz: f32,
    /// Start time against the nominal 0.5 s into the slot, seconds.
    pub dt_s: f32,
    /// Signal to noise in 2500 Hz, dB.
    pub snr_db: f32,
}

#[derive(Clone, Copy)]
struct Candidate {
    start: i32, // frames
    bin: usize, // of tone 0, in half-tone bins from bin0
    score: i32,
}

/// A receiver keeping `S` samples, `F` frames of `B` bins, with an
/// `FN`-point transform (`2 * proto.sym`).
pub struct Rx<const S: usize, const F: usize, const B: usize, const FN: usize> {
    /// The slot's audio, kept so decoded signals can be subtracted.
    audio: [i16; S],
    n_in: usize,
    frames: usize,
    wf: [[u8; B]; F],
    tw: [(f32, f32); FN],
    /// Where a frame is transformed, for a task whose stack can not hold it
    /// (feature `lean-stack`).
    #[cfg(feature = "lean-stack")]
    work: ([f32; FN], [f32; FN]),
    ready: bool,
    /// None only in zeroed memory, before the first `start`.
    proto: Option<&'static Proto>,
}

impl<const S: usize, const F: usize, const B: usize, const FN: usize> Rx<S, F, B, FN> {
    /// A receiver for `proto`; its sizes must match (`FN == 2 * proto.sym`,
    /// `S` and `F` from [`samples_for`] and [`frames_for`]).
    pub const fn with(proto: &'static Proto) -> Self {
        Rx {
            audio: [0; S],
            n_in: 0,
            frames: 0,
            wf: [[0; B]; F],
            tw: [(0.0, 0.0); FN],
            #[cfg(feature = "lean-stack")]
            work: ([0.0; FN], [0.0; FN]),
            ready: false,
            proto: Some(proto),
        }
    }

    /// Sets the protocol of a receiver made from zeroed memory (where it
    /// is none), and begins a slot as [`start`](Self::start) does.
    pub fn start_as(&mut self, proto: &'static Proto) {
        self.proto = Some(proto);
        self.ready = false;
        self.start();
    }

    /// Begin a slot (at the start of a UTC slot).
    pub fn start(&mut self) {
        if !self.ready {
            for (k, t) in self.tw.iter_mut().enumerate() {
                let a = -2.0 * core::f32::consts::PI * k as f32 / FN as f32;
                *t = (libm::cosf(a), libm::sinf(a));
            }
            self.ready = true;
        }
        self.n_in = 0;
        self.frames = 0;
    }

    pub fn seconds(&self) -> u32 {
        (self.n_in / SAMPLE_RATE as usize) as u32
    }

    pub fn frames(&self) -> usize {
        self.frames
    }

    /// Feed audio. Samples past the end of the slot are ignored, and all
    /// of it before the first `start`.
    pub fn push(&mut self, x: &[i16]) {
        let Some(p) = self.proto else {
            return;
        };
        if !self.ready {
            return;
        }
        let (sym, hop) = (p.sym, p.hop());
        for &v in x {
            if self.frames >= F {
                return;
            }
            self.audio[self.n_in] = v;
            self.n_in += 1;
            if self.n_in >= sym && (self.n_in - sym).is_multiple_of(hop) {
                let f = (self.n_in - sym) / hop;
                self.frame(p, f);
                self.frames = f + 1;
            }
        }
    }

    fn frame(&mut self, p: &Proto, f: usize) {
        #[cfg(not(feature = "lean-stack"))]
        let (mut re, mut im) = ([0.0f32; MAX_FFT], [0.0f32; MAX_FFT]);
        #[cfg(feature = "lean-stack")]
        let (re, im) = {
            let (re, im) = &mut self.work;
            re.fill(0.0);
            im.fill(0.0);
            (re, im)
        };
        let (sym, hop) = (p.sym, p.hop());
        for (k, x) in re.iter_mut().enumerate().take(sym) {
            *x = self.audio[f * hop + k] as f32;
        }
        fft(&mut re[..FN], &mut im[..FN], &self.tw, p.fft_n1, p.fft_n2);
        for (j, o) in self.wf[f].iter_mut().enumerate() {
            let k = p.bin0 + j;
            let e = re[k] * re[k] + im[k] * im[k];
            // Decibels of energy per sample, 0.5 dB steps from 20 dB.
            let db = 10.0 * libm::log10f(e / sym as f32 + 1e-12);
            *o = (2.0 * (db - 20.0)).clamp(0.0, 255.0) as u8;
        }
    }

    /// Sync score of a start and frequency: how much the Costas tones
    /// stand above their neighbours, averaged.
    fn sync_score(&self, p: &Proto, start: i32, bin: usize) -> i32 {
        let mut score = 0i32;
        let mut count = 0i32;
        for &(blk, pattern) in p.sync {
            for (k, &tone) in pattern.iter().enumerate() {
                let sym = (blk + k) as i32;
                let f = start + 4 * sym;
                if f < 0 {
                    continue;
                }
                let f = f as usize;
                if f >= self.frames {
                    break;
                }
                let row = &self.wf[f];
                let at = |t: usize| row[bin + 2 * t] as i32;
                let sm = tone as usize;
                let me = at(sm);
                if sm > 0 {
                    score += me - at(sm - 1);
                    count += 1;
                }
                if sm + 1 < p.tones {
                    score += me - at(sm + 1);
                    count += 1;
                }
                if k > 0 && f >= 4 {
                    score += me - self.wf[f - 4][bin + 2 * sm] as i32;
                    count += 1;
                }
                if k + 1 < pattern.len() && f + 4 < self.frames {
                    score += me - self.wf[f + 4][bin + 2 * sm] as i32;
                    count += 1;
                }
            }
        }
        if count > 0 {
            score / count
        } else {
            0
        }
    }

    /// Soft bits (positive = 1) for a candidate, scaled for the decoder.
    fn soft_bits(&self, p: &Proto, c: &Candidate) -> [f32; N] {
        let mut llr = [0.0f32; N];
        for k in 0..N / p.bits {
            let f = c.start + 4 * p.data_sym(k) as i32;
            if f < 0 || f as usize >= self.frames {
                continue; // no data heard: no opinion
            }
            let row = &self.wf[f as usize];
            let mut s = [0.0f32; MAX_TONES];
            for (j, v) in s.iter_mut().enumerate().take(p.tones) {
                *v = row[c.bin + 2 * p.gray[j] as usize] as f32;
            }
            for b in 0..p.bits {
                let mask = 1 << (p.bits - 1 - b);
                let (mut one, mut zero) = (f32::MIN, f32::MIN);
                for (j, &v) in s.iter().enumerate().take(p.tones) {
                    if j & mask != 0 {
                        one = one.max(v);
                    } else {
                        zero = zero.max(v);
                    }
                }
                llr[p.bits * k + b] = one - zero;
            }
        }
        // Scale to unit-ish variance times a constant the decoder likes.
        let n = N as f32;
        let sum: f32 = llr.iter().sum();
        let sum2: f32 = llr.iter().map(|x| x * x).sum();
        let var = (sum2 - sum * sum / n) / n;
        if var > 0.0 {
            let g = libm::sqrtf(24.0 / var);
            for x in llr.iter_mut() {
                *x *= g;
            }
        }
        llr
    }

    /// Mean noise energy (per sample, in the units of `wf`'s decibels, as a
    /// linear value): the median of a sample of the spectrogram over the
    /// mean-to-median ratio of exponentially distributed noise.
    fn noise_db(&self) -> f32 {
        // Counted by value, not sorted: core's sort calls itself, and an
        // app's stack is counted from its code.
        const SAMPLED: usize = 2048;
        let total = self.frames * B;
        let mut seen = [0u16; 256];
        for k in 0..SAMPLED {
            let i = k * total / SAMPLED;
            seen[self.wf[i / B][i % B] as usize] += 1;
        }
        let (mut median, mut under) = (0usize, 0usize);
        for (v, &n) in seen.iter().enumerate() {
            under += n as usize;
            if under > SAMPLED / 2 {
                median = v;
                break;
            }
        }
        // Median in dB, then the mean is 10*log10(1/ln 2) = 1.6 dB above it.
        median as f32 / 2.0 + 20.0 + 1.6
    }

    /// Search and decode. Spots are written to `out`; the count returned.
    pub fn finish(&mut self, out: &mut [Option<Spot>; MAX_SPOTS]) -> usize {
        self.finish_passes(out, PASSES)
    }

    /// An early look part way through the slot, before the transmission has
    /// finished arriving, so a reply can be prepared sooner. Call it when
    /// some seconds of audio are in (about 11.8 s works: a signal that
    /// started on time has sent most of its symbols by then and the stronger
    /// ones decode with the few missing symbols treated as erasures), then
    /// keep feeding audio and call [`finish`](Self::finish) at the slot's end
    /// as usual.
    ///
    /// It is a single search pass and, unlike [`finish`](Self::finish), never
    /// subtracts a decoded signal or rebuilds the spectrogram, so it leaves
    /// the stored audio and spectrogram untouched: the later full decode sees
    /// exactly what it would have without this call and is not weakened. Only
    /// `out` is written. Returns the count (fewer than the full decode: it
    /// has less of each signal and does not dig out the signals a strong
    /// neighbour masks).
    pub fn finish_early(&mut self, out: &mut [Option<Spot>; MAX_SPOTS]) -> usize {
        // One pass returns before the subtract/rebuild step (see
        // `finish_passes`), so this does not mutate the audio or spectrogram.
        self.finish_passes(out, 1)
    }

    /// Like [`finish`](Self::finish) with the number of search-and-subtract
    /// rounds chosen: 1 is the quick look (about a third of the work, and
    /// about 70% of the decodes on real FT8 recordings); 2 gets nearly all
    /// of what 3 does. Call one of the two, once per slot: decoding takes
    /// the signals it finds out of the stored audio. One pass (used by
    /// [`finish_early`](Self::finish_early)) returns before any subtraction,
    /// so it does not mutate the stored audio or spectrogram.
    pub fn finish_passes(&mut self, out: &mut [Option<Spot>; MAX_SPOTS], passes: usize) -> usize {
        *out = [None; MAX_SPOTS];
        let Some(p) = self.proto else {
            return 0;
        };
        if self.frames < 4 * p.symbols / 2 {
            return 0;
        }
        let noise = self.noise_db();
        let mut n_out = 0;
        let mut seen = [[0u8; 10]; MAX_SPOTS];
        // A strong signal's tones leak into the soft bits of weaker ones
        // near it. After each pass, what was decoded is taken out of the
        // audio and the search runs again on what is left.
        let passes = passes.clamp(1, PASSES);
        for pass in 0..passes {
            let before = n_out;
            let mut top = [Candidate {
                start: 0,
                bin: 0,
                score: i32::MIN,
            }; MAX_CANDIDATES];
            let n_top = self.candidates(p, &mut top);
            let mut found = [(
                Candidate {
                    start: 0,
                    bin: 0,
                    score: 0,
                },
                [0u8; 10],
            ); MAX_SPOTS];
            let mut n_found = 0;
            for c in &top[..n_top] {
                let llr = self.soft_bits(p, c);
                let Some(bits) = decode(&llr, BP_ITERS) else {
                    continue;
                };
                let Some(mut payload) = check_crc(&message_bits(&bits)) else {
                    continue;
                };
                if let Some(x) = p.scramble {
                    for (b, m) in payload.iter_mut().zip(x) {
                        *b ^= m;
                    }
                }
                if seen[..n_out].contains(&payload) || n_out == MAX_SPOTS {
                    continue;
                }
                let Unpacked::Text(text) = unpack(&payload) else {
                    continue;
                };
                seen[n_out] = payload;
                out[n_out] = Some(Spot {
                    text,
                    freq_hz: (p.bin0 + c.bin) as f32 * p.bin_hz(),
                    dt_s: c.start as f32 * p.hop() as f32 / SAMPLE_RATE as f32 - 0.5,
                    snr_db: self.snr(p, c, &payload, noise),
                });
                found[n_found] = (*c, payload);
                n_found += 1;
                n_out += 1;
            }
            if n_out == before || pass + 1 == passes {
                break; // nothing new, or no pass left to gain from subtracting
            }
            for (c, payload) in &found[..n_found] {
                self.subtract(p, c, payload);
            }
            self.rebuild(p);
        }
        n_out
    }

    /// The best sync candidates, strongest first; how many.
    fn candidates(&self, p: &Proto, top: &mut [Candidate; MAX_CANDIDATES]) -> usize {
        let cap = p.candidates.clamp(1, MAX_CANDIDATES);
        let top = &mut top[..cap];
        let mut n_top = 0;
        for start in p.min_start..=p.max_start {
            for bin in 0..B - 2 * (p.tones - 1) {
                let score = self.sync_score(p, start, bin);
                if score < MIN_SCORE {
                    continue;
                }
                // One entry per peak: a strong signal scores high in the
                // cells around it too, and they would fill the list.
                let near = top[..n_top]
                    .iter()
                    .position(|t| (t.start - start).abs() <= 2 && t.bin.abs_diff(bin) <= 3);
                if let Some(k) = near {
                    if top[k].score >= score {
                        continue;
                    }
                    // Replace the weaker neighbour: take it out, then insert.
                    top.copy_within(k + 1..n_top, k);
                    n_top -= 1;
                } else if n_top == top.len() && score <= top[n_top - 1].score {
                    continue;
                }
                // Insert in order, dropping the weakest if full.
                let mut i = if n_top < top.len() { n_top } else { n_top - 1 };
                while i > 0 && top[i - 1].score < score {
                    top[i] = top[i - 1];
                    i -= 1;
                }
                top[i] = Candidate { start, bin, score };
                if n_top < top.len() {
                    n_top += 1;
                }
            }
        }
        n_top
    }

    /// Coherent energy of the signal's sync tones at a start (samples) and
    /// frequency: the tones it would have, correlated one symbol at a time.
    fn sync_energy(&self, p: &Proto, t0: i32, f0: f32) -> f32 {
        let mut e = 0.0f32;
        for &(blk, pattern) in p.sync {
            for (k, &tone) in pattern.iter().enumerate() {
                let n = t0 + ((blk + k) * p.sym) as i32;
                if n < 0 || n as usize + p.sym > self.n_in {
                    continue;
                }
                let (re, im) = self.correlate(n as usize, p.sym, f0 + p.tone_hz() * tone as f32);
                e += re * re + im * im;
            }
        }
        e
    }

    /// `sum x[n+k] e^{-j 2 pi f k / rate}` over `len` samples.
    fn correlate(&self, n: usize, len: usize, f: f32) -> (f32, f32) {
        let w = -2.0 * core::f32::consts::PI * f / SAMPLE_RATE as f32;
        let (wr, wi) = (libm::cosf(w), libm::sinf(w));
        let (mut pr, mut pi) = (1.0f32, 0.0f32);
        let (mut sr, mut si) = (0.0f32, 0.0f32);
        for &x in &self.audio[n..n + len] {
            let x = x as f32;
            sr += x * pr;
            si += x * pi;
            let t = pr * wr - pi * wi;
            pi = pr * wi + pi * wr;
            pr = t;
        }
        (sr, si)
    }

    /// Take a decoded signal out of the audio. Its start and frequency are
    /// refined first against the audio (the spectrogram gives them only to
    /// within a quarter symbol and half a bin), then every symbol's tone is
    /// fitted with its own amplitude and phase and subtracted.
    fn subtract(&mut self, p: &Proto, c: &Candidate, payload: &[u8; 10]) {
        let tones = p.tones_of(payload);
        let hop = p.hop() as i32;
        let mut t0 = c.start * hop;
        let mut f0 = (p.bin0 + c.bin) as f32 * p.bin_hz();
        // Coarse to fine: start, then frequency, then start again. For FT8
        // the steps are 120 and 30 samples, 0.5 and 0.1 Hz.
        let bin = p.bin_hz();
        for (dt, df) in [(hop / 4, bin * 0.16), (hop / 16, bin * 0.032)] {
            let mut best = (self.sync_energy(p, t0, f0), t0, f0);
            for i in -4i32..=4 {
                let e = self.sync_energy(p, t0 + i * dt, f0);
                if e > best.0 {
                    best = (e, t0 + i * dt, f0);
                }
            }
            t0 = best.1;
            for i in -4i32..=4 {
                let f = f0 + i as f32 * df;
                let e = self.sync_energy(p, t0, f);
                if e > best.0 {
                    best = (e, t0, f);
                }
            }
            t0 = best.1;
            f0 = best.2;
        }
        let sym = p.sym as i32;
        for (i, &t) in tones.iter().enumerate().take(p.symbols) {
            let n0 = t0 + i as i32 * sym;
            let (lo, hi) = (n0.max(0), (n0 + sym).min(self.n_in as i32));
            if hi - lo < sym / 2 {
                continue;
            }
            let f = f0 + p.tone_hz() * t as f32;
            let w = 2.0 * core::f32::consts::PI * f / SAMPLE_RATE as f32;
            // Phase at the first sample we have, so the fit is exact.
            let ph0 = w * (lo - n0) as f32;
            let (n, len) = (lo as usize, (hi - lo) as usize);
            let (zr, zi) = self.correlate_from(n, len, f, ph0);
            let (ar, ai) = (2.0 * zr / len as f32, 2.0 * zi / len as f32);
            let (wr, wi) = (libm::cosf(w), libm::sinf(w));
            let (mut pr, mut pi) = (libm::cosf(ph0), libm::sinf(ph0));
            for x in &mut self.audio[n..n + len] {
                let y = ar * pr - ai * pi;
                *x = (*x as f32 - y).clamp(-32768.0, 32767.0) as i16;
                let t = pr * wr - pi * wi;
                pi = pr * wi + pi * wr;
                pr = t;
            }
        }
    }

    /// Like `correlate`, against a tone whose phase is `ph0` at the first
    /// sample: `sum x e^{-j (ph0 + w k)}`.
    fn correlate_from(&self, n: usize, len: usize, f: f32, ph0: f32) -> (f32, f32) {
        let w = -2.0 * core::f32::consts::PI * f / SAMPLE_RATE as f32;
        let (wr, wi) = (libm::cosf(w), libm::sinf(w));
        let (mut pr, mut pi) = (libm::cosf(-ph0), libm::sinf(-ph0));
        let (mut sr, mut si) = (0.0f32, 0.0f32);
        for &x in &self.audio[n..n + len] {
            let x = x as f32;
            sr += x * pr;
            si += x * pi;
            let t = pr * wr - pi * wi;
            pi = pr * wi + pi * wr;
            pr = t;
        }
        (sr, si)
    }

    /// Recompute the spectrogram from the audio (after subtraction).
    fn rebuild(&mut self, p: &Proto) {
        for f in 0..self.frames {
            self.frame(p, f);
        }
    }

    /// Signal to noise in 2500 Hz: energy at the tones actually sent against
    /// the noise, per tone-wide bin, referred to 2500 Hz.
    fn snr(&self, p: &Proto, c: &Candidate, payload: &[u8; 10], noise_db: f32) -> f32 {
        let sent = p.tones_of(payload);
        let (mut sum, mut n) = (0.0f32, 0);
        for (i, &t) in sent.iter().enumerate().take(p.symbols) {
            let f = c.start + 4 * i as i32;
            if f < 0 || f as usize >= self.frames {
                continue;
            }
            let db = self.wf[f as usize][c.bin + 2 * t as usize] as f32 / 2.0 + 20.0;
            sum += libm::powf(10.0, db / 10.0);
            n += 1;
        }
        if n == 0 {
            return -30.0;
        }
        let sig = sum / n as f32;
        let noise = libm::powf(10.0, noise_db / 10.0);
        10.0 * libm::log10f(((sig - noise) / noise).max(1e-3))
            - 10.0 * libm::log10f(2500.0 / p.tone_hz())
    }
}

/// FFT of `n1 * n2` points (`re.len()`; FT8: 256 x 15, FT4: 128 x 9):
/// `n2` FFTs of `n1`, a twiddle pass, and `n1` DFTs of `n2`. `tw` holds
/// `e^{-2 pi j k / n}` for the whole length.
fn fft(re: &mut [f32], im: &mut [f32], tw: &[(f32, f32)], n1: usize, n2: usize) {
    let n = n1 * n2;
    if n > MAX_FFT
        || n1 > MAX_N1
        || re.len() != n
        || im.len() != n
        || tw.len() != n
        || !n1.is_power_of_two()
    {
        return;
    }
    let mut yr = [0.0f32; MAX_FFT];
    let mut yi = [0.0f32; MAX_FFT];
    for j2 in 0..n2 {
        let mut ar = [0.0f32; MAX_N1];
        let mut ai = [0.0f32; MAX_N1];
        for j1 in 0..n1 {
            ar[j1] = re[j2 + n2 * j1];
            ai[j1] = im[j2 + n2 * j1];
        }
        fft_pow2(&mut ar[..n1], &mut ai[..n1], tw, n2);
        for k1 in 0..n1 {
            let (wr, wi) = tw[(j2 * k1) % n];
            yr[j2 * n1 + k1] = ar[k1] * wr - ai[k1] * wi;
            yi[j2 * n1 + k1] = ar[k1] * wi + ai[k1] * wr;
        }
    }
    for k1 in 0..n1 {
        for k2 in 0..n2 {
            let (mut sr, mut si) = (0.0f32, 0.0f32);
            for j2 in 0..n2 {
                let (wr, wi) = tw[(n1 * ((j2 * k2) % n2)) % n];
                let (a, b) = (yr[j2 * n1 + k1], yi[j2 * n1 + k1]);
                sr += a * wr - b * wi;
                si += a * wi + b * wr;
            }
            re[k1 + n1 * k2] = sr;
            im[k1 + n1 * k2] = si;
        }
    }
}

/// Radix-2 FFT of `re.len()` (a power of two) points; its twiddles are
/// every `stride`-th entry of the whole transform's table.
fn fft_pow2(re: &mut [f32], im: &mut [f32], tw: &[(f32, f32)], stride: usize) {
    let n = re.len();
    let bits = n.trailing_zeros();
    if bits == 0 {
        return;
    }
    for i in 0..n {
        let j = ((i as u32).reverse_bits() >> (32 - bits)) as usize;
        if j > i {
            re.swap(i, j);
            im.swap(i, j);
        }
    }
    let mut len = 2;
    while len <= n {
        let step = (n / len) * stride;
        for start in (0..n).step_by(len) {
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

#[cfg(test)]
mod tests {
    use super::*;

    /// The transform against the definition, in double precision, for a
    /// spread of bins.
    fn check_fft(n1: usize, n2: usize, sym: usize) {
        let n = n1 * n2;
        let tw: Vec<(f32, f32)> = (0..n)
            .map(|k| {
                let a = -2.0 * core::f64::consts::PI * k as f64 / n as f64;
                (a.cos() as f32, a.sin() as f32)
            })
            .collect();
        // A few tones and a bit of everything else.
        let x: Vec<(f32, f32)> = (0..n)
            .map(|i| {
                let t = i as f64;
                let v = (2.0 * std::f64::consts::PI * 37.0 * t / n as f64).sin()
                    + 0.5 * (2.0 * std::f64::consts::PI * 411.0 * t / n as f64).cos()
                    + ((i * 7919) % 101) as f64 / 101.0
                    - 0.5;
                let w = if i < sym { 1.0 } else { 0.0 };
                ((v * w) as f32, ((i % 13) as f64 * 0.1 * w) as f32)
            })
            .collect();
        let mut re: Vec<f32> = x.iter().map(|p| p.0).collect();
        let mut im: Vec<f32> = x.iter().map(|p| p.1).collect();
        fft(&mut re, &mut im, &tw, n1, n2);
        let mut worst = 0.0f64;
        for k in (0..n)
            .step_by(97)
            .chain([0, 1, 37, 411 % n, sym - 1, sym, n - 1])
        {
            let (mut sr, mut si) = (0.0f64, 0.0f64);
            for (i, (a, b)) in x.iter().enumerate() {
                let ang = -2.0 * std::f64::consts::PI * ((i * k) % n) as f64 / n as f64;
                let (c, s) = (ang.cos(), ang.sin());
                sr += *a as f64 * c - *b as f64 * s;
                si += *a as f64 * s + *b as f64 * c;
            }
            let err = ((re[k] as f64 - sr).powi(2) + (im[k] as f64 - si).powi(2)).sqrt();
            worst = worst.max(err);
        }
        assert!(worst < 0.05, "{n1}x{n2}: worst error {worst}");
    }

    #[test]
    fn the_mixed_radix_fft_matches_a_direct_transform() {
        check_fft(256, 15, 1920); // FT8
        check_fft(128, 9, 576); // FT4
    }

    #[test]
    fn a_transform_of_the_wrong_shape_leaves_its_input_alone() {
        let tw = vec![(1.0f32, 0.0f32); 12];
        let mut re = vec![1.0f32; 12];
        let mut im = vec![0.0f32; 12];
        fft(&mut re, &mut im, &tw, 3, 4); // 3 is not a power of two
        assert!(re.iter().all(|&v| v == 1.0));
        fft(&mut re[..10], &mut im[..10], &tw, 4, 3); // length is not 4 x 3
        assert!(re.iter().all(|&v| v == 1.0));
    }

    /// A receiver in zeroed heap memory, as the shared work area makes one.
    fn zeroed() -> Box<Receiver> {
        let layout = std::alloc::Layout::new::<Receiver>();
        // SAFETY: every field of `Rx` (integers, floats, a bool and an
        // `Option<&Proto>`) is valid as all zero bytes; the box frees it
        // with the same layout.
        unsafe {
            let p = std::alloc::alloc_zeroed(layout) as *mut Receiver;
            assert!(!p.is_null());
            Box::from_raw(p)
        }
    }

    #[test]
    fn zeroed_memory_hears_nothing_until_started_as_a_protocol() {
        let sym = crate::symbols(&crate::message::pack("CQ K1ABC FN42").unwrap());
        let mut audio = vec![0i16; 15 * 12_000];
        let mut phase = 0.0f64;
        for (k, &t) in sym.iter().enumerate() {
            let w = 2.0 * std::f64::consts::PI * (1000.0 + 6.25 * t as f64) / 12_000.0;
            for i in 0..1920 {
                audio[6000 + k * 1920 + i] = (3000.0 * phase.sin()) as i16;
                phase += w;
            }
        }
        std::thread::Builder::new()
            .stack_size(16 << 20)
            .spawn(move || {
                let mut out = [None; MAX_SPOTS];
                let mut rx = zeroed();
                rx.push(&audio);
                assert_eq!(rx.frames(), 0);
                assert_eq!(rx.finish(&mut out), 0);
                rx.start_as(&FT8);
                rx.push(&audio);
                assert_eq!(rx.finish(&mut out), 1);
                assert_eq!(
                    out[0].map(|s| s.text).as_ref().map(|t| t.as_str()),
                    Some("CQ K1ABC FN42")
                );
            })
            .unwrap()
            .join()
            .unwrap();
    }
}
