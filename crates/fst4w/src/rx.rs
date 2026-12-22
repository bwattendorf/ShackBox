//! FST4W-120 receiver: 12 kHz audio for one 120 s slot in, decoded spots
//! out, each a [`wspr::rx::Spot`] so a "who heard me" feature that already
//! takes WSPR spots takes these unchanged.
//!
//! The front end is the one ShackBox's WSPR receiver uses, because FST4W-120
//! keys at almost the same rate (1.46 Hz tones, 0.683 s symbols):
//!
//! 1. The audio is mixed down by 1500 Hz, low-pass filtered and decimated by
//!    32 to a complex stream at 375 Hz, so a symbol is 256 samples.
//! 2. Every quarter symbol the last 256 samples go through a 512-point FFT;
//!    bins are 0.732 Hz apart and the four tones sit two bins apart.
//! 3. [`Receiver::finish`] scores every start and frequency against the 40
//!    known sync symbols (five eight-symbol words), takes the strongest
//!    peaks, reads the four tone energies of each of the 120 data symbols and
//!    hands them to [`crate::decode_amps`] (CRC-checked LDPC).
//!
//! Only the 120 s sub-mode has this 12 kHz front end; the encoder and
//! modulator cover all four sub-modes. Frequency drift across the slot and
//! signals closer than a few hertz are not handled.
//!
//! No allocation. The struct is about 0.9 MB; put it in static memory.

