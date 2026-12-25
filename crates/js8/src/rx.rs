//! The JS8 receiver: a slot's 12 kHz audio in, decoded frames out, in
//! buffers the caller lends.
//!
//! The method is `crates/ft8`'s, for JS8's code and sync:
//!
//! 1. Every quarter symbol the last symbol's samples are zero-padded to
//!    twice that and transformed ([`crate::fft`]), giving bins half a tone
//!    apart; their energies are kept as 8-bit half-decibels (the
//!    spectrogram).
//! 2. [`Rx::finish`] scores every start and frequency against the
//!    submode's three Costas blocks (each sync tone against its neighbours
//!    in frequency and time), keeps the best, reads soft bits from the tone
//!    energies, and runs belief propagation and the CRC-12. A frame is kept
//!    only if the message layer can read it ([`crate::message::readable`]),
//!    as JS8Core does for its last-try decodes.
//!    When that fails and the slot's audio is kept, the candidate's start
//!    and frequency are refined against the audio (its Costas tones) and
//!    the tones re-measured exactly there; then, as JS8Core's last try,
//!    ordered statistics decoding ([`crate::osd`]) with JS8Core's tests on
//!    its answer (at least 9 of the 21 sync tones right, a small
//!    discrepancy, a clear margin over the runner-up).
//! 3. If the slot's audio is kept, each decoded signal is refined (start
//!    and frequency, from its Costas tones) and subtracted, one fitted
//!    amplitude and phase per symbol; the spectrogram is rebuilt and the
//!    search runs again, so weaker signals a strong one hid come out.
//!
//! Memory: the caller lends [`Bufs`] of the sizes [`Layout`] gives for a
//! submode and band ([`Config`]): the audio (the whole slot to subtract
//! decoded signals, else one symbol), the spectrogram, and the transform's
//! work area. The [`Rx`] itself is a few dozen bytes.

use crate::code::{check, data_symbol, payload_of, Frame, N};
use crate::fft::Plan;
use crate::ldpc::decode;
use crate::{Submode, SAMPLE_RATE, SYMBOLS, SYNC_AT};

/// Belief-propagation rounds per candidate.
const BP_ITERS: u32 = 50;
/// Candidates tried per pass at most, and the weakest sync score tried.
pub const MAX_CANDIDATES: usize = 150;
const MIN_SCORE: i32 = 5;
/// Search, decode and subtract rounds at most.
pub const MAX_PASSES: usize = 3;
/// Candidates per pass re-measured against the audio, and given ordered
/// statistics decoding, at most (strongest sync first).
const MAX_REFINE: usize = 60;
const MAX_OSD: usize = 40;
/// Sync tones (of 21) an ordered-statistics answer needs right (JS8Core).
const OSD_MIN_SYNC: usize = 9;

/// Tone amplitudes, 8 a symbol.
type Levels = [[f32; 8]; SYMBOLS];

/// The band and whether to keep the slot's audio.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Config {
    /// Lowest and highest audio frequency searched, Hz (a signal's tones
    /// all inside).
    pub f_lo_hz: u32,
    pub f_hi_hz: u32,
    /// Keep the slot's audio, so decoded signals can be subtracted and the
    /// search repeated (more decodes, more memory).
    pub keep_audio: bool,
}

impl Config {
    /// 100 to 3100 Hz, audio kept.
    pub const FULL: Config = Config {
        f_lo_hz: 100,
        f_hi_hz: 3100,
        keep_audio: true,
    };
}

/// Sizes of the buffers a receiver needs.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Layout {
    /// 16-bit samples.
    pub audio: usize,
    /// Spectrogram bytes.
    pub wf: usize,
    /// Transform floats.
    pub fft: usize,
    /// Spectrogram rows (quarter symbols) and columns (half-tone bins).
    pub frames: usize,
    pub bins: usize,
    bin0: usize,
}

