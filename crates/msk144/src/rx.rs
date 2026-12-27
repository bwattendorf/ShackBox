//! MSK144 receiver for strong pings: find them in a slot, align to the two
//! sync words, average up to seven identical frames, read the bits and keep
//! the message when its CRC is right. No error correction (see the crate's
//! description).
//!
//! The signal processing (energy ping finder, two-sync-word correlation with
//! a per-frame frequency estimate, matched-filter bits) is ours, from the
//! QEX paper's description of the signal. Caller owns the audio buffer
//! (12 kHz, signed 16-bit mono); this module keeps only its working buffers.

use crate::waveform::baseband;
use crate::{
    code_from_frame, crc, sync_errors, CARRIER_HZ, D1, FRAME_BITS, FRAME_SAMPLES, FS_HZ, INFO_BITS,
    MSG_BITS, SPB, SYNC,
};
use core::f32::consts::PI;

/// Most decodes returned from one slot.
pub const MAX_DECODES: usize = 4;
/// Frames coherently averaged at most (the paper's limit).
const MAX_FRAMES: usize = 7;
/// Combined-frame length: one frame plus the last pulses' tails.
const COMBINED: usize = FRAME_SAMPLES + 2 * SPB;
/// Scratch window length: the frames we average plus a tail.
const WINDOW: usize = MAX_FRAMES * FRAME_SAMPLES + 2 * SPB;
/// Most candidate ping windows considered in a slot.
const MAX_WINDOWS: usize = 8;
/// Most frame-length blocks scanned for pings (covers ~37 s at 12 kHz).
const MAX_BLOCKS: usize = 512;
/// Most of a frame's 16 sync bits that may be wrong.
const SYNC_ERRORS_MAX: usize = 1;
/// Frame starts are searched every so many samples (a bit is six), then one
/// sample at a time beside the ones tried.
const D_STEP: usize = 2;
/// Frame starts tried in a window, best sync first (data can look like sync).
const STARTS: usize = 4;
/// The frequency from the two sync words' phases repeats every 36 Hz
/// (28 ms apart): so many repeats each side are looked at.
const TURNS: i32 = 3;
/// Room for a message's text.
const TEXT: usize = 32;
/// Fewer blocks than this (1.2 s) that are not digital silence: no noise
/// floor to be had from them.
const FEW_BLOCKS: usize = 16;
/// Non-zero samples kept for one sync word's reference.
const NZ: usize = 72;

/// One decoded message.
#[derive(Clone, Copy, Default)]
pub struct Decode {
    text: [u8; TEXT],
    text_len: u8,
    /// First frame start, samples from the slot start.
    pub start_sample: u32,
    /// Audio frequency offset from 1500 Hz, Hz.
    pub freq_off_hz: i16,
    /// Frames coherently averaged.
    pub frames: u8,
    /// Rough signal-to-noise estimate, dB.
    pub snr_db: i16,
}

impl Decode {
    const EMPTY: Decode = Decode {
        text: [0; TEXT],
        text_len: 0,
        start_sample: 0,
        freq_off_hz: 0,
        frames: 0,
        snr_db: 0,
    };
    /// The decoded text.
    pub fn text(&self) -> &str {
        core::str::from_utf8(&self.text[..self.text_len as usize]).unwrap_or("")
    }
}

/// A sync-word reference: non-zero baseband samples and their index.
struct SyncRef {
    idx: [u16; NZ],
    ri: [f32; NZ],
    rq: [f32; NZ],
    n: usize,
    /// Energy centroid, samples.
    centroid: f32,
}

impl SyncRef {
    fn build(first_bit: usize) -> SyncRef {
        let mut bits = [0u8; FRAME_BITS];
        let mut active = [false; FRAME_BITS];
        for (i, &b) in SYNC.iter().enumerate() {
            bits[first_bit + i] = b;
            active[first_bit + i] = true;
        }
        let mut idx = [0u16; NZ];
        let mut ri = [0.0f32; NZ];
        let mut rq = [0.0f32; NZ];
        let mut n = 0usize;
        let mut num = 0.0f32;
        let mut den = 0.0f32;
        baseband(&bits, SPB, Some(&active), |k, i, q| {
            if k < FRAME_SAMPLES && (libm::fabsf(i) + libm::fabsf(q)) > 1e-6 && n < NZ {
                idx[n] = k as u16;
                ri[n] = i;
                rq[n] = q;
                let e = i * i + q * q;
                num += e * k as f32;
                den += e;
                n += 1;
            }
        });
        let centroid = if den > 0.0 { num / den } else { 0.0 };
        SyncRef {
            idx,
            ri,
            rq,
            n,
            centroid,
        }
    }
}

