//! Test helpers: run the transmitter, resample (clock error), noise at a
//! given SNR in 3000 Hz, run the receiver, character error rate.

use olivia::modulator::Modulator;
use olivia::rx::Receiver;
use olivia::Mode;
use std::f64::consts::PI;

pub const TEXT: &str =
    "CQ CQ DE K1ABC K1ABC PSE K\nThe quick brown fox jumps over the lazy dog 0123456789 / ?! = ";

/// The transmitter's whole output for `text` at `rate`.
pub fn tx(mode: Mode, text: &str, rate: u32, centre: u32, level: i16) -> Vec<f64> {
    let mut t = Modulator::new(mode, rate, centre, level).expect("modulator");
    assert_eq!(t.send(text.as_bytes()), text.len());
    t.start();
    t.finish();
    let mut a = Vec::new();
    let mut b = [0i16; 1000];
    loop {
        let n = t.fill(&mut b);
        a.extend(b[..n].iter().map(|&v| v as f64));
        if n < b.len() {
            break;
        }
    }
    a
}

/// Resample `x` from `rate_in` to 12 kHz as heard by a receiver whose
/// clock differs: the transmitter's time runs `1 + clock` times as fast
/// (so its symbols are shorter for `clock > 0`). Linear interpolation;
/// use a high `rate_in` (48 kHz) to keep it clean.
pub fn to_12k(x: &[f64], rate_in: f64, clock: f64) -> Vec<f64> {
    let step = rate_in / 12_000.0 * (1.0 + clock);
    let mut out = Vec::new();
    let mut p = 0.0;
    while p + 1.0 < x.len() as f64 {
        let i = p as usize;
        let f = p - i as f64;
        out.push(x[i] * (1.0 - f) + x[i + 1] * f);
        p += step;
    }
    out
}

/// `secs` of silence at 12 kHz.
pub fn silence(secs: f64) -> Vec<f64> {
    vec![0.0; (secs * 12_000.0) as usize]
}

/// A small deterministic Gaussian source.
pub struct Noise(u64);
impl Noise {
    pub fn new(seed: u64) -> Self {
        Noise(
            seed.wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407)
                | 1,
        )
    }
    fn u(&mut self) -> f64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        ((self.0 >> 11) as f64 + 0.5) / (1u64 << 53) as f64
    }
    pub fn g(&mut self) -> f64 {
        (-2.0 * self.u().ln()).sqrt() * (2.0 * PI * self.u()).cos()
    }
}

/// Mean power of the non-silent part of `x`.
pub fn power(x: &[f64]) -> f64 {
    let v: Vec<f64> = x.iter().copied().filter(|v| *v != 0.0).collect();
    v.iter().map(|a| a * a).sum::<f64>() / v.len().max(1) as f64
}

/// Add white noise so that the SNR in 3000 Hz is `snr_db` for a signal of
/// power `ps` at 12 kHz.
pub fn add_noise(x: &mut [f64], ps: f64, snr_db: f64, seed: u64) {
    let pn_3000 = ps / 10f64.powf(snr_db / 10.0);
    let sigma = (pn_3000 * 6000.0 / 3000.0).sqrt();
    let mut n = Noise::new(seed);
    for v in x.iter_mut() {
        *v += sigma * n.g();
    }
}

pub fn to_i16(x: &[f64]) -> Vec<i16> {
    x.iter()
        .map(|&v| v.round().clamp(-32768.0, 32767.0) as i16)
        .collect()
}

/// Run a receiver over audio in blocks; all text out.
pub fn decode(rx: &mut Receiver, a: &[i16]) -> String {
    let mut s = Vec::new();
    let mut buf = [0u8; 64];
    for c in a.chunks(331) {
        rx.push(c);
        loop {
            let n = rx.read(&mut buf);
            if n == 0 {
                break;
            }
            s.extend_from_slice(&buf[..n]);
        }
    }
    String::from_utf8(s).expect("ascii")
}

/// A fresh receiver on the heap.
pub fn receiver(mode: Mode, centre: u32) -> Box<Receiver> {
    let mut r = Box::new(Receiver::new());
    assert!(r.configure(mode, centre), "{mode:?} at {centre}");
    r
}

/// Lead silence, the signal, then a block and a half of silence (so a
/// block found by the search is printed).
pub fn framed(sig: &[f64], mode: Mode) -> Vec<f64> {
    let block_s = 64.0 / mode.baud() as f64;
    let mut a = silence(1.0);
    a.extend_from_slice(sig);
    a.extend(silence(1.5 * block_s + 1.0));
    a
}

/// Edit distance.
pub fn lev(a: &str, b: &str) -> usize {
    let a = a.as_bytes();
    let b = b.as_bytes();
    let mut prev: Vec<usize> = (0..=b.len()).collect();
    for i in 1..=a.len() {
        let mut cur = vec![i; b.len() + 1];
        for j in 1..=b.len() {
            let c = if a[i - 1] == b[j - 1] { 0 } else { 1 };
            cur[j] = (prev[j] + 1).min(cur[j - 1] + 1).min(prev[j - 1] + c);
        }
        prev = cur;
    }
    prev[b.len()]
}

/// Character error rate of `got` against `sent`, by edit distance.
pub fn cer(sent: &str, got: &str) -> f64 {
    lev(sent, got) as f64 / sent.len() as f64
}