impl Layout {
    /// The sizes for `sub` and `cfg`, or `None` if the band is empty, below
    /// 0 or above 6 kHz, or narrower than a signal.
    pub fn new(sub: Submode, cfg: &Config) -> Option<Layout> {
        let sym = sub.symbol_samples();
        let nfft = 2 * sym;
        let hop = sym / 4;
        if cfg.f_hi_hz > SAMPLE_RATE / 2 || cfg.f_lo_hz >= cfg.f_hi_hz {
            return None;
        }
        let bin0 = (cfg.f_lo_hz as usize * nfft) / SAMPLE_RATE as usize;
        let end = (cfg.f_hi_hz as usize * nfft).div_ceil(SAMPLE_RATE as usize);
        let bins = end.saturating_sub(bin0);
        // A signal is 8 tones = 15 half-tone bins wide; ask for a little more.
        if bins < 16 || bin0 + bins > nfft / 2 {
            return None;
        }
        let frames = (sub.slot_samples() - sym) / hop + 1;
        let audio = if cfg.keep_audio {
            (frames - 1) * hop + sym
        } else {
            sym
        };
        Some(Layout {
            audio,
            wf: frames * bins,
            fft: 6 * nfft,
            frames,
            bins,
            bin0,
        })
    }

    /// Bytes of all three buffers.
    pub fn bytes(&self) -> usize {
        2 * self.audio + self.wf + 4 * self.fft
    }
}

/// The buffers lent to a receiver, at least as long as its [`Layout`].
pub struct Bufs<'a> {
    pub audio: &'a mut [i16],
    pub wf: &'a mut [u8],
    pub fft: &'a mut [f32],
}

/// One decoded frame.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Decode {
    pub frame: Frame,
    /// Audio frequency of tone 0, Hz.
    pub freq_hz: f32,
    /// Start against the nominal start in the slot, seconds.
    pub dt_s: f32,
    /// Signal to noise in 2500 Hz, dB.
    pub snr_db: f32,
}

#[derive(Clone, Copy)]
struct Candidate {
    start: i32, // frames
    bin: usize, // tone 0, in bins from bin0
    score: i32,
}

/// A receiver. Small: the memory is in the [`Bufs`] each call is given.
#[derive(Clone, Copy, Debug)]
pub struct Rx {
    sub: Submode,
    lay: Layout,
    plan: Plan,
    keep: bool,
    n_in: usize,
    frames: usize,
    ready: bool,
}

impl Rx {
    /// A receiver for `sub` over `cfg`'s band, or `None` if the band is not
    /// usable ([`Layout::new`]).
    pub fn new(sub: Submode, cfg: &Config) -> Option<Rx> {
        let lay = Layout::new(sub, cfg)?;
        let plan = Plan::new(2 * sub.symbol_samples())?;
        Some(Rx {
            sub,
            lay,
            plan,
            keep: cfg.keep_audio,
            n_in: 0,
            frames: 0,
            ready: false,
        })
    }

    pub fn submode(&self) -> Submode {
        self.sub
    }

    pub fn layout(&self) -> &Layout {
        &self.lay
    }

    fn fits(&self, b: &Bufs) -> bool {
        b.audio.len() >= self.lay.audio && b.wf.len() >= self.lay.wf && b.fft.len() >= self.lay.fft
    }

    /// Begin a slot (call at the start of a UTC slot, then push its audio).
    /// `false`, and nothing heard until a good start, if `b` is too small.
    pub fn start(&mut self, b: &mut Bufs) -> bool {
        self.n_in = 0;
        self.frames = 0;
        self.ready = self.fits(b);
        if self.ready {
            let n = self.plan.len();
            self.plan.twiddles(&mut b.fft[4 * n..6 * n]);
        }
        self.ready
    }

    /// Milliseconds of audio taken this slot.
    pub fn ms(&self) -> u32 {
        (self.n_in as u64 * 1000 / SAMPLE_RATE as u64) as u32
    }

    /// Feed audio (any chunk size). Past the slot's end it is ignored.
    pub fn push(&mut self, b: &mut Bufs, x: &[i16]) {
        if !self.ready || !self.fits(b) {
            return;
        }
        let sym = self.sub.symbol_samples();
        let hop = sym / 4;
        for &v in x {
            if self.frames >= self.lay.frames {
                return;
            }
            let at = if self.keep {
                self.n_in
            } else {
                self.n_in % sym
            };
            b.audio[at] = v;
            self.n_in += 1;
            if self.n_in >= sym && (self.n_in - sym).is_multiple_of(hop) {
                let f = (self.n_in - sym) / hop;
                self.frame(b, f);
                self.frames = f + 1;
            }
        }
    }

