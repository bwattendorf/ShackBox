//! Test-only dPMR transmitter, written from TS 102 658 (frame layouts,
//! syncs, preamble) and TS 102 490 (4FSK mapping, root raised cosine
//! alpha 0.2). It uses the crate's field coders (CRC/Hamming/interleave/
//! scramble) but builds the frames, the symbol mapping and the modulation
//! itself. Output: discriminator samples at 24 kHz, 5 units a Hz.
#![allow(dead_code, clippy::unwrap_used, clippy::indexing_slicing)]

use dpmr::coding::{cch_encode, end_encode, mi_encode};
use dpmr::{Cch, End, Header, CHANNEL_CODES, FS1, FS2, FS3, FS4};

pub struct Lcg(pub u64);
impl Lcg {
    pub fn next(&mut self) -> u32 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (self.0 >> 33) as u32
    }
    pub fn uniform(&mut self) -> f64 {
        (f64::from(self.next()) + 0.5) / 4294967296.0 * 2.0
    }
    pub fn gauss(&mut self) -> f64 {
        let u1 = (f64::from(self.next()) + 0.5) / 2147483648.0;
        let u2 = (f64::from(self.next()) + 0.5) / 2147483648.0;
        (-2.0 * u1.ln()).sqrt() * (2.0 * std::f64::consts::PI * u2).cos()
    }
}

fn push_val(bits: &mut Vec<u8>, v: u64, n: u32) {
    for i in (0..n).rev() {
        bits.push(((v >> i) & 1) as u8);
    }
}

/// One payload superframe's content.
#[derive(Clone)]
pub struct Super {
    pub cch: [Cch; 4],
    pub tch: [[u8; 9]; 16],
}

pub fn superframe(called: u32, calling: u32, mode: u8, sld: u32, r: &mut Lcg) -> Super {
    let ids = [
        (called >> 12) & 0xFFF,
        called & 0xFFF,
        (calling >> 12) & 0xFFF,
        calling & 0xFFF,
    ];
    let mut cch = [Cch::default(); 4];
    for (i, c) in cch.iter_mut().enumerate() {
        *c = Cch {
            frame: i as u8,
            id12: ids[i] as u16,
            mode,
            version: 0,
            format: 1,
            emergency: false,
            sld,
        };
    }
    let mut tch = [[0u8; 9]; 16];
    for b in tch.iter_mut().flatten() {
        *b = r.next() as u8;
    }
    Super { cch, tch }
}

pub fn header_bits(bits: &mut Vec<u8>, h: &Header, cc: u8, packet: bool) {
    for _ in 0..9 {
        push_val(bits, 0x5F, 8);
    }
    push_val(bits, if packet { FS4 } else { FS1 }, 48);
    let mi = mi_encode(&h.to_bits());
    bits.extend_from_slice(&mi);
    push_val(bits, u64::from(CHANNEL_CODES[cc as usize]), 24);
    bits.extend_from_slice(&mi);
}

pub fn superframe_bits(bits: &mut Vec<u8>, s: &Super, cc: u8) {
    for f in 0..4 {
        if f % 2 == 0 {
            push_val(bits, u64::from(FS2), 24);
        } else {
            push_val(bits, u64::from(CHANNEL_CODES[cc as usize]), 24);
        }
        bits.extend_from_slice(&cch_encode(&s.cch[f].to_bits()));
        for t in 0..4 {
            for &byte in &s.tch[f * 4 + t] {
                push_val(bits, u64::from(byte), 8);
            }
        }
    }
}

pub fn end_bits(bits: &mut Vec<u8>, e: &End) {
    push_val(bits, u64::from(FS3), 24);
    bits.extend_from_slice(&end_encode(&e.to_bits()));
}

/// A whole voice call: header, superframes, end.
pub fn call(h: &Header, cc: u8, sfs: &[Super], e: &End) -> Vec<u8> {
    let mut b = Vec::new();
    header_bits(&mut b, h, cc, false);
    for s in sfs {
        superframe_bits(&mut b, s, cc);
    }
    end_bits(&mut b, e);
    b
}

