//! Test-only MSK144 pings and noise, written from the signal's description
//! apart from the crate's own waveform (a fault shared by both would hide:
//! that happened with the order of the bits in time). The 38 parity bits are
//! not known, so they are arbitrary here: the receiver ignores them.
#![allow(dead_code)]

use msk144::rx::{Decode, Decoder, MAX_DECODES};
use msk144::{crc, frame_bits, CODE_BITS, INFO_BITS, MSG_BITS};

const FS: f64 = 12_000.0;

pub struct Rng(pub u64);
impl Rng {
    fn uniform(&mut self) -> f64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        ((self.0 >> 32) as f64 + 0.5) / 4294967296.0
    }
    pub fn gauss(&mut self) -> f64 {
        let (u, v) = (self.uniform(), self.uniform());
        (-2.0 * u.ln()).sqrt() * (2.0 * std::f64::consts::PI * v).cos()
    }
}

/// A frame's 144 bits for `text`.
pub fn frame(text: &str) -> [u8; 144] {
    let p = ft8::message::pack(text).expect("packs");
    let msg: [u8; MSG_BITS] = core::array::from_fn(|i| p[i / 8] >> (7 - i % 8) & 1);
    let info = crc::append(&msg);
    let code: [u8; CODE_BITS] = core::array::from_fn(|i| {
        if i < INFO_BITS {
            info[i]
        } else {
            (i * i / 3 % 2) as u8
        }
    });
    frame_bits(&code)
}

/// `n` frames of `frame` with peak 1.0: every bit a 1 ms half sine, starting
/// 0.5 ms after the last bit's, odd bits on I and even ones on Q.
pub fn ping(frame: &[u8; 144], n: usize, carrier: f64, phase: f64) -> Vec<f64> {
    let bits = n * 144;
    (0..bits * 6 + 6)
        .map(|k| {
            let t = k as f64 / FS;
            let mut iq = [0.0f64; 2]; // Q, I
            for b in (k / 6).saturating_sub(1)..=(k / 6).min(bits - 1) {
                let into = t - b as f64 * 0.0005;
                if (0.0..0.001).contains(&into) {
                    let a = 2.0 * frame[b % 144] as f64 - 1.0;
                    iq[b % 2] += a * (std::f64::consts::PI * into / 0.001).sin();
                }
            }
            let w = 2.0 * std::f64::consts::PI * carrier * t + phase;
            iq[1] * w.cos() - iq[0] * w.sin()
        })
        .collect()
}

/// A peak amplitude for `snr_db` in 2500 Hz against noise of standard
/// deviation `sigma` a sample (spread over 6000 Hz).
pub fn amp(sigma: f64, snr_db: f64) -> f64 {
    (2.0 * sigma * sigma * 2500.0 / 6000.0 * 10f64.powf(snr_db / 10.0)).sqrt()
}

/// A slot of `len` samples: white noise of `sigma`, and pings (sample, audio
/// with peak 1.0, amplitude).
pub fn slot(len: usize, sigma: f64, seed: u64, pings: &[(usize, Vec<f64>, f64)]) -> Vec<i16> {
    let mut x = vec![0.0f64; len];
    for (at, p, a) in pings {
        for (o, v) in x[*at..].iter_mut().zip(p) {
            *o += a * v;
        }
    }
    let mut rng = Rng(seed);
    x.iter()
        .map(|v| {
            let n = if sigma > 0.0 {
                sigma * rng.gauss()
            } else {
                0.0
            };
            (v + n).round().clamp(-32768.0, 32767.0) as i16
        })
        .collect()
}

pub fn decode(x: &[i16]) -> Vec<Decode> {
    let mut out = [Decode::default(); MAX_DECODES];
    let n = Decoder::new().decode(x, &mut out);
    out[..n].to_vec()
}

pub fn texts(x: &[i16]) -> Vec<String> {
    decode(x).iter().map(|d| d.text().to_string()).collect()
}