    /// The spectrogram row of frame `f`.
    fn frame(&self, b: &mut Bufs, f: usize) {
        let sym = self.sub.symbol_samples();
        let hop = sym / 4;
        let n = self.plan.len();
        let audio = &*b.audio;
        let (x, rest) = b.fft.split_at_mut(2 * n);
        let (y, tw) = rest.split_at_mut(2 * n);
        for k in 0..n {
            x[2 * k] = if k < sym {
                let i = f * hop + k;
                (if self.keep { audio[i] } else { audio[i % sym] }) as f32
            } else {
                0.0
            };
            x[2 * k + 1] = 0.0;
        }
        self.plan.run(x, y, &tw[..2 * n]);
        let row = &mut b.wf[f * self.lay.bins..(f + 1) * self.lay.bins];
        for (j, o) in row.iter_mut().enumerate() {
            let k = self.lay.bin0 + j;
            let e = x[2 * k] * x[2 * k] + x[2 * k + 1] * x[2 * k + 1];
            // Decibels of energy per sample, half-dB steps from 20 dB.
            let db = 10.0 * libm::log10f(e / sym as f32 + 1e-12);
            *o = (2.0 * (db - 20.0)).clamp(0.0, 255.0) as u8;
        }
    }

    fn wf(&self, b: &Bufs, f: usize, bin: usize) -> i32 {
        b.wf[f * self.lay.bins + bin] as i32
    }