/// The receiver and its working buffers.
pub struct Decoder {
    off_min: f32,
    off_max: f32,
    off_step: f32,
    ping_factor: f32,
    ref1: SyncRef,
    ref2: SyncRef,
    zi: [f32; WINDOW],
    zq: [f32; WINDOW],
    ci: [f32; COMBINED],
    cq: [f32; COMBINED],
    /// The best sync score and its mixing frequency for each frame start.
    score: [(f32, f32); FRAME_SAMPLES],
}

/// Complex number as a pair, to keep the code free of a dependency.
#[derive(Clone, Copy, Default)]
struct C {
    re: f32,
    im: f32,
}

impl C {
    fn mag(self) -> f32 {
        libm::sqrtf(self.re * self.re + self.im * self.im)
    }
    fn arg(self) -> f32 {
        libm::atan2f(self.im, self.re)
    }
}

/// A window's frames, as the sync words place them.
struct Frames {
    /// The first one's start in the window, samples.
    d: usize,
    /// Samples in the window.
    filled: usize,
    /// How many.
    n: usize,
    /// Each one's two sync correlations.
    c1: [C; MAX_FRAMES],
    c2: [C; MAX_FRAMES],
    /// A frame whose first is weaker than this is left out.
    strong: f32,
    /// Samples between the two sync words' centres.
    dt: f32,
}

impl Frames {
    /// Is frame `k` part of a pass? Pass 0: all the strong ones; pass `p`:
    /// frame `p - 1` alone.
    fn take(&self, pass: usize, k: usize) -> bool {
        (pass == 0 || pass == k + 1) && self.c1[k].mag() >= self.strong
    }
}

impl Default for Decoder {
    fn default() -> Self {
        Self::new()
    }
}

impl Decoder {
    /// A decoder with the default search (+-100 Hz in 20 Hz steps).
    pub fn new() -> Decoder {
        Decoder {
            off_min: -100.0,
            off_max: 100.0,
            off_step: 20.0,
            ping_factor: 1.4,
            ref1: SyncRef::build(0),
            ref2: SyncRef::build(SYNC.len() + D1),
            zi: [0.0; WINDOW],
            zq: [0.0; WINDOW],
            ci: [0.0; COMBINED],
            cq: [0.0; COMBINED],
            score: [(0.0, 0.0); FRAME_SAMPLES],
        }
    }

    /// Set the audio frequency-offset search: from `min` to `max` Hz about
    /// 1500 Hz, in `step` Hz. Clamped to sane values.
    pub fn set_search(&mut self, min_hz: f32, max_hz: f32, step_hz: f32) {
        self.off_min = min_hz.clamp(-1000.0, 0.0);
        self.off_max = max_hz.clamp(0.0, 1000.0);
        self.off_step = step_hz.clamp(1.0, 50.0);
    }

    /// Fill `zi`/`zq` with the window mixed to baseband at `mix_hz`, from
    /// `x[start..]`, for `len` samples (clamped to the buffers and `x`).
    /// Returns the number of samples filled.
    fn mix(&mut self, x: &[i16], start: usize, len: usize, mix_hz: f32) -> usize {
        let w = 2.0 * PI * mix_hz / FS_HZ as f32;
        let have = x.len().saturating_sub(start);
        let n = len.min(WINDOW).min(have);
        for k in 0..n {
            let ph = w * k as f32;
            let s = x[start + k] as f32;
            self.zi[k] = s * libm::cosf(ph);
            self.zq[k] = -s * libm::sinf(ph);
        }
        n
    }

    /// Correlate one sync reference against the baseband at offset `base`:
    /// `sum conj(ref) * z`. `base + idx` must be within `filled`.
    fn corr(&self, r: &SyncRef, base: usize, filled: usize) -> C {
        let mut re = 0.0f32;
        let mut im = 0.0f32;
        for t in 0..r.n {
            let p = base + r.idx[t] as usize;
            if p >= filled {
                break;
            }
            let (zi, zq) = (self.zi[p], self.zq[p]);
            let (ri, rq) = (r.ri[t], r.rq[t]);
            // conj(ref) * z = (ri - j rq)(zi + j zq)
            re += ri * zi + rq * zq;
            im += ri * zq - rq * zi;
        }
        C { re, im }
    }

