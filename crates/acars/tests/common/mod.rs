//! Test-only ACARS transmitter (MSK audio, optionally through an AM
//! carrier and envelope detector), noise, a WAV reader, and an owned copy
//! of a message. Written for these tests from the same public
//! descriptions as the receiver (see the crate docs).
#![allow(dead_code)]

use acars::block::{with_parity, DEL, ETX, SOH, STX, SYN};
use acars::crc;
use acars::message::{Message, Position};
use std::f64::consts::PI;

pub const RATE: f64 = 12_000.0;

/// One block, from Mode on, as plain characters (no parity).
#[derive(Clone, Debug)]
pub struct Blk {
    pub mode: u8,
    pub address: [u8; 7],
    pub ack: u8,
    pub label: [u8; 2],
    pub block_id: u8,
    pub text: Vec<u8>,
    /// ETX (last block) or ETB.
    pub suffix: u8,
    /// Replace the BCS (to send a wrong one).
    pub bcs: Option<u16>,
    /// Flip the parity bit of the character at this index (from Mode).
    pub bad_parity_at: Option<usize>,
}

impl Blk {
    pub fn new(address: &[u8; 7], label: &[u8; 2], block_id: u8, text: &[u8]) -> Blk {
        Blk {
            mode: b'2',
            address: *address,
            ack: 0x15,
            label: *label,
            block_id,
            text: text.to_vec(),
            suffix: ETX,
            bcs: None,
            bad_parity_at: None,
        }
    }

    /// The characters as sent from `+` to DEL (parity, BCS).
    pub fn chars(&self) -> Vec<u8> {
        let mut body = vec![self.mode];
        body.extend(self.address);
        body.push(self.ack);
        body.extend(self.label);
        body.push(self.block_id);
        if !self.text.is_empty() {
            body.push(STX);
            body.extend(&self.text);
        }
        body.push(self.suffix);
        let mut raw: Vec<u8> = body.iter().map(|&c| with_parity(c)).collect();
        let good = crc::bcs(&raw);
        if let Some(i) = self.bad_parity_at {
            // The BCS is computed over what is sent, so only the parity
            // check sees this.
            raw[i] ^= 0x80;
        }
        let bcs = self.bcs.unwrap_or_else(|| {
            if self.bad_parity_at.is_some() {
                crc::bcs(&raw)
            } else {
                good
            }
        });
        let mut out: Vec<u8> = [b'+', b'*', SYN, SYN, SOH]
            .iter()
            .map(|&c| with_parity(c))
            .collect();
        out.extend(raw);
        out.extend(bcs.to_le_bytes());
        out.push(with_parity(DEL));
        out
    }

    /// Data bits on the air: 16 pre-key characters of ones, the block LSB
    /// first, then a few ones.
    pub fn bits(&self) -> Vec<bool> {
        let mut b = vec![true; 16 * 8];
        b.extend(
            self.chars()
                .iter()
                .flat_map(|&c| (0..8).map(move |k| c >> k & 1 == 1)),
        );
        b.extend([true; 8]);
        b
    }
}

/// The transmitter's settings.
#[derive(Clone, Copy, Debug)]
pub struct Tx {
    /// Added to both tones, Hz.
    pub tone_offset: f64,
    /// Bit clock error, parts (0.005 = 0.5 % fast).
    pub clock: f64,
    /// Peak level.
    pub amp: f64,
    /// Starting phase, radians.
    pub phase: f64,
}

impl Default for Tx {
    fn default() -> Self {
        Tx {
            tone_offset: 0.0,
            clock: 0.0,
            amp: 8000.0,
            phase: 0.3,
        }
    }
}

impl Tx {
    /// MSK audio for the data bits (NRZI: the same bit as before is
    /// 2400 Hz, a change is 1200 Hz; the line starts at 1).
    pub fn msk(&self, bits: &[bool]) -> Vec<f64> {
        let baud = 2400.0 * (1.0 + self.clock);
        let mut tones = Vec::with_capacity(bits.len());
        let mut last = true;
        for &b in bits {
            tones.push(if b == last { 2400.0 } else { 1200.0 });
            last = b;
        }
        let n = (bits.len() as f64 * RATE / baud).ceil() as usize;
        let mut ph = self.phase;
        let mut out = Vec::with_capacity(n);
        for k in 0..n {
            let i = ((k as f64 + 0.5) * baud / RATE) as usize;
            let f = tones[i.min(tones.len() - 1)] + self.tone_offset;
            out.push(self.amp * ph.sin());
            ph += 2.0 * PI * f / RATE;
        }
        out
    }
}

/// Deterministic noise (xorshift64* and Box-Muller).
pub struct Noise(u64);

impl Noise {
    pub fn new(seed: u64) -> Noise {
        Noise(seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1)
    }