    /// How much a start and frequency's sync tones stand above their
    /// neighbours, averaged (half-dB).
    fn sync_score(&self, b: &Bufs, start: i32, bin: usize) -> i32 {
        let (mut score, mut count) = (0i32, 0i32);
        for (blk, pattern) in SYNC_AT.iter().zip(self.sub.costas()) {
            for (k, &tone) in pattern.iter().enumerate() {
                let f = start + 4 * (blk + k) as i32;
                if f < 0 {
                    continue;
                }
                let f = f as usize;
                if f >= self.frames {
                    break;
                }
                let t = tone as usize;
                let me = self.wf(b, f, bin + 2 * t);
                if t > 0 {
                    score += me - self.wf(b, f, bin + 2 * (t - 1));
                    count += 1;
                }
                if t < 7 {
                    score += me - self.wf(b, f, bin + 2 * (t + 1));
                    count += 1;
                }
                if k > 0 && f >= 4 {
                    score += me - self.wf(b, f - 4, bin + 2 * t);
                    count += 1;
                }
                if k < 6 && f + 4 < self.frames {
                    score += me - self.wf(b, f + 4, bin + 2 * t);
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

    /// Tone amplitudes of a candidate from the spectrogram (zero for
    /// symbols outside it).
    fn levels_wf(&self, b: &Bufs, c: &Candidate) -> Levels {
        let mut lv = [[0.0f32; 8]; SYMBOLS];
        for (i, row) in lv.iter_mut().enumerate() {
            let f = c.start + 4 * i as i32;
            if f < 0 || f as usize >= self.frames {
                continue; // not heard: no opinion
            }
            for (t, v) in row.iter_mut().enumerate() {
                // Linear amplitude (the spectrogram is in half-dB).
                *v = libm::powf(10.0, self.wf(b, f as usize, c.bin + 2 * t) as f32 / 40.0);
            }
        }
        lv
    }

    /// Tone amplitudes correlated against the audio at start `t0`
    /// (samples) and tone-0 frequency `f0`.
    fn levels_audio(&self, b: &Bufs, t0: i32, f0: f32) -> Levels {
        let sym = self.sub.symbol_samples() as i32;
        let mut lv = [[0.0f32; 8]; SYMBOLS];
        for (i, row) in lv.iter_mut().enumerate() {
            let n = t0 + i as i32 * sym;
            if n < 0 || (n + sym) as usize > self.n_in {
                continue;
            }
            for (t, v) in row.iter_mut().enumerate() {
                let (re, im) = self.correlate(
                    b,
                    n as usize,
                    sym as usize,
                    f0 + self.tone_hz() * t as f32,
                    0.0,
                );
                *v = libm::sqrtf(re * re + im * im);
            }
        }
        lv
    }

    /// Soft bits (positive = 1) from tone amplitudes, scaled for the
    /// decoder.
    fn soft_bits(lv: &Levels) -> [f32; N] {
        let mut llr = [0.0f32; N];
        for k in 0..N / 3 {
            let s = &lv[data_symbol(k)];
            for bit in 0..3 {
                let mask = 4 >> bit;
                let (mut one, mut zero) = (f32::MIN, f32::MIN);
                for (t, &v) in s.iter().enumerate() {
                    if t & mask != 0 {
                        one = one.max(v);
                    } else {
                        zero = zero.max(v);
                    }
                }
                llr[3 * k + bit] = one - zero;
            }
        }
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

    /// How many sync symbols have their Costas tone strongest.
    fn sync_matches(&self, lv: &Levels) -> usize {
        let mut n = 0;
        for (blk, pattern) in SYNC_AT.iter().zip(self.sub.costas()) {
            for (k, &tone) in pattern.iter().enumerate() {
                let row = &lv[blk + k];
                let me = row[tone as usize];
                if me > 0.0 && row.iter().all(|&v| v <= me) {
                    n += 1;
                }
            }
        }
        n
    }

    /// A readable frame from soft bits by belief propagation.
    fn bp(llr: &[f32; N]) -> Option<Frame> {
        let bits = decode(llr, BP_ITERS)?;
        check(&payload_of(&bits)).filter(crate::message::readable)
    }

    /// The last try: ordered statistics decoding, judged as JS8Core does.
    fn last_try(&self, lv: &Levels) -> Option<Frame> {
        if self.sync_matches(lv) < OSD_MIN_SYNC {
            return None;
        }
        let d = crate::osd::decode(&Self::soft_bits(lv))?;
        if !d.credible() {
            return None;
        }
        check(&payload_of(&d.bits)).filter(crate::message::readable)
    }

    /// Mean noise level (half-dB units of the spectrogram, as dB): the
    /// median of a sample of it, raised by exponential noise's mean-to-
    /// median ratio.
    fn noise_db(&self, b: &Bufs) -> f32 {
        let mut v = [0u8; 2048];
        let total = self.frames * self.lay.bins;
        let n = v.len();
        for (k, o) in v.iter_mut().enumerate() {
            *o = b.wf[k * total / n];
        }
        v.sort_unstable();
        v[n / 2] as f32 / 2.0 + 20.0 + 1.6
    }

    /// Search and decode, up to `passes` rounds (subtracting what each finds
    /// when the audio is kept). Writes `out`; returns the count.
    pub fn finish(&mut self, b: &mut Bufs, out: &mut [Decode], passes: usize) -> usize {
        if !self.ready || !self.fits(b) || self.frames < 2 * SYMBOLS || out.is_empty() {
            return 0;
        }
        let noise = self.noise_db(b);
        let passes = if self.keep {
            passes.clamp(1, MAX_PASSES)
        } else {
            1
        };
        let mut n_out = 0;
        for pass in 0..passes {
            let before = n_out;
            let mut top = [Candidate {
                start: 0,
                bin: 0,
                score: i32::MIN,
            }; MAX_CANDIDATES];
            let n_top = self.candidates(b, &mut top);
            let (mut refined, mut osd) = (0, 0);
            let hop = (self.sub.symbol_samples() / 4) as i32;
            for c in &top[..n_top] {
                if n_out == out.len() {
                    break;
                }
                let mut lv = self.levels_wf(b, c);
                let mut t0 = c.start * hop;
                let mut f0 = (self.lay.bin0 + c.bin) as f32 * self.bin_hz();
                let mut frame = Self::bp(&Self::soft_bits(&lv));
                if frame.is_none() && self.keep && refined < MAX_REFINE {
                    refined += 1;
                    (t0, f0) = self.refine(b, t0, f0);
                    lv = self.levels_audio(b, t0, f0);
                    frame = Self::bp(&Self::soft_bits(&lv));
                }
                if frame.is_none() && osd < MAX_OSD {
                    osd += 1;
                    frame = self.last_try(&lv);
                }
                let Some(frame) = frame else {
                    continue;
                };
                let tone = self.tone_hz();
                if out[..n_out]
                    .iter()
                    .any(|d| d.frame == frame && libm::fabsf(d.freq_hz - f0) < 2.0 * tone)
                {
                    continue;
                }
                out[n_out] = Decode {
                    frame,
                    freq_hz: f0,
                    dt_s: t0 as f32 / SAMPLE_RATE as f32 - self.sub.start_ms() as f32 / 1000.0,
                    snr_db: self.snr(b, c, &frame, noise),
                };
                n_out += 1;
            }
            if n_out == before || pass + 1 == passes {
                break;
            }
            for d in &out[before..n_out] {
                self.subtract(b, d);
            }
            for f in 0..self.frames {
                self.frame(b, f);
            }
        }
        n_out
    }

    fn bin_hz(&self) -> f32 {
        SAMPLE_RATE as f32 / self.plan.len() as f32
    }

    fn tone_hz(&self) -> f32 {
        SAMPLE_RATE as f32 / self.sub.symbol_samples() as f32
    }

    /// Search range of starts, frames from the slot's start.
    fn start_range(&self) -> (i32, i32) {
        let hop = (self.sub.symbol_samples() / 4) as i32;
        let per_s = SAMPLE_RATE as i32 / hop;
        let nominal = (self.sub.start_ms() as i32 * SAMPLE_RATE as i32 / 1000) / hop;
        // Up to 16 symbols early or late, at most 2 s early and 2.5 s late.
        let early = 64.min(2 * per_s);
        let late = 64.min(5 * per_s / 2);
        (nominal - early, nominal + late)
    }

    /// The best sync candidates, strongest first; how many.
    fn candidates(&self, b: &Bufs, top: &mut [Candidate; MAX_CANDIDATES]) -> usize {
        let (lo, hi) = self.start_range();
        let mut n_top = 0;
        for start in lo..=hi {
            for bin in 0..self.lay.bins - 14 {
                let score = self.sync_score(b, start, bin);
                if score < MIN_SCORE {
                    continue;
                }
                let near = top[..n_top]
                    .iter()
                    .position(|t| (t.start - start).abs() <= 2 && t.bin.abs_diff(bin) <= 3);
                if let Some(k) = near {
                    if top[k].score >= score {
                        continue;
                    }
                    top.copy_within(k + 1..n_top, k);
                    n_top -= 1;
                } else if n_top == top.len() && score <= top[n_top - 1].score {
                    continue;
                }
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

    /// `sum x[n+k] e^{-j (ph0 + w k)}` over `len` samples of the audio.
    fn correlate(&self, b: &Bufs, n: usize, len: usize, f: f32, ph0: f32) -> (f32, f32) {
        let w = -2.0 * core::f32::consts::PI * f / SAMPLE_RATE as f32;
        let (wr, wi) = (libm::cosf(w), libm::sinf(w));
        let (mut pr, mut pi) = (libm::cosf(-ph0), libm::sinf(-ph0));
        let (mut sr, mut si) = (0.0f32, 0.0f32);
        for &x in &b.audio[n..n + len] {
            let x = x as f32;
            sr += x * pr;
            si += x * pi;
            let t = pr * wr - pi * wi;
            pi = pr * wi + pi * wr;
            pr = t;
        }
        (sr, si)
    }

    /// Coherent energy of a signal's sync tones at a start (samples) and
    /// frequency.
    fn sync_energy(&self, b: &Bufs, t0: i32, f0: f32) -> f32 {
        let sym = self.sub.symbol_samples();
        let mut e = 0.0f32;
        for (blk, pattern) in SYNC_AT.iter().zip(self.sub.costas()) {
            for (k, &tone) in pattern.iter().enumerate() {
                let n = t0 + ((blk + k) * sym) as i32;
                if n < 0 || n as usize + sym > self.n_in {
                    continue;
                }
                let (re, im) =
                    self.correlate(b, n as usize, sym, f0 + self.tone_hz() * tone as f32, 0.0);
                e += re * re + im * im;
            }
        }
        e
    }

    /// Refine a start (samples) and tone-0 frequency against the audio:
    /// the Costas tones' coherent energy, in two rounds of finer steps.
    fn refine(&self, b: &Bufs, mut t0: i32, mut f0: f32) -> (i32, f32) {
        let hop = self.sub.symbol_samples() as i32 / 4;
        let bin = self.bin_hz();
        for (dt, df) in [(hop / 4, bin * 0.16), (hop / 16, bin * 0.032)] {
            let mut best = (self.sync_energy(b, t0, f0), t0, f0);
            for i in -4i32..=4 {
                let e = self.sync_energy(b, t0 + i * dt, f0);
                if e > best.0 {
                    best = (e, t0 + i * dt, f0);
                }
            }
            t0 = best.1;
            for i in -4i32..=4 {
                let f = f0 + i as f32 * df;
                let e = self.sync_energy(b, t0, f);
                if e > best.0 {
                    best = (e, t0, f);
                }
            }
            t0 = best.1;
            f0 = best.2;
        }
        (t0, f0)
    }

    /// Take a decoded signal out of the audio: refine its start and
    /// frequency against the audio, then fit and subtract each symbol's tone.
    fn subtract(&self, b: &mut Bufs, d: &Decode) {
        let sym = self.sub.symbol_samples() as i32;
        let tones = crate::code::tones(self.sub, &d.frame);
        let t0 = ((d.dt_s + self.sub.start_ms() as f32 / 1000.0) * SAMPLE_RATE as f32) as i32;
        let (t0, f0) = self.refine(b, t0, d.freq_hz);
        for (i, &t) in tones.iter().enumerate() {
            let n0 = t0 + i as i32 * sym;
            let (lo, hi) = (n0.max(0), (n0 + sym).min(self.n_in as i32));
            if hi - lo < sym / 2 {
                continue;
            }
            let f = f0 + self.tone_hz() * t as f32;
            let w = 2.0 * core::f32::consts::PI * f / SAMPLE_RATE as f32;
            let ph0 = w * (lo - n0) as f32;
            let (n, len) = (lo as usize, (hi - lo) as usize);
            let (zr, zi) = self.correlate(b, n, len, f, ph0);
            let (ar, ai) = (2.0 * zr / len as f32, 2.0 * zi / len as f32);
            let (wr, wi) = (libm::cosf(w), libm::sinf(w));
            let (mut pr, mut pi) = (libm::cosf(ph0), libm::sinf(ph0));
            for x in &mut b.audio[n..n + len] {
                let y = ar * pr - ai * pi;
                *x = (*x as f32 - y).clamp(-32768.0, 32767.0) as i16;
                let t = pr * wr - pi * wi;
                pi = pr * wi + pi * wr;
                pr = t;
            }
        }
    }

    /// Signal to noise in 2500 Hz from the energy at the tones sent.
    fn snr(&self, b: &Bufs, c: &Candidate, frame: &Frame, noise_db: f32) -> f32 {
        let sent = crate::code::tones(self.sub, frame);
        let (mut sum, mut n) = (0.0f32, 0);
        for (i, &t) in sent.iter().enumerate() {
            let f = c.start + 4 * i as i32;
            if f < 0 || f as usize >= self.frames {
                continue;
            }
            let db = self.wf(b, f as usize, c.bin + 2 * t as usize) as f32 / 2.0 + 20.0;
            sum += libm::powf(10.0, db / 10.0);
            n += 1;
        }
        if n == 0 {
            return -30.0;
        }
        let sig = sum / n as f32;
        let noise = libm::powf(10.0, noise_db / 10.0);
        10.0 * libm::log10f(((sig - noise) / noise).max(1e-3))
            - 10.0 * libm::log10f(2500.0 / self.tone_hz())
    }
}
