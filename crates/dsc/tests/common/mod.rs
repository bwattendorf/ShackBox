//! Test-only DSC transmitter, written from the same standard as the
//! receiver (ITU-R M.493-8 Annex 1): the 10-unit characters, the DX/RX
//! time-diversity interleave with its phasing, a dot pattern for element
//! sync, and phase-continuous FSK with B the higher tone. Nothing here is
//! used by the receiver.
#![allow(dead_code)]

use dsc::code::encode;
use dsc::demod::Channel;
use dsc::message::{ecc, EOS_OTHER, PHASE_DX, PHASE_RX};

/// Build the content character sequence (format specifier twice, body,
/// end-of-sequence, error-check character) for a call.
pub fn content(fs: u8, body: &[u8], eos: u8) -> Vec<u8> {
    let mut info = vec![fs, fs];
    info.extend_from_slice(body);
    info.push(eos);
    let e = ecc(&info);
    let mut c = info;
    c.push(e);
    c
}

/// A routine individual call to 316 123 456 0 from 338 654 321 0, J3E
/// telephony, no reason, no frequency.
pub fn individual_routine() -> Vec<u8> {
    use dsc::message::{CAT_ROUTINE, FMT_INDIVIDUAL, NO_INFORMATION};
    let body = [
        31,
        61,
        23,
        45,
        60,
        CAT_ROUTINE,
        33,
        86,
        54,
        32,
        10,
        109,
        100,
        NO_INFORMATION,
        NO_INFORMATION,
    ];
    content(FMT_INDIVIDUAL, &body, EOS_OTHER)
}

/// A distress call from 338 654 321 0: sinking, NW 41 12 / 070 31, 1345
/// UTC, telephony to follow.
pub fn distress() -> Vec<u8> {
    use dsc::message::FMT_DISTRESS;
    let body = [33, 86, 54, 32, 10, 105, 14, 11, 20, 70, 31, 13, 45, 100];
    content(FMT_DISTRESS, &body, EOS_OTHER)
}

/// The interleaved transmitted character values (DX then RX), from a
/// content sequence. DX: six 125 phasing, the content, two EOS pads. RX:
/// the 111..104 phasing count-down, the content.
pub fn interleaved(content: &[u8]) -> Vec<u8> {
    let mut dx = vec![PHASE_DX; 6];
    dx.extend_from_slice(content);
    dx.push(EOS_OTHER);
    dx.push(EOS_OTHER);
    let mut rx: Vec<u8> = PHASE_RX.to_vec();
    rx.extend_from_slice(content);
    assert_eq!(dx.len(), rx.len());
    let mut out = Vec::new();
    for i in 0..dx.len() {
        out.push(dx[i]);
        out.push(rx[i]);
    }
    out
}

/// Binary elements (0 = B, 1 = Y), first element first: `dots` alternating
/// dot elements for sync, then the phasing-and-data characters.
pub fn elements(content: &[u8], dots: usize) -> Vec<u8> {
    let mut v = Vec::new();
    for i in 0..dots {
        v.push((i % 2) as u8); // B Y B Y ...
    }
    for &sym in &interleaved(content) {
        v.extend_from_slice(&encode(sym));
    }
    v
}

pub struct Fsk {
    pub ch: Channel,
    pub rate: u32,
    pub center: f64,
    /// Added to both tones (receiver mistuned).
    pub offset: f64,
    /// Element length times this (1.001: sender's clock 0.1 % slow).
    pub clock: f64,
    /// Tones swapped (B low) — a reversed signal.
    pub reverse: bool,
    pub amp: f64,
}

impl Fsk {
    pub fn mf(rate: u32) -> Fsk {
        Fsk {
            ch: Channel::Mf,
            rate,
            center: 1700.0,
            offset: 0.0,
            clock: 1.0,
            reverse: false,
            amp: 8000.0,
        }
    }

    pub fn vhf(rate: u32) -> Fsk {
        Fsk {
            ch: Channel::Vhf,
            rate,
            center: 1700.0,
            offset: 0.0,
            clock: 1.0,
            reverse: false,
            amp: 8000.0,
        }
    }

    fn baud(&self) -> f64 {
        self.ch.baud() as f64
    }

    fn shift(&self) -> f64 {
        self.ch.shift_hz() as f64
    }

    /// Phase-continuous FSK; `lead` seconds of silence before and after.
    /// Element value 0 (B) is the higher tone, 1 (Y) the lower.
    pub fn audio(&self, bits: &[u8], lead: f64) -> Vec<f64> {
        let mut a = vec![0.0; (lead * self.rate as f64) as usize];
        let per = self.rate as f64 / self.baud() * self.clock;
        let half = self.shift() / 2.0;
        let mut ph = 0.0f64;
        let mut t = 0.0f64;
        for (i, &bit) in bits.iter().enumerate() {
            let high = (bit == 0) != self.reverse; // B (0) is the higher tone
            let f = self.center + self.offset + if high { half } else { -half };
            let end = per * (i + 1) as f64;
            while t < end {
                ph += 2.0 * core::f64::consts::PI * f / self.rate as f64;
                a.push(self.amp * ph.sin());
                t += 1.0;
            }
        }
        a.extend(vec![0.0; (lead * self.rate as f64) as usize]);
        a
    }
}

/// Small repeatable random numbers (xorshift).
pub struct Rng(u64);

impl Rng {
    pub fn new(seed: u64) -> Rng {
        Rng(seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1)
    }

    pub fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }

    pub fn uniform(&mut self) -> f64 {
        (self.next() >> 11) as f64 / (1u64 << 53) as f64
    }

    pub fn gauss(&mut self) -> f64 {
        let u = self.uniform().max(1e-300);
        let v = self.uniform();
        (-2.0 * u.ln()).sqrt() * (2.0 * core::f64::consts::PI * v).cos()
    }
}

/// White Gaussian noise for `snr_db` in `bw` Hz (signal power a sine of
/// amplitude `amp`).
pub fn add_noise(a: &mut [f64], amp: f64, snr_db: f64, bw: f64, rate: u32, seed: u64) {
    let ps = amp * amp / 2.0;
    let var = ps / 10f64.powf(snr_db / 10.0) / (bw / (rate as f64 / 2.0));
    let sd = var.sqrt();
    let mut r = Rng::new(seed);
    for v in a.iter_mut() {
        *v += sd * r.gauss();
    }
}

pub fn to_i16(a: &[f64]) -> Vec<i16> {
    a.iter()
        .map(|&v| v.round().clamp(-32768.0, 32767.0) as i16)
        .collect()
}
