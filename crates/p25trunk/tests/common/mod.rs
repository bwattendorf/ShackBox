//! Test-only P25 Phase 1 encoder, written separately from the decoder
//! (its own tables and the BCH generator as the published octal number),
//! and a synthetic FM channel. Made-up values only. Nothing here keys a
//! radio: it makes discriminator samples for the receiver under test.
#![allow(dead_code, clippy::all)]

use std::f64::consts::PI;

pub struct Rng(pub u64);
impl Rng {
    pub fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    pub fn below(&mut self, n: u64) -> u64 {
        self.next() % n
    }
    pub fn unit(&mut self) -> f64 {
        (self.next() >> 11) as f64 / (1u64 << 53) as f64
    }
    pub fn gauss(&mut self) -> f64 {
        let u1 = self.unit().max(1e-300);
        let u2 = self.unit();
        (-2.0 * u1.ln()).sqrt() * (2.0 * PI * u2).cos()
    }
}

const GEN_OCTAL: u64 = 0o6331141367235453;

/// NID: 64 bits (63-bit BCH codeword + even parity), first bit = MSB.
pub fn nid(nac: u16, duid: u8) -> u64 {
    let info = ((nac as u64 & 0xFFF) << 4) | (duid as u64 & 0xF);
    let mut rem = info << 47;
    for k in (47..63).rev() {
        if rem >> k & 1 == 1 {
            rem ^= GEN_OCTAL << (k - 47);
        }
    }
    let cw = (info << 47) | rem;
    let par = (cw.count_ones() & 1) as u64;
    (cw << 1) | par
}

pub fn crc16(d: &[u8]) -> u16 {
    // bit by bit, x^16+x^12+x^5+1, start 0, complemented
    let mut r: u32 = 0;
    for &byte in d {
        for i in (0..8).rev() {
            let bit = (byte >> i) as u32 & 1;
            let top = (r >> 15) & 1;
            r = (r << 1) & 0xFFFF;
            if top ^ bit == 1 {
                r ^= 0x1021;
            }
        }
    }
    (r as u16) ^ 0xFFFF
}

/// 10 bytes (opcode byte, MFID, 8 argument bytes) -> 12 with the CRC.
pub fn tsbk_bytes(head: [u8; 10]) -> [u8; 12] {
    let c = crc16(&head);
    let mut b = [0u8; 12];
    b[..10].copy_from_slice(&head);
    b[10] = (c >> 8) as u8;
    b[11] = c as u8;
    b
}

// trellis: constellation point for [state][input], and each point as 4 bits
const T: [[usize; 4]; 4] = [[0, 15, 12, 3], [4, 11, 8, 7], [13, 2, 1, 14], [9, 6, 5, 10]];
const P: [u8; 16] = [
    0b0010, 0b1010, 0b0111, 0b1111, 0b1110, 0b0110, 0b1011, 0b0011, 0b1101, 0b0101, 0b1000, 0b0000,
    0b0001, 0b1001, 0b0100, 0b1100,
];

/// 12 bytes -> 98 transmitted dibits.
pub fn tsbk_dibits(b: &[u8; 12]) -> Vec<u8> {
    let mut inp = Vec::new();
    for &byte in b {
        for k in 0..4 {
            inp.push((byte >> (6 - 2 * k)) & 3);
        }
    }
    inp.push(0);
    let mut pts = Vec::new();
    let mut st = 0;
    for &d in &inp {
        pts.push(T[st][d as usize]);
        st = d as usize;
    }
    let mut out = Vec::new();
    for g in 0..4 {
        let mut p = g;
        while p < 49 {
            let v = P[pts[p]];
            out.push(v >> 2);
            out.push(v & 3);
            p += 4;
        }
    }
    out
}

const FS: u64 = 0x5575F5FF77FF;

/// Lay out a frame: sync, NID, payload dibits, status symbols every 36th
/// position, padded to `total` dibits (0 = no padding).
pub fn frame(nac: u16, duid: u8, payload: &[u8], total: usize, rng: &mut Rng) -> Vec<u8> {
    let mut data = Vec::new();
    for k in 0..24 {
        data.push(((FS >> (46 - 2 * k)) & 3) as u8);
    }
    let n = nid(nac, duid);
    for k in 0..32 {
        data.push(((n >> (62 - 2 * k)) & 3) as u8);
    }
    data.extend_from_slice(payload);
    let mut out = Vec::new();
    let mut it = data.into_iter();
    loop {
        if out.len() % 36 == 35 {
            out.push(if rng.next() & 1 == 0 { 1 } else { 3 });
            continue;
        }
        match it.next() {
            Some(d) => out.push(d),
            None => break,
        }
    }
    while out.len() < total {
        if out.len() % 36 == 35 {
            out.push(3);
        } else {
            out.push(0);
        }
    }
    out
}