    /// Find candidate ping windows, the strongest first: `(start_sample,
    /// frames)` pairs.
    fn find_windows(&self, x: &[i16]) -> ([(usize, usize); MAX_WINDOWS], usize) {
        let mut out = [(0usize, 0usize); MAX_WINDOWS];
        // Block energies, one block a frame long.
        let mut e = [0.0f32; MAX_BLOCKS];
        let mut nb = 0usize;
        for (o, b) in e.iter_mut().zip(x.chunks_exact(FRAME_SAMPLES)) {
            *o = b.iter().map(|&v| v as f32 * v as f32).sum();
            nb += 1;
        }
        if nb == 0 {
            return (out, 0);
        }
        // The noise floor is the median of the blocks that are not digital
        // silence (a recording or a slot joined late can hold much of it).
        let mut sorted = [0.0f32; MAX_BLOCKS];
        let mut ns = 0usize;
        for &v in e[..nb].iter().filter(|&&v| v > 0.0) {
            sorted[ns] = v;
            ns += 1;
        }
        if ns == 0 {
            return (out, 0);
        }
        sorted[..ns].sort_unstable_by(f32::total_cmp);
        // So few blocks with anything in them are all worth a try.
        let thresh = if ns < FEW_BLOCKS {
            f32::MIN_POSITIVE
        } else {
            sorted[ns / 2] * self.ping_factor
        };
        let mut count = 0usize;
        while count < MAX_WINDOWS {
            let (peak, top) =
                e[..nb]
                    .iter()
                    .enumerate()
                    .fold((0, 0.0f32), |m, (i, &v)| if v > m.1 { (i, v) } else { m });
            // Nothing stands out: a signal that fills the slot, perhaps.
            if top <= 0.0 || (top < thresh && count > 0) {
                break;
            }
            // Its run of strong blocks, a block more each side, at most
            // MAX_FRAMES of them with the peak among them.
            let (mut lo, mut hi) = (peak, peak + 1);
            while lo > 0 && e[lo - 1] >= thresh && peak - lo < MAX_FRAMES / 2 {
                lo -= 1;
            }
            while hi < nb && e[hi] >= thresh && hi - lo < MAX_FRAMES - 1 {
                hi += 1;
            }
            e[lo..hi].fill(0.0);
            lo = lo.saturating_sub(1);
            hi = (hi + 1).min(nb).min(lo + MAX_FRAMES);
            out[count] = (lo * FRAME_SAMPLES, hi - lo);
            count += 1;
            if top < thresh {
                break;
            }
        }
        (out, count)
    }

    /// Try to decode one window. Returns a decode on CRC success.
    fn decode_window(&mut self, x: &[i16], start: usize, frames: usize) -> Option<Decode> {
        let navail = frames.clamp(1, MAX_FRAMES);
        let span = navail * FRAME_SAMPLES + 2 * SPB;

        // Frequency / timing search.
        self.score.fill((0.0, 0.0));
        let steps = ((self.off_max - self.off_min) / self.off_step) as i32 + 1;
        for si in 0..steps.max(1) {
            let mix_hz = CARRIER_HZ + self.off_min + si as f32 * self.off_step;
            let filled = self.mix(x, start, span, mix_hz);
            for d in (0..FRAME_SAMPLES).step_by(D_STEP) {
                let score = self.sync_score(d, navail, filled);
                if score > self.score[d].0 {
                    self.score[d] = (score, mix_hz);
                }
            }
        }
        for _ in 0..STARTS {
            let (d, (top, mix_hz)) =
                self.score
                    .iter()
                    .enumerate()
                    .fold(
                        (0, (0.0, 0.0)),
                        |m, (i, &v)| {
                            if v.0 > m.1 .0 {
                                (i, v)
                            } else {
                                m
                            }
                        },
                    );
            if top <= 0.0 {
                break;
            }
            let near = d.saturating_sub(SPB / 2)..(d + SPB / 2 + 1).min(FRAME_SAMPLES);
            self.score[near].fill((0.0, 0.0));
            // The start to the sample.
            let filled = self.mix(x, start, span, mix_hz);
            let fine = (d.saturating_sub(1)..(d + 2).min(FRAME_SAMPLES))
                .map(|d| (self.sync_score(d, navail, filled), d))
                .fold((0.0, d), |m, v| if v.0 > m.0 { v } else { m });
            let found = self.decode_at(start, navail, filled, mix_hz, fine.1);
            if found.is_some() {
                return found;
            }
        }
        None
    }

