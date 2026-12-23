//! Test-only signal maker: AX.25 frames to 1200 bit/s BPSK audio, with a
//! carrier offset that may drift (Doppler), a symbol clock error and
//! white noise at a chosen Eb/N0. Written for the tests from the
//! description of the format, separately from the receiver.
#![allow(dead_code)]

use aprs::ax25::{encode_ui, Addr};
use aprs::crc::crc16_x25;
use bpsk1200::scramble::{NrziEncoder, Scrambler};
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
pub struct Sig {
    pub rate: u32,
    pub centre: f64,
    /// Offset from the centre at the start, Hz.
    pub offset: f64,
    /// Offset change, Hz a second.
    pub drift: f64,
    /// S-shaped pass: offset = offset + pass_hz * tanh((t - t_mid) / pass_tau).
    pub pass_hz: f64,
    pub pass_tau: f64,
    /// Symbol clock error, parts per million.
    pub ppm: f64,
    pub scrambled: bool,
    pub invert: bool,
    /// Eb/N0 in dB; None for no noise.
    pub ebn0: Option<f64>,
    pub amp: f64,
    pub seed: u64,
    pub start_phase: f64,
    /// Silence before the signal, seconds.
    pub lead: f64,
}

impl Sig {
    pub fn new(rate: u32) -> Self {
        Sig {
            rate,
            centre: 1500.0,
            offset: 0.0,
            drift: 0.0,
            pass_hz: 0.0,
            pass_tau: 1.0,
            ppm: 0.0,
            scrambled: true,
            invert: false,
            ebn0: None,
            amp: 0.3,
            seed: 1,
            start_phase: 0.7,
            lead: 0.05,
        }
    }

    /// Audio for these bits (levels made by NRZI then the scrambler).
    pub fn audio(&self, bits: &[u8]) -> Vec<i16> {
        let mut nrzi = NrziEncoder::new();
        let mut scr = Scrambler::new();
        let mut levels: Vec<f64> = bits
            .iter()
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
            .collect();
        // A few idle symbols after.
        levels.extend([1.0; 16]);
        let fs = self.rate as f64;
        let baud = 1200.0 * (1.0 + self.ppm * 1e-6);
        let nsig = (levels.len() as f64 / baud * fs) as usize;
        let lead = (self.lead * fs) as usize;
        let total = lead + nsig + lead;
        let t_mid = nsig as f64 / fs / 2.0;
        let mut rng = Rng::new(self.seed);
        let sigma = match self.ebn0 {
            Some(db) => {
                // Eb/N0 = (A^2/2)/baud / (2 sigma^2 / fs).
                let ebn0 = 10f64.powf(db / 10.0);
                (self.amp * self.amp * fs / (4.0 * 1200.0 * ebn0)).sqrt()
            }
            None => 0.0,
        };
        let mut ph = self.start_phase;
        let mut out = Vec::with_capacity(total);
        for n in 0..total {
            let mut x = 0.0;
            if n >= lead && n < lead + nsig {
                let t = (n - lead) as f64 / fs;
                let f = self.centre
                    + self.offset
                    + self.drift * t
                    + self.pass_hz * ((t - t_mid) / self.pass_tau).tanh();
                ph += 2.0 * PI * f / fs;
                let k = (t * baud) as usize;
                let s = levels.get(k).copied().unwrap_or(1.0);
                x = self.amp * s * ph.cos();
            }
            x += sigma * rng.gauss();
            out.push((x * 32767.0).round().clamp(-32768.0, 32767.0) as i16);
        }
        out
    }
}

/// Run audio through a receiver in blocks and return the frames read.
pub fn decode(rx: &mut bpsk1200::rx::Receiver, audio: &[i16]) -> Vec<Vec<u8>> {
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
