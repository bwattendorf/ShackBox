//! Test-only signal maker: AX.25 frames to G3RUH 9600 baud direct-FM
//! discriminator samples (NRZI, scrambler, low-pass shaped, deviation,
//! a DC offset for a frequency error, a bit clock error, white noise).
//! Written for the tests from the description of the format, separately
//! from the receiver. Real FM noise is not white (it rises with
//! frequency and clicks near threshold), so the noise figures here are
//! for comparing versions, not a prediction of on-air performance.
#![allow(dead_code)]

use aprs::ax25::{encode_ui, Addr};
use aprs::crc::crc16_x25;
use g3ruh::scramble::{NrziEncoder, Scrambler};
use std::f64::consts::PI;

pub struct Rng(u64);
impl Rng {
    pub fn new(seed: u64) -> Self {
        Rng(seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1)
    }
    pub fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    pub fn unit(&mut self) -> f64 {
        (self.next() >> 11) as f64 / (1u64 << 53) as f64
    }
    pub fn gauss(&mut self) -> f64 {
        let u = self.unit().max(1e-12);
        let v = self.unit();
        (-2.0 * u.ln()).sqrt() * (2.0 * PI * v).cos()
    }
}

/// A UI frame from a made-up satellite with `n` bytes of telemetry.
pub fn frame(rng: &mut Rng, n: usize) -> Vec<u8> {
    let dst = Addr::parse("CQ").unwrap();
    let src = Addr::parse("N0CALL-11").unwrap();
    let info: Vec<u8> = (0..n).map(|_| rng.next() as u8).collect();
    let mut out = vec![0u8; 400];
    let len = encode_ui(&dst, &src, &[], &info, &mut out).unwrap();
    out.truncate(len);
    out
}

/// HDLC bits (in sending order): flags, each frame stuffed with its FCS,
/// flags between and after.
pub fn hdlc_bits(frames: &[Vec<u8>], lead_flags: usize) -> Vec<u8> {
    let mut bits = Vec::new();
    let flag = |bits: &mut Vec<u8>| {
        for k in 0..8 {
            bits.push((0x7Eu8 >> k) & 1);
        }
    };
    for _ in 0..lead_flags {
        flag(&mut bits);
    }
    for f in frames {
        let mut b = f.clone();
        let fcs = crc16_x25(f);
        b.extend_from_slice(&fcs.to_le_bytes());
        let mut ones = 0;
        for byte in b {
            for k in 0..8 {
                let bit = (byte >> k) & 1;
                bits.push(bit);
                if bit == 1 {
                    ones += 1;
                    if ones == 5 {
                        bits.push(0);
                        ones = 0;
                    }
                } else {
                    ones = 0;
                }
            }
        }
        for _ in 0..4 {
            flag(&mut bits);
        }
    }
    bits
}

#[derive(Clone, Copy)]
pub struct Fm {
    pub rate: u32,
    pub baud: f64,
    /// Bit clock error, ppm.
    pub ppm: f64,
    /// Peak deviation, Hz.
    pub dev: f64,
    /// Frequency error between the stations, Hz (DC at the discriminator).
    pub dc_hz: f64,
    /// Discriminator units per Hz (Open705: 5).
    pub per_hz: f64,
    /// Transmit low-pass edge as a fraction of the bit rate.
    pub lp: f64,
    pub scrambled: bool,
    pub invert: bool,
    /// Signal to noise ratio at the discriminator in a bandwidth of half
    /// the bit rate, dB; None for no noise.
    pub snr: Option<f64>,
    pub seed: u64,
    /// Silence (noise only) before and after, seconds.
    pub lead: f64,
}

impl Fm {
    pub fn new(rate: u32) -> Self {
        Fm {
            rate,
            baud: 9600.0,
            ppm: 0.0,
            dev: 3000.0,
            dc_hz: 0.0,
            per_hz: 5.0,
            lp: 0.6,
            scrambled: true,
            invert: false,
            snr: None,
            seed: 1,
            lead: 0.01,
        }
    }