use crate::{decode_amps, is_sync, ldpc, Submode, DATA_SYMBOLS, SYMBOLS, SYNC_WORDS};
use wspr::rx::Spot;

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
/// Frames held: 160 symbols span 4*159+1 = 637, plus room to search the
/// start. 688 frames is 117.4 s.
pub const FRAMES: usize = 688;
/// Frames spanned by one transmission.
const TX_FRAMES: usize = 4 * (SYMBOLS - 1) + 1;
/// Latest start frame tried (about 8 s late).
const MAX_START: usize = FRAMES - TX_FRAMES;
/// Peaks tried per slot.
const MAX_CANDIDATES: usize = 24;
/// Spots kept.
pub const MAX_SPOTS: usize = 8;
/// Tone spacing in bins (1.465 Hz over 0.732 Hz).
const TONE_BINS: usize = 2;
/// Highest base bin so b + 2*3 stays in range.
const BIN_HI: usize = BINS - 2 * TONE_BINS * 3 / 2 - 1;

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
    code: ldpc::Code,
    ready: bool,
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
            code: ldpc::Code::zeroed(),
            ready: false,
        }
    }

    /// Prepare for a new slot (call on the UTC minute the slot starts, then
    /// feed audio from that instant).
    pub fn start(&mut self) {
        if !self.ready {
            self.code = ldpc::Code::new();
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

    /// Frames of spectrogram so far.
    pub fn frames(&self) -> usize {
        self.frames
    }

    /// Feed audio. Samples past the end of the slot are ignored.
    pub fn push(&mut self, x: &[i16]) {
        if !self.ready {
            return;
        }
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

    fn frame(&mut self, f: usize) {
        let mut re = [0.0f32; FFT_N];
        let mut im = [0.0f32; FFT_N];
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

    /// The expected sync tone (0..=3) of symbol `pos`.
    fn sync_tone(pos: usize) -> u8 {
        SYNC_WORDS[pos / 32][pos % 32]
    }

    /// Decode the slot. Spots are written to `out`; the count is returned.
    pub fn finish(&mut self, out: &mut [Option<Spot>; MAX_SPOTS]) -> usize {
        *out = [None; MAX_SPOTS];
        if self.frames < TX_FRAMES {
            return 0;
        }
        let last_start = (self.frames - TX_FRAMES).min(MAX_START);
        // Score every start and base frequency against the 40 sync symbols:
        // the energy at each symbol's known tone, less the mean of the other
        // three tones.
        for s in 0..=last_start {
            for b in 0..BIN_HI {
                let mut m = 0.0f32;
                for pos in 0..SYMBOLS {
                    if !is_sync(pos) {
                        continue;
                    }
                    let r = &self.spec[s + 4 * pos];
                    let tone = Self::sync_tone(pos) as usize;
                    let want = r[b + 2 * tone];
                    let mut other = 0.0f32;
                    for t in 0..4 {
                        if t != tone {
                            other += r[b + 2 * t];
                        }
                    }
                    m += want - other / 3.0;
                }
                self.score[s][b] = m;
            }
        }
        let noise = self.noise_per_bin();
        let mut n_out = 0;
        for _ in 0..MAX_CANDIDATES {
            // Strongest remaining peak.
            let (mut bs, mut bb, mut best) = (0usize, 0usize, f32::MIN);
            for s in 0..=last_start {
                for b in 0..BIN_HI {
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
            // Clear it and its neighbours.
            for s in bs.saturating_sub(3)..=(bs + 3).min(last_start) {
                for b in bb.saturating_sub(3)..=(bb + 3).min(BIN_HI - 1) {
                    self.score[s][b] = f32::MIN;
                }
            }
            // Try the peak and its nearest time/frequency neighbours.
            let tries = [(0i32, 0i32), (1, 0), (-1, 0), (0, 1), (0, -1)];
            for (ds, db) in tries {
                let s = bs as i32 + ds;
                let b = bb as i32 + db;
                if s < 0 || b < 0 || s as usize > last_start || b as usize >= BIN_HI {
                    continue;
                }
                if let Some(spot) = self.try_decode(s as usize, b as usize, noise) {
                    let dup = out.iter().flatten().any(|o| o.message == spot.message);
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

    /// Median bin energy of the spectrogram divided by ln 2 (noise energy is
    /// exponentially distributed).
    fn noise_per_bin(&self) -> f32 {
        let mut v = [0.0f32; 4096];
        let total = self.frames * BINS;
        let n = v.len();
        for (k, o) in v.iter_mut().enumerate() {
            let i = k * total / n;
            *o = self.spec[i / BINS][i % BINS];
        }
        v.sort_unstable_by(|a, b| a.partial_cmp(b).unwrap_or(core::cmp::Ordering::Equal));
        (v[v.len() / 2] / core::f32::consts::LN_2).max(1e-9)
    }

    fn try_decode(&self, s: usize, b: usize, noise: f32) -> Option<Spot> {
        let mut amps = [[0.0f32; 4]; DATA_SYMBOLS];
        let mut d = 0usize;
        for pos in 0..SYMBOLS {
            if is_sync(pos) {
                continue;
            }
            let r = &self.spec[s + 4 * pos];
            for t in 0..4 {
                amps[d][t] = libm::sqrtf(r[b + 2 * t].max(0.0));
            }
            d += 1;
        }
        let message = decode_amps(&self.code, &amps, 1.0)?;
        // SNR: mean energy at the sent tones (data and sync) over noise.
        let t = crate::tones(message_to_packed(&message)?);
        let mut sig = 0.0f32;
        for (pos, &tone) in t.iter().enumerate() {
            sig += self.spec[s + 4 * pos][b + 2 * tone as usize];
        }
        sig /= SYMBOLS as f32;
        let snr = 10.0 * libm::log10f(((sig - noise) / noise).max(1e-3))
            - 10.0 * libm::log10f(2500.0 / Submode::S120.tone_hz());
        Some(Spot {
            message,
            freq_hz: 1500.0 + (b as f32 - CENTER as f32) * BIN_HZ,
            dt_s: (s * HOP * DECIM) as f32 / SAMPLE_RATE as f32 - 1.0,
            snr_db: snr,
        })
    }
}

/// A decoded [`wspr::Message`] back to its packed form (to re-make its
/// tones for the SNR estimate). `None` is impossible for a message that came
/// from [`wspr::unpack`], but it is handled rather than panicking.
fn message_to_packed(m: &crate::Message) -> Option<crate::Packed> {
    wspr::pack(m.call(), m.grid(), m.dbm).ok()
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

/// In-place radix-2 FFT of `FFT_N` points.
fn fft(re: &mut [f32; FFT_N], im: &mut [f32; FFT_N], tw: &[(f32, f32); FFT_N / 2]) {
    let bits = FFT_N.trailing_zeros();
    for i in 0..FFT_N {
        let j = ((i as u32).reverse_bits() >> (32 - bits)) as usize;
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
                let (a, c) = (start + k, start + k + len / 2);
                let tr = re[c] * wr - im[c] * wi;
                let ti = re[c] * wi + im[c] * wr;
                re[c] = re[a] - tr;
                im[c] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
        len *= 2;
    }
}
