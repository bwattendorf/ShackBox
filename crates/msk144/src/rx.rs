//! MSK144 receiver: find short pings in a slot, align to the frame sync,
//! coherently average up to seven identical frames, demodulate the OQPSK
//! bits and decode the (128,80) LDPC code with the CRC.
//!
//! Written from the paper's description of the receiver (ping detection,
//! coherent averaging of up to seven frames) in our own code. The signal
//! processing (envelope ping finder, two-sync-word correlation with a
//! per-frame frequency estimate, matched-filter demodulation) is ours; no
//! WSJT-X or other GPL code was read. Caller owns the audio buffer (12 kHz,
//! signed 16-bit mono); this crate keeps only small working state.

use crate::modulator::baseband;
use crate::{
    crc, ldpc, message, CARRIER_HZ, CODE_BITS, FRAME_BITS, FRAME_SAMPLES, FS_HZ, SPB, SYNC,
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
/// Non-zero samples kept for one sync word's reference.
const NZ: usize = 72;

/// One decoded message.
#[derive(Clone, Copy, Default)]
pub struct Decode {
    text: [u8; 24],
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
        text: [0; 24],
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

impl Default for Decoder {
    fn default() -> Self {
        Self::new()
    }
}

impl Decoder {
    /// A decoder with the default search (+-100 Hz in 10 Hz steps).
    pub fn new() -> Decoder {
        Decoder {
            off_min: -100.0,
            off_max: 100.0,
            off_step: 10.0,
            ping_factor: 2.5,
            ref1: SyncRef::build(0),
            ref2: SyncRef::build(SYNC.len() + 48),
            zi: [0.0; WINDOW],
            zq: [0.0; WINDOW],
            ci: [0.0; COMBINED],
            cq: [0.0; COMBINED],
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

    /// Find candidate ping windows: `(start_sample, frames)` pairs.
    fn find_windows(&self, x: &[i16]) -> ([(usize, usize); MAX_WINDOWS], usize) {
        let mut out = [(0usize, 0usize); MAX_WINDOWS];
        let mut count = 0usize;
        let nblocks = x.len() / FRAME_SAMPLES;
        if nblocks == 0 {
            return (out, 0);
        }
        // Block energies.
        let mut e = [0.0f32; MAX_BLOCKS];
        let nb = nblocks.min(e.len());
        for b in 0..nb {
            let mut s = 0.0f32;
            for k in 0..FRAME_SAMPLES {
                let v = x[b * FRAME_SAMPLES + k] as f32;
                s += v * v;
            }
            e[b] = s;
        }
        // Noise floor = a low value (20th percentile via simple scan).
        let mut sorted_small = f32::INFINITY;
        let mut maxe = 0.0f32;
        let mut sum = 0.0f32;
        for &v in e.iter().take(nb) {
            if v < sorted_small {
                sorted_small = v;
            }
            if v > maxe {
                maxe = v;
            }
            sum += v;
        }
        let mean = sum / nb as f32;
        // Threshold: above the quieter blocks but also a fraction of the peak.
        let noise = sorted_small.max(mean * 0.25).max(1.0);
        let thresh = (noise * self.ping_factor).max(maxe * 0.15);
        // Runs of blocks above threshold become windows.
        let mut b = 0usize;
        while b < nb && count < MAX_WINDOWS {
            if e[b] >= thresh {
                let run_start = b;
                while b < nb && e[b] >= thresh {
                    b += 1;
                }
                let run_len = b - run_start;
                let start = run_start.saturating_sub(1) * FRAME_SAMPLES;
                let frames = (run_len + 1).min(MAX_FRAMES);
                out[count] = (start, frames);
                count += 1;
            } else {
                b += 1;
            }
        }
        // Nothing stood out: treat the whole slot (first frames) as one ping.
        if count == 0 {
            out[0] = (0, nblocks.min(MAX_FRAMES));
            count = 1;
        }
        (out, count)
    }

    /// Try to decode one window. Returns a decode on CRC success.
    fn decode_window(&mut self, x: &[i16], start: usize, frames: usize) -> Option<Decode> {
        let navail = frames.clamp(1, MAX_FRAMES);
        let span = navail * FRAME_SAMPLES + 2 * SPB;

        // Frequency / timing search.
        let steps = ((self.off_max - self.off_min) / self.off_step) as i32 + 1;
        let mut best = (-1.0f32, 0.0f32, 0usize); // (score, mix_hz, d)
        for si in 0..steps.max(1) {
            let off = self.off_min + si as f32 * self.off_step;
            let mix_hz = CARRIER_HZ + off;
            let filled = self.mix(x, start, span, mix_hz);
            if filled < FRAME_SAMPLES {
                continue;
            }
            for d in 0..FRAME_SAMPLES {
                let mut score = 0.0f32;
                let mut used = 0;
                for k in 0..navail {
                    let base = d + k * FRAME_SAMPLES;
                    if base + FRAME_SAMPLES > filled {
                        break;
                    }
                    score += self.corr(&self.ref1, base, filled).mag();
                    score += self.corr(&self.ref2, base, filled).mag();
                    used += 1;
                }
                if used > 0 && score > best.0 {
                    best = (score, mix_hz, d);
                }
            }
        }
        if best.0 <= 0.0 {
            return None;
        }

        // Coherent combine at the best (mix_hz, d).
        let (_, mix_hz, d) = best;
        let filled = self.mix(x, start, span, mix_hz);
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

        for v in self.ci.iter_mut() {
            *v = 0.0;
        }
        for v in self.cq.iter_mut() {
            *v = 0.0;
        }
        let dt = (self.ref2.centroid - self.ref1.centroid).max(1.0);
        let mut combined = 0usize;
        let mut noise_acc = 0.0f32;
        let mut noise_n = 0usize;
        for k in 0..nframes {
            if c1[k].mag() < 0.3 * maxm {
                continue;
            }
            let base = d + k * FRAME_SAMPLES;
            let phi0 = c1[k].arg();
            // delta phase per sample from the two sync words
            let prod = C {
                re: c2[k].re * c1[k].re + c2[k].im * c1[k].im,
                im: c2[k].im * c1[k].re - c2[k].re * c1[k].im,
            };
            let delta = prod.arg() / dt;
            for n in 0..COMBINED {
                let p = base + n;
                if p >= filled {
                    break;
                }
                let ph = phi0 + delta * (n as f32 - self.ref1.centroid);
                let (c, s) = (libm::cosf(ph), libm::sinf(ph));
                let zi = self.zi[p];
                let zq = self.zq[p];
                self.ci[n] += zi * c + zq * s;
                self.cq[n] += zq * c - zi * s;
            }
            combined += 1;
            // crude noise from the window tail power
            noise_acc += c1[k].mag();
            noise_n += 1;
        }
        if combined == 0 {
            return None;
        }

        // Demodulate the 128 code bits with a matched filter.
        let mut y = [0.0f32; CODE_BITS];
        let mut mean_abs = 0.0f32;
        for (j, yj) in y.iter_mut().enumerate() {
            let fb = if j < 48 {
                SYNC.len() + j
            } else {
                2 * SYNC.len() + 48 + (j - 48)
            };
            let v = if fb % 2 == 1 {
                // I channel (odd bits)
                let m = (fb - 1) / 2;
                let s0 = m * 2 * SPB;
                matched(&self.ci, s0)
            } else {
                // Q channel (even bits), delayed by one bit period
                let m = fb / 2;
                let s0 = m * 2 * SPB + SPB;
                matched(&self.cq, s0)
            };
            *yj = v;
            mean_abs += libm::fabsf(v);
        }
        mean_abs = (mean_abs / CODE_BITS as f32).max(1e-6);

        // LLR: Re/Im > 0 means bit 1 (a = +1), so bit-0 preference is -y.
        let mut llr = [0.0f32; CODE_BITS];
        for (o, &v) in llr.iter_mut().zip(y.iter()) {
            *o = (-v / mean_abs) * 2.5;
        }

        let mut code = [0u8; CODE_BITS];
        if !ldpc::decode(&llr, &mut code) {
            return None;
        }
        // The frame layout put the code bits as D48 then D80; our llr were
        // indexed in code order already, so `code` is the codeword.
        let mut info = [0u8; crate::INFO_BITS];
        for (o, &b) in info.iter_mut().zip(code.iter()) {
            *o = b;
        }
        let msg = crc::check(&info)?;
        let text = message::unpack(&msg)?;

        let mut d_out = Decode::EMPTY;
        let s = text.as_str();
        let b = s.as_bytes();
        let n = b.len().min(24);
        d_out.text[..n].copy_from_slice(&b[..n]);
        d_out.text_len = n as u8;
        d_out.start_sample = (start + d) as u32;
        // frequency offset: coarse mix plus the per-frame residual estimate
        let resid = {
            let k0 = (0..nframes)
                .find(|&k| c1[k].mag() >= 0.3 * maxm)
                .unwrap_or(0);
            let prod = C {
                re: c2[k0].re * c1[k0].re + c2[k0].im * c1[k0].im,
                im: c2[k0].im * c1[k0].re - c2[k0].re * c1[k0].im,
            };
            (prod.arg() / dt) * FS_HZ as f32 / (2.0 * PI)
        };
        d_out.freq_off_hz = (mix_hz - CARRIER_HZ + resid).clamp(-900.0, 900.0) as i16;
        d_out.frames = combined as u8;
        // rough SNR: matched-filter signal vs its spread
        let snr = if noise_n > 0 {
            let avg = noise_acc / noise_n as f32;
            10.0 * libm::log10f((avg * avg / (mean_abs * mean_abs)).max(1e-3))
        } else {
            0.0
        };
        d_out.snr_db = snr.clamp(-30.0, 60.0) as i16;
        Some(d_out)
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

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{encode, modulator};

    fn ping(
        text: &str,
        n_frames: usize,
        carrier_off: f32,
        start: usize,
        slot_len: usize,
    ) -> Vec<i16> {
        let code = encode(text).expect("packable");
        let need = modulator::sample_len(n_frames, SPB);
        let mut sig = vec![0i16; need];
        let n = modulator::modulate_at(
            &code,
            n_frames,
            SPB,
            12000.0,
            CARRIER_HZ + carrier_off,
            &mut sig,
        );
        assert_eq!(n, need);
        let mut buf = vec![0i16; slot_len];
        for (i, out) in buf.iter_mut().enumerate() {
            if i >= start && i - start < n {
                *out = sig[i - start];
            }
        }
        buf
    }

    #[test]
    fn decoder_state_is_small() {
        // The whole receiver (its working buffers) is the only sizeable
        // state the firmware keeps for MSK144. Guard it and report it.
        let sz = core::mem::size_of::<Decoder>();
        eprintln!("size_of::<Decoder>() = {sz} bytes");
        assert!(sz <= 64 * 1024, "Decoder is {sz} bytes");
    }

    #[test]
    fn decodes_with_a_frequency_offset() {
        for off in [-60.0f32, -17.0, 0.0, 23.0, 60.0] {
            let buf = ping("CQ K1ABC FN42", 4, off, 3000, 24_000);
            let mut d = Decoder::new();
            let mut out = [Decode::default(); MAX_DECODES];
            let n = d.decode(&buf, &mut out);
            assert_eq!(n, 1, "offset {off}: decode count");
            assert_eq!(out[0].text(), "CQ K1ABC FN42", "offset {off}");
            assert!(
                (out[0].freq_off_hz as f32 - off).abs() <= 8.0,
                "offset {off}: got {}",
                out[0].freq_off_hz
            );
        }
    }

    #[test]
    fn two_pings_in_one_slot_both_decode() {
        let a = encode("CQ K1ABC FN42").expect("a");
        let b = encode("K1ABC W9XYZ -11").expect("b");
        let need = modulator::sample_len(3, SPB);
        let mut sa = vec![0i16; need];
        let mut sb = vec![0i16; need];
        modulator::modulate(&a, 3, SPB, 12000.0, &mut sa);
        modulator::modulate(&b, 3, SPB, 12000.0, &mut sb);
        let mut buf = vec![0i16; 60_000];
        for (i, &v) in sa.iter().enumerate() {
            buf[4_000 + i] = v;
        }
        for (i, &v) in sb.iter().enumerate() {
            buf[30_000 + i] = v;
        }
        let mut d = Decoder::new();
        let mut out = [Decode::default(); MAX_DECODES];
        let n = d.decode(&buf, &mut out);
        let texts: Vec<&str> = (0..n).map(|i| out[i].text()).collect();
        assert!(texts.contains(&"CQ K1ABC FN42"), "got {texts:?}");
        assert!(texts.contains(&"K1ABC W9XYZ -11"), "got {texts:?}");
    }

    #[test]
    fn silence_decodes_nothing() {
        let buf = vec![0i16; 24_000];
        let mut d = Decoder::new();
        let mut out = [Decode::default(); MAX_DECODES];
        assert_eq!(d.decode(&buf, &mut out), 0);
    }
}