/// Symbol level for a dibit (TS 102 490 table 12.1), typed here again.
fn level(b1: u8, b0: u8) -> f64 {
    match (b1, b0) {
        (0, 1) => 3.0,
        (0, 0) => 1.0,
        (1, 0) => -1.0,
        _ => -3.0,
    }
}

fn rrc(t: f64, a: f64) -> f64 {
    use std::f64::consts::PI;
    if t.abs() < 1e-9 {
        return 1.0 - a + 4.0 * a / PI;
    }
    if ((4.0 * a * t).abs() - 1.0).abs() < 1e-9 {
        return a / 2f64.sqrt()
            * ((1.0 + 2.0 / PI) * (PI / (4.0 * a)).sin()
                + (1.0 - 2.0 / PI) * (PI / (4.0 * a)).cos());
    }
    ((PI * t * (1.0 - a)).sin() + 4.0 * a * t * (PI * t * (1.0 + a)).cos())
        / (PI * t * (1.0 - (4.0 * a * t).powi(2)))
}

pub struct Channel {
    /// Carrier offset (Hz, added to the discriminator).
    pub offset_hz: f64,
    /// Discriminator gain error (1.0 = exact).
    pub gain: f64,
    /// Transmitter clock error (1e-6 = 1 ppm fast).
    pub clock: f64,
    /// White noise on the discriminator, RMS Hz per sample.
    pub noise_hz: f64,
    /// Silence (noise only) before and after, in samples.
    pub lead: usize,
    pub tail: usize,
    pub seed: u64,
}

impl Default for Channel {
    fn default() -> Self {
        Channel {
            offset_hz: 0.0,
            gain: 1.0,
            clock: 0.0,
            noise_hz: 0.0,
            lead: 4800,
            tail: 4800,
            seed: 1,
        }
    }
}

/// Bits to discriminator samples (5 units a Hz, 24 kHz).
pub fn modulate(bits: &[u8], ch: &Channel) -> Vec<i16> {
    let sps = 10.0 * (1.0 + ch.clock);
    let nsym = bits.len() / 2;
    let syms: Vec<f64> = (0..nsym)
        .map(|k| level(bits[2 * k], bits[2 * k + 1]))
        .collect();
    // Frequency (Hz) at sample n = sum_k 350*s_k * p(n - k*sps), where p is
    // the root raised cosine scaled so a lone symbol held for ever gives
    // its level (unit DC gain per symbol period).
    let span = 6.0;
    let norm: f64 = (-60..=60)
        .map(|i| rrc(f64::from(i) / 10.0, 0.2))
        .sum::<f64>()
        / 10.0;
    let total = (nsym as f64 * sps) as usize + 200;
    let mut f = vec![0.0f64; total];
    for (k, &s) in syms.iter().enumerate() {
        let c = 100.0 + k as f64 * sps;
        let lo = (c - span * 10.0).max(0.0) as usize;
        let hi = ((c + span * 10.0) as usize).min(total - 1);
        for (n, fv) in f.iter_mut().enumerate().take(hi + 1).skip(lo) {
            *fv += 350.0 * s * rrc((n as f64 - c) / sps, 0.2) / norm;
        }
    }
    let mut r = Lcg(ch.seed);
    let mut out = Vec::with_capacity(ch.lead + total + ch.tail);
    let mut put = |hz: f64, r: &mut Lcg| {
        let v = (hz * ch.gain + ch.offset_hz + ch.noise_hz * r.gauss()) * 5.0;
        out.push(v.round().clamp(-32768.0, 32767.0) as i16);
    };
    for _ in 0..ch.lead {
        put(0.0, &mut r);
    }
    for &v in &f {
        put(v, &mut r);
    }
    for _ in 0..ch.tail {
        put(0.0, &mut r);
    }
    out
}