    pub fn u64(&mut self) -> u64 {
        self.0 ^= self.0 >> 12;
        self.0 ^= self.0 << 25;
        self.0 ^= self.0 >> 27;
        self.0.wrapping_mul(0x2545_F491_4F6C_DD1D)
    }

    pub fn uniform(&mut self) -> f64 {
        ((self.u64() >> 11) as f64 + 0.5) / (1u64 << 53) as f64
    }

    pub fn gauss(&mut self) -> f64 {
        let (a, b) = (self.uniform(), self.uniform());
        (-2.0 * a.ln()).sqrt() * (2.0 * PI * b).cos()
    }
}

/// Add white noise for an SNR in a 3 kHz bandwidth (signal: a sine of
/// peak `amp`; the noise spreads over 0..6 kHz).
pub fn add_noise(x: &mut [f64], amp: f64, snr_db: f64, n: &mut Noise) {
    let sigma = amp / 10f64.powf(snr_db / 20.0);
    for v in x.iter_mut() {
        *v += sigma * n.gauss();
    }
}

/// Through an AM transmitter and an envelope detector: carrier 1,
/// modulation depth `depth` at the audio's peak `amp`, complex RF noise
/// of standard deviation `rf_noise` per component; the detector output is
/// scaled back to about `amp` and its DC kept (the receiver must cope).
pub fn through_am(x: &[f64], amp: f64, depth: f64, rf_noise: f64, n: &mut Noise) -> Vec<f64> {
    x.iter()
        .map(|&a| {
            let e = 1.0 + depth * a / amp;
            let (i, q) = (e + rf_noise * n.gauss(), rf_noise * n.gauss());
            (i * i + q * q).sqrt() * amp / depth
        })
        .collect()
}

pub fn to_i16(x: &[f64]) -> Vec<i16> {
    x.iter()
        .map(|&v| v.round().clamp(-32768.0, 32767.0) as i16)
        .collect()
}

pub fn silence(n: usize) -> Vec<f64> {
    vec![0.0; n]
}

/// A message, copied out of the callback.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Owned {
    pub mode: u8,
    pub address: [u8; 7],
    pub registration: Vec<u8>,
    pub ack: u8,
    pub label: [u8; 2],
    pub block_id: u8,
    pub text: Vec<u8>,
    pub blocks: u8,
    pub parity_errors: u16,
    pub bcs_ok: bool,
    pub complete: bool,
    pub msg_no: Option<Vec<u8>>,
    pub flight: Option<Vec<u8>>,
    pub position: Option<Position>,
}

impl From<&Message<'_>> for Owned {
    fn from(m: &Message) -> Owned {
        Owned {
            mode: m.mode,
            address: m.address,
            registration: m.registration().to_vec(),
            ack: m.ack,
            label: m.label,
            block_id: m.block_id,
            text: m.text.to_vec(),
            blocks: m.blocks,
            parity_errors: m.parity_errors,
            bcs_ok: m.bcs_ok,
            complete: m.complete,
            msg_no: m.msg_no().map(|v| v.to_vec()),
            flight: m.flight().map(|v| v.to_vec()),
            position: m.position(),
        }
    }
}

/// Run audio through a fresh receiver in 160-sample pieces.
pub fn decode(audio: &[i16]) -> (Vec<Owned>, acars::rx::Stats) {
    let mut rx = acars::rx::Receiver::new();
    let mut got = Vec::new();
    for c in audio.chunks(160) {
        rx.push(c, &mut |m| got.push(Owned::from(m)));
    }
    rx.flush(&mut |m| got.push(Owned::from(m)));
    (got, rx.stats())
}

/// The samples of a 12 kHz mono 16-bit PCM WAV.
pub fn wav_12k_mono(b: &[u8]) -> Vec<i16> {
    assert!(&b[..4] == b"RIFF" && &b[8..12] == b"WAVE", "not a WAV");
    let mut at = 12;
    let mut fmt_ok = false;
    while at + 8 <= b.len() {
        let id = &b[at..at + 4];
        let len = u32::from_le_bytes(b[at + 4..at + 8].try_into().unwrap()) as usize;
        let body = &b[at + 8..(at + 8 + len).min(b.len())];
        if id == b"fmt " {
            let ch = u16::from_le_bytes([body[2], body[3]]);
            let rate = u32::from_le_bytes(body[4..8].try_into().unwrap());
            let bits = u16::from_le_bytes([body[14], body[15]]);
            assert_eq!((ch, rate, bits), (1, 12_000, 16), "need 12 kHz mono 16-bit");
            fmt_ok = true;
        } else if id == b"data" {
            assert!(fmt_ok);
            return body
                .chunks_exact(2)
                .map(|p| i16::from_le_bytes([p[0], p[1]]))
                .collect();
        }
        at += 8 + len + (len & 1);
    }
    panic!("no data chunk");
}
