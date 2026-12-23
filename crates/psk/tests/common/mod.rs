//! Test-only PSK signal maker, written separately from the crate's
//! modulator (straight from the G3PLX / ITU-R M.2034 description), plus
//! noise and a character error rate.
#![allow(dead_code)]

use psk::varicode;
use std::f64::consts::PI;

/// Bits for a whole transmission: preamble zeros, text, tail ones.
pub fn bits(text: &str, pre: usize, tail: usize) -> Vec<bool> {
    let mut b = vec![false; pre];
    for &c in text.as_bytes() {
        let code = varicode::encode(c).unwrap();
        let n = varicode::bits(code);
        for k in (0..n).rev() {
            b.push(code >> k & 1 == 1);
        }
        b.push(false);
        b.push(false);
    }
    b.extend(vec![true; tail]);
    b
}

/// Audio at `rate`, symbol rate `baud * (1 + clock)`, carrier `freq`,
/// peak `amp`, starting with `lead` seconds of silence and ending with
/// `trail`. The amplitude between symbol centres follows the cosine rule.
pub fn synth(
    bits: &[bool],
    baud: f64,
    rate: f64,
    freq: f64,
    amp: f64,
    clock: f64,
    pad: (f64, f64),
) -> Vec<f64> {
    let (lead, trail) = pad;
    // symbol signs
    let mut s = vec![1.0f64];
    for &b in bits {
        let last = *s.last().unwrap();
        s.push(if b { last } else { -last });
    }
    let t_sym = 1.0 / (baud * (1.0 + clock));
    let dur = (s.len() as f64) * t_sym;
    let n0 = (lead * rate) as usize;
    let n = n0 + (dur * rate) as usize + (trail * rate) as usize;
    let mut out = vec![0.0; n];
    for (i, o) in out.iter_mut().enumerate().skip(n0) {
        let t = (i - n0) as f64 / rate;
        // centre of symbol 0 at t_sym/2 after a half-symbol fade in
        let u = t / t_sym - 0.5;
        let a = if u < 0.0 {
            s[0] * (PI / 2.0 * (u + 0.5) * 2.0).sin()
        } else {
            let k = u.floor() as usize;
            let f = u - k as f64;
            if k + 1 >= s.len() {
                // fade out over half a symbol
                if f < 0.5 {
                    s[s.len() - 1] * (PI * f).cos()
                } else {
                    0.0
                }
            } else if s[k] == s[k + 1] {
                s[k]
            } else {
                s[k] * (PI * f).cos()
            }
        };
        *o = amp * a * (2.0 * PI * freq * t).cos();
    }
    out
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

/// Add white noise so that the SNR in 2500 Hz is `snr_db`, given the
/// signal's peak amplitude `amp` (power amp^2/2 at steady carrier).
pub fn add_noise(x: &mut [f64], rate: f64, amp: f64, snr_db: f64, seed: u64) {
    let ps = amp * amp / 2.0;
    let pn_2500 = ps / 10f64.powf(snr_db / 10.0);
    let sigma2 = pn_2500 * (rate / 2.0) / 2500.0;
    let sigma = sigma2.sqrt();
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
pub fn decode(rx: &mut psk::rx::Receiver, a: &[i16]) -> String {
    let mut s = Vec::new();
    let mut buf = [0u8; 64];
    for c in a.chunks(97) {
        rx.push(c);
        loop {
            let n = rx.read(&mut buf);
            if n == 0 {
                break;
            }
            s.extend_from_slice(&buf[..n]);
        }
    }
    String::from_utf8(s).unwrap()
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

pub const TEXT: &str =
    "CQ CQ DE W1BAW W1BAW PSE K. The quick brown fox jumps over the lazy dog 0123456789 / ?! = ";