    /// Levels (+-1) for these bits.
    pub fn levels(&self, bits: &[u8]) -> Vec<f64> {
        let mut nrzi = NrziEncoder::new();
        let mut scr = Scrambler::new();
        bits.iter()
            .map(|&b| {
                let l = nrzi.push(b);
                let l = if self.scrambled { scr.push(l) } else { l };
                let s = if l == 1 { 1.0 } else { -1.0 };
                if self.invert {
                    -s
                } else {
                    s
                }
            })
            .collect()
    }

    /// Shaped baseband (+-1 nominal) at the sample rate for these levels.
    pub fn shaped(&self, levels: &[f64]) -> Vec<f64> {
        let fs = self.rate as f64;
        let baud = self.baud * (1.0 + self.ppm * 1e-6);
        let n = (levels.len() as f64 / baud * fs) as usize;
        let nrz: Vec<f64> = (0..n)
            .map(|i| levels[((i as f64 / fs) * baud) as usize])
            .collect();
        // Windowed-sinc low-pass, about 8 bits long.
        let fc = self.lp * self.baud / fs;
        let nt = ((8.0 * fs / self.baud) as usize) | 1;
        let mid = (nt - 1) as f64 / 2.0;
        let mut taps: Vec<f64> = (0..nt)
            .map(|k| {
                let x = k as f64 - mid;
                let s = if x == 0.0 {
                    1.0
                } else {
                    (2.0 * PI * fc * x).sin() / (2.0 * PI * fc * x)
                };
                s * 2.0 * fc * (0.54 - 0.46 * (2.0 * PI * k as f64 / (nt - 1) as f64).cos())
            })
            .collect();
        let sum: f64 = taps.iter().sum();
        taps.iter_mut().for_each(|t| *t /= sum);
        (0..n)
            .map(|i| {
                taps.iter()
                    .enumerate()
                    .map(|(k, t)| {
                        let j = i as isize + k as isize - mid as isize;
                        t * if j < 0 {
                            levels[0]
                        } else {
                            nrz.get(j as usize).copied().unwrap_or(1.0)
                        }
                    })
                    .sum()
            })
            .collect()
    }

    /// Discriminator samples for a shaped baseband.
    pub fn disc(&self, shaped: &[f64]) -> Vec<i16> {
        let fs = self.rate as f64;
        let lead = (self.lead * fs) as usize;
        let p: f64 = shaped.iter().map(|v| v * v).sum::<f64>() / shaped.len().max(1) as f64;
        let sigma = match self.snr {
            // Noise in 0..baud/2 is sigma^2 * (baud/2) / (fs/2).
            Some(db) => (self.dev * self.dev * p / 10f64.powf(db / 10.0) * fs / self.baud).sqrt(),
            None => 0.0,
        };
        let mut rng = Rng::new(self.seed);
        let mut out = Vec::new();
        let total = lead + shaped.len() + lead;
        for i in 0..total {
            let s = if i >= lead && i < lead + shaped.len() {
                shaped[i - lead]
            } else {
                0.0
            };
            let f = self.dev * s + self.dc_hz + sigma * rng.gauss();
            out.push((f * self.per_hz).round().clamp(-32768.0, 32767.0) as i16);
        }
        out
    }

    pub fn audio(&self, bits: &[u8]) -> Vec<i16> {
        let mut lv = self.levels(bits);
        lv.extend([1.0; 16]);
        self.disc(&self.shaped(&lv))
    }
}

/// Run samples through a receiver in blocks and return the frames read.
pub fn decode(rx: &mut g3ruh::rx::Receiver, audio: &[i16]) -> Vec<Vec<u8>> {
    let mut got = Vec::new();
    let mut buf = [0u8; 400];
    for chunk in audio.chunks(480) {
        rx.push(chunk);
        while let Some(n) = rx.read_frame(&mut buf) {
            got.push(buf[..n].to_vec());
        }
    }
    got
}