/// A trunking frame with 1..3 TSBKs (the last-block bit is set here).
pub fn tsdu(nac: u16, blocks: &[[u8; 10]], rng: &mut Rng) -> Vec<u8> {
    let mut pay = Vec::new();
    for (i, h) in blocks.iter().enumerate() {
        let mut h = *h;
        if i + 1 == blocks.len() {
            h[0] |= 0x80;
        } else {
            h[0] &= 0x7F;
        }
        pay.extend(tsbk_dibits(&tsbk_bytes(h)));
    }
    let total = if blocks.len() == 3 {
        360
    } else {
        180 * blocks.len()
    };
    frame(nac, 7, &pay, total, rng)
}

/// A voice frame stand-in: right sync and NID, random contents, the
/// length of an LDU (864 dibits).
pub fn ldu(nac: u16, duid: u8, rng: &mut Rng) -> Vec<u8> {
    let pay: Vec<u8> = (0..(864 - 57 - 24))
        .map(|_| (rng.next() & 3) as u8)
        .collect();
    frame(nac, duid, &pay, 864, rng)
}

/// Terminator (no link control): 72 dibits.
pub fn tdu(nac: u16, rng: &mut Rng) -> Vec<u8> {
    frame(nac, 3, &[0; 14], 72, rng)
}

// ---- TSBK builders (MFID 0) ----

pub fn grant(svc: u8, ch: u16, tg: u16, src: u32) -> [u8; 10] {
    [
        0x00,
        0,
        svc,
        (ch >> 8) as u8,
        ch as u8,
        (tg >> 8) as u8,
        tg as u8,
        (src >> 16) as u8,
        (src >> 8) as u8,
        src as u8,
    ]
}

/// Explicit grant update (0x03): separate transmit and receive channels;
/// a receiver tunes to the transmit channel. b[3] is unused.
pub fn grant_update_explicit(svc: u8, tx: u16, rx: u16, tg: u16) -> [u8; 10] {
    [
        0x03,
        0,
        svc,
        0,
        (tx >> 8) as u8,
        tx as u8,
        (rx >> 8) as u8,
        rx as u8,
        (tg >> 8) as u8,
        tg as u8,
    ]
}

pub fn grant_update(ch_a: u16, tg_a: u16, ch_b: u16, tg_b: u16) -> [u8; 10] {
    [
        0x02,
        0,
        (ch_a >> 8) as u8,
        ch_a as u8,
        (tg_a >> 8) as u8,
        tg_a as u8,
        (ch_b >> 8) as u8,
        ch_b as u8,
        (tg_b >> 8) as u8,
        tg_b as u8,
    ]
}

/// IDEN_UP_VU style (0x34), or TDMA (0x33) when `tdma`.
pub fn iden_vu(iden: u8, base_hz: u32, spacing_hz: u32, tdma: bool) -> [u8; 10] {
    let w: u32 = ((iden as u32) << 28) | (5 << 24) | ((spacing_hz / 125) & 0x3FF);
    let base = base_hz / 5;
    [
        if tdma { 0x33 } else { 0x34 },
        0,
        (w >> 24) as u8,
        (w >> 16) as u8,
        (w >> 8) as u8,
        w as u8,
        (base >> 24) as u8,
        (base >> 16) as u8,
        (base >> 8) as u8,
        base as u8,
    ]
}

/// IDEN_UP (0x3D), offset sign bit set, 45 MHz.
pub fn iden_up(iden: u8, base_hz: u32, spacing_hz: u32) -> [u8; 10] {
    let off: u32 = 0x100 | 180; // + 180 x 250 kHz
    let w: u32 = ((iden as u32) << 28) | (100 << 19) | (off << 10) | ((spacing_hz / 125) & 0x3FF);
    let base = base_hz / 5;
    [
        0x3D,
        0,
        (w >> 24) as u8,
        (w >> 16) as u8,
        (w >> 8) as u8,
        w as u8,
        (base >> 24) as u8,
        (base >> 16) as u8,
        (base >> 8) as u8,
        base as u8,
    ]
}

pub fn net_status(wacn: u32, sysid: u16, ch: u16) -> [u8; 10] {
    [
        0x3B,
        0,
        1,
        (wacn >> 12) as u8,
        (wacn >> 4) as u8,
        (((wacn & 0xF) << 4) as u8) | ((sysid >> 8) as u8 & 0xF),
        sysid as u8,
        (ch >> 8) as u8,
        ch as u8,
        0x70,
    ]
}

pub fn rfss_status(sysid: u16, rfss: u8, site: u8, ch: u16) -> [u8; 10] {
    [
        0x3A,
        0,
        1,
        0x10 | ((sysid >> 8) as u8 & 0xF),
        sysid as u8,
        rfss,
        site,
        (ch >> 8) as u8,
        ch as u8,
        0x70,
    ]
}

pub fn adj_status(sysid: u16, rfss: u8, site: u8, ch: u16) -> [u8; 10] {
    [
        0x3C,
        0,
        1,
        0x10 | ((sysid >> 8) as u8 & 0xF),
        sysid as u8,
        rfss,
        site,
        (ch >> 8) as u8,
        ch as u8,
        0x70,
    ]
}

// ---- waveform ----