    /// How well the sync words fit frames starting at `d` in the window.
    fn sync_score(&self, d: usize, navail: usize, filled: usize) -> f32 {
        (0..navail)
            .map(|k| d + k * FRAME_SAMPLES)
            .take_while(|base| base + FRAME_SAMPLES <= filled)
            .map(|base| {
                self.corr(&self.ref1, base, filled).mag()
                    + self.corr(&self.ref2, base, filled).mag()
            })
            .sum()
    }

    /// Try the frames of the mixed window (`filled` samples at `mix_hz`)
    /// that start at `d`.
    fn decode_at(
        &mut self,
        start: usize,
        navail: usize,
        filled: usize,
        mix_hz: f32,
        d: usize,
    ) -> Option<Decode> {
        // Per-frame sync correlations.
        let mut c1 = [C::default(); MAX_FRAMES];
        let mut c2 = [C::default(); MAX_FRAMES];
        let mut maxm = 0.0f32;
        let mut nframes = 0usize;
        for k in 0..navail {
            let base = d + k * FRAME_SAMPLES;
            if base + FRAME_SAMPLES > filled {
                break;
            }
            c1[k] = self.corr(&self.ref1, base, filled);
            c2[k] = self.corr(&self.ref2, base, filled);
            maxm = maxm.max(c1[k].mag());
            nframes = k + 1;
        }
        if nframes == 0 || maxm <= 0.0 {
            return None;
        }

        let f = Frames {
            d,
            filled,
            n: nframes,
            c1,
            c2,
            strong: 0.3 * maxm,
            dt: (self.ref2.centroid - self.ref1.centroid).max(1.0),
        };
        // All the frames together, then each alone (a ping that changes under
        // way can have one good frame and a poor sum).
        for pass in 0..=if nframes > 1 { nframes } else { 0 } {
            // Which repeat of the frequency: the one with the most open eye.
            let mut best = (0.0f32, 0.0f32);
            for m in -TURNS..=TURNS {
                let turn = m as f32 * 2.0 * PI / f.dt;
                self.sum_frames(&f, pass, turn);
                let mut eye = 0.0;
                self.bits(|_, y| eye += libm::fabsf(y));
                if eye > best.0 {
                    best = (eye, turn);
                }
            }
            let (combined, resid) = self.sum_frames(&f, pass, best.1);
            if combined == 0 {
                continue;
            }
            let Some((text, snr_db)) = self.read_frame() else {
                continue;
            };
            let resid_hz = resid * FS_HZ as f32 / (2.0 * PI);
            let first = (0..nframes).find(|&k| f.take(pass, k)).unwrap_or(0);
            let mut out = Decode::EMPTY;
            let t = text.as_str().as_bytes();
            let n = t.len().min(TEXT);
            out.text[..n].copy_from_slice(&t[..n]);
            out.text_len = n as u8;
            out.start_sample = (start + d + first * FRAME_SAMPLES) as u32;
            out.freq_off_hz = (mix_hz - CARRIER_HZ + resid_hz).clamp(-900.0, 900.0) as i16;
            out.frames = combined;
            out.snr_db = snr_db;
            return Some(out);
        }
        None
    }

    /// Sum the frames of a `pass` ([`Frames::take`]), each turned back by its own phase and
    /// frequency (from its two sync words, `turn` radians a sample more):
    /// how many, and their mean frequency left, radians a sample.
    fn sum_frames(&mut self, f: &Frames, pass: usize, turn: f32) -> (u8, f32) {
        self.ci.fill(0.0);
        self.cq.fill(0.0);
        let mut n = 0u8;
        let mut sum = 0.0f32;
        for k in (0..f.n).filter(|&k| f.take(pass, k)) {
            let (a, b) = (f.c1[k], f.c2[k]);
            let prod = C {
                re: b.re * a.re + b.im * a.im,
                im: b.im * a.re - b.re * a.im,
            };
            let delta = prod.arg() / f.dt + turn;
            self.add_frame(f.d + k * FRAME_SAMPLES, f.filled, a.arg(), delta);
            sum += delta;
            n += 1;
        }
        (n, sum / n.max(1) as f32)
    }

    /// Each bit of the summed frame: its place and matched-filter value.
    fn bits(&self, mut put: impl FnMut(usize, f32)) {
        for k in 0..FRAME_BITS {
            // Odd bits on I, even bits on Q, each from its own bit period.
            put(
                k,
                matched(if k % 2 == 1 { &self.ci } else { &self.cq }, k * SPB),
            );
        }
    }

    /// Add the frame at `base` to the sum, turned back by `phi0` at the first
    /// sync word and `delta` a sample.
    fn add_frame(&mut self, base: usize, filled: usize, phi0: f32, delta: f32) {
        let frame = self.zi[..filled].iter().zip(&self.zq[..filled]).skip(base);
        let sum = self.ci.iter_mut().zip(self.cq.iter_mut());
        for (n, ((ci, cq), (&zi, &zq))) in sum.zip(frame).enumerate() {
            let ph = phi0 + delta * (n as f32 - self.ref1.centroid);
            let (c, s) = (libm::cosf(ph), libm::sinf(ph));
            *ci += zi * c + zq * s;
            *cq += zq * c - zi * s;
        }
    }

    /// Read the summed frame: its text and SNR estimate when the sync words
    /// and the CRC are right and the message is of a kind we can show.
    fn read_frame(&self) -> Option<(ft8::message::Msg, i16)> {
        let mut bits = [0u8; FRAME_BITS];
        let (mut sum, mut sq) = (0.0f32, 0.0f32);
        self.bits(|k, y| {
            bits[k] = (y > 0.0) as u8;
            sum += libm::fabsf(y);
            sq += y * y;
        });
        if sync_errors(&bits) > SYNC_ERRORS_MAX {
            return None;
        }
        let code = code_from_frame(&bits);
        let mut info = [0u8; INFO_BITS];
        for (o, &b) in info.iter_mut().zip(&code) {
            *o = b;
        }
        let msg = crc::check(&info)?;
        let ft8::message::Unpacked::Text(text) = ft8::message::unpack(&payload(&msg)) else {
            return None;
        };
        // The bits' size against their spread: the SNR in one bit's matched
        // filter (1 ms, about 1 kHz wide), then to 2500 Hz.
        let mean = sum / FRAME_BITS as f32;
        let var = (sq / FRAME_BITS as f32 - mean * mean).max(1e-6 * mean * mean);
        let snr = 10.0 * libm::log10f((mean * mean / (2.0 * var)).max(1e-3)) - 1.0;
        Some((text, snr.clamp(-30.0, 60.0) as i16))
    }

    /// Decode a whole slot. Writes up to [`MAX_DECODES`] distinct messages
    /// into `out` and returns how many.
    pub fn decode(&mut self, samples: &[i16], out: &mut [Decode; MAX_DECODES]) -> usize {
        let (windows, nwin) = self.find_windows(samples);
        let mut count = 0usize;
        for &(start, frames) in windows.iter().take(nwin) {
            if count >= MAX_DECODES {
                break;
            }
            if let Some(dec) = self.decode_window(samples, start, frames) {
                // de-duplicate by text
                let dup = out.iter().take(count).any(|o| o.text() == dec.text());
                if !dup {
                    out[count] = dec;
                    count += 1;
                }
            }
        }
        count
    }
}

/// The 77 message bits as FT8's ten payload bytes.
fn payload(msg: &[u8; MSG_BITS]) -> [u8; 10] {
    let mut p = [0u8; 10];
    for (i, &b) in msg.iter().enumerate() {
        p[i / 8] |= (b & 1) << (7 - i % 8);
    }
    p
}

/// Matched filter (half-sine) over one bit's pulse starting at `s0`.
fn matched(buf: &[f32; COMBINED], s0: usize) -> f32 {
    let two = 2 * SPB;
    let mut acc = 0.0f32;
    for u in 0..two {
        let p = s0 + u;
        if p >= buf.len() {
            break;
        }
        acc += buf[p] * libm::sinf(PI * u as f32 / (2.0 * SPB as f32));
    }
    acc
}