fn level_hz(d: u8) -> f64 {
    match d & 3 {
        1 => 1800.0,
        0 => 600.0,
        2 => -600.0,
        _ => -1800.0,
    }
}

#[allow(dead_code)]
fn rc(t: f64) -> f64 {
    // raised cosine, alpha 0.2, t in symbols
    let a = 0.2;
    let s = if t.abs() < 1e-9 {
        1.0
    } else {
        (PI * t).sin() / (PI * t)
    };
    let d = 1.0 - (2.0 * a * t).powi(2);
    let c = if d.abs() < 1e-9 {
        PI / 4.0
    } else {
        (PI * a * t).cos() / d
    };
    s * c
}

/// The C4FM frequency pulse: raised cosine (alpha 0.2) times the
/// shaping filter that undoes a one-symbol integrate-and-dump
/// (H(f) = RC(f) / sinc(f T)), so a receiver that integrates over a symbol
/// sees a Nyquist pulse. Table over -8..8 symbols, 100 points a symbol.
fn pulse_table() -> &'static Vec<f64> {
    use std::sync::OnceLock;
    static P: OnceLock<Vec<f64>> = OnceLock::new();
    P.get_or_init(|| {
        let a = 0.2;
        let nf = 4000;
        let fmax = (1.0 + a) / 2.0;
        let mut h = Vec::with_capacity(nf);
        for i in 0..nf {
            let f = (i as f64 + 0.5) / nf as f64 * fmax;
            let rcf = if f <= (1.0 - a) / 2.0 {
                1.0
            } else {
                0.5 * (1.0 + (PI / a * (f - (1.0 - a) / 2.0)).cos())
            };
            let sinc = (PI * f).sin() / (PI * f);
            h.push(rcf / sinc);
        }
        let df = fmax / nf as f64;
        (0..=1600)
            .map(|k| {
                let t = (k as f64 - 800.0) / 100.0;
                let mut v = 0.0;
                for (i, &hv) in h.iter().enumerate() {
                    let f = (i as f64 + 0.5) * df;
                    v += 2.0 * hv * (2.0 * PI * f * t).cos() * df;
                }
                v
            })
            .collect()
    })
}

fn pulse(t: f64) -> f64 {
    let x = t * 100.0 + 800.0;
    if x < 0.0 || x >= 1600.0 {
        return 0.0;
    }
    let i = x.floor() as usize;
    let fr = x - i as f64;
    let p = pulse_table();
    p[i] * (1.0 - fr) + p[i + 1] * fr
}

/// Channel options.
#[derive(Clone, Copy)]
pub struct Chan {
    /// transmitter frequency error, Hz
    pub offset_hz: f64,
    /// symbol clock error, parts per million (positive = transmitter fast)
    pub clock_ppm: f64,
    /// carrier to noise ratio in the 24 kHz sample bandwidth, dB (None = no noise)
    pub cnr_db: Option<f64>,
    /// discriminator sign flipped
    pub invert: bool,
}

impl Default for Chan {
    fn default() -> Self {
        Chan {
            offset_hz: 0.0,
            clock_ppm: 0.0,
            cnr_db: None,
            invert: false,
        }
    }
}

/// Dibits -> discriminator samples at 24 kHz, 5 units a Hz.
pub fn modulate(dibits: &[u8], ch: Chan, rng: &mut Rng) -> Vec<i16> {
    let fs = 24000.0;
    let rate = 4800.0 * (1.0 + ch.clock_ppm * 1e-6);
    let dur = dibits.len() as f64 / rate;
    let n = (dur * fs) as usize;
    let mut out = Vec::with_capacity(n);
    let mut phase = 0.0f64;
    let mut prev = (1.0f64, 0.0f64);
    let sigma = ch.cnr_db.map(|c| (0.5 / 10f64.powf(c / 10.0)).sqrt());
    for i in 0..n {
        let t = i as f64 / fs * rate; // in symbols
        let k0 = t.floor() as i64;
        let mut f = 0.0;
        for k in (k0 - 8)..=(k0 + 8) {
            if k >= 0 && (k as usize) < dibits.len() {
                f += level_hz(dibits[k as usize]) * pulse(t - k as f64 - 0.5);
            }
        }
        f += ch.offset_hz;
        let hz = match sigma {
            None => f,
            Some(s) => {
                phase += 2.0 * PI * f / fs;
                let re = phase.cos() + s * rng.gauss();
                let im = phase.sin() + s * rng.gauss();
                // conj(prev) * cur
                let a = prev.0 * re + prev.1 * im;
                let b = prev.0 * im - prev.1 * re;
                prev = (re, im);
                b.atan2(a) * fs / (2.0 * PI)
            }
        };
        let u = if ch.invert { -hz * 5.0 } else { hz * 5.0 };
        out.push(u.clamp(-32767.0, 32767.0) as i16);
    }
    out
}

pub fn random_dibits(n: usize, rng: &mut Rng) -> Vec<u8> {
    (0..n).map(|_| (rng.next() & 3) as u8).collect()
}
