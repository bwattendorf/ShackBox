//! The ARDOP transmitter: an encoded frame (see [`crate::encode`]) to 12 kHz
//! audio, pulled a buffer at a time.
//!
//! Every frame starts with a two-tone leader (1475 + 1525 Hz, the same as a
//! 1500 Hz carrier whose 20 ms symbols alternate in phase), then one sync
//! symbol that does not alternate, then the ten 50 baud 4FSK header symbols
//! (tones 1425, 1475, 1525, 1575 Hz), then the data:
//!
//! - 4FSK, one carrier: 50 baud on the header's tones or 100 baud on 1350,
//!   1450, 1550, 1650 Hz; four symbols a byte, most significant first; each
//!   symbol's sign alternates so the phase stays continuous.
//! - 4PSK, 8PSK and 16QAM: 100 baud on 1, 2, 4 or 8 carriers (1500; 1400
//!   and 1600; 1200 to 1800; 800 to 2200 Hz without 1500), each symbol
//!   shaped by half a sine, differentially coded after one reference
//!   symbol at phase 0. 16QAM is 8PSK phase plus a half-amplitude bit.
//!
//! then a short trailer of 1500 Hz symbols. Everything passes through a
//! frequency-sampling band-pass filter (100 Hz slots around 1500 Hz) set to
//! the frame's bandwidth. Waveforms, amplitudes, carrier scaling, soft clip
//! and filter are ported from ardopcf's `Modulate.c` and `CalcTemplates.c`
//! (MIT); the 600 baud FM-only frames are not built.

use crate::encode::MAX_ENCODED;
use crate::frames::{self, header_symbols, Modulation};
use core::f32::consts::PI;
use libm::{cosf, powf, sinf, sqrtf};

/// Audio sample rate.
pub const RATE: u32 = 12_000;
/// Default leader, ms (ardopcf's `LeaderLength`).
pub const DEFAULT_LEADER_MS: u16 = 240;
/// Trailer, ms (ardopcf's `TrailerLength`): 1 + 20/10 symbols.
const TRAILER_SYMS: usize = 3;
/// Base template amplitude (ardopcf `intAmp`).
const AMP: f32 = 26_000.0;

/// Carrier frequencies of the PSK/QAM modes (ardopcf's template list).
const PSK_FREQ: [f32; 9] = [
    800.0, 1000.0, 1200.0, 1400.0, 1500.0, 1600.0, 1800.0, 2000.0, 2200.0,
];

/// Frequencies of the PSK carriers for a carrier count.
pub fn psk_carriers(n: u8) -> &'static [usize] {
    match n {
        1 => &[4],
        2 => &[3, 5],
        4 => &[2, 3, 5, 6],
        _ => &[0, 1, 2, 3, 5, 6, 7, 8],
    }
}

/// Frequency (Hz) of carrier `i` of `n`.
pub fn psk_freq(n: u8, i: usize) -> f32 {
    PSK_FREQ[psk_carriers(n)[i]]
}

/// 4FSK tone frequencies: 50 baud (header and robust data), 100 baud.
pub const FSK50: [f32; 4] = [1425.0, 1475.0, 1525.0, 1575.0];
pub const FSK100: [f32; 4] = [1350.0, 1450.0, 1550.0, 1650.0];

/// Why a frame was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TxError {
    /// Already sending.
    Busy,
    /// Not a frame type this modulator builds, or the bytes do not match
    /// its length.
    Frame,
}

/// ardopcf's transmit filter: a comb and 100 Hz resonators at 12 kHz,
/// summed with alternating signs and edge weights per bandwidth.
struct TxFilter {
    width: u16,
    first: usize,
    last: usize,
    coef: [f32; 32],
    z0: [f32; 32],
    z1: [f32; 32],
    z2: [f32; 32],
    zin1: f32,
    zin2: f32,
    hist: [f32; 121],
    get: usize,
    put: usize,
    n: u32,
    rn: f32,
}

const FR: f32 = 0.9995;
const FN: usize = 120;

impl TxFilter {
    const fn new() -> Self {
        TxFilter {
            width: 200,
            first: 14,
            last: 16,
            coef: [0.0; 32],
            z0: [0.0; 32],
            z1: [0.0; 32],
            z2: [0.0; 32],
            zin1: 0.0,
            zin2: 0.0,
            hist: [0.0; 121],
            get: 0,
            put: 120,
            n: 0,
            rn: 0.0,
        }
    }

    fn init(&mut self, width: u16) {
        let centre = 15usize;
        let half = match width {
            200 => 1,
            500 => 3,
            1000 => 5,
            _ => 10,
        };
        *self = TxFilter::new();
        self.width = width;
        self.rn = powf(FR, FN as f32);
        self.first = centre - half;
        self.last = centre + half;
        for i in self.first..=self.last {
            self.coef[i] = 2.0 * FR * cosf(2.0 * PI * i as f32 / FN as f32);
        }
    }

    /// One raw sample in; a filtered sample out once the filter has filled
    /// (`None` for the first 60).
    fn step(&mut self, x: f32) -> Option<f32> {
        let r2 = FR * FR;
        let zin = if (self.n as usize) < FN {
            x
        } else {
            x - self.rn * self.hist[self.get]
        };
        self.get = (self.get + 1) % 121;
        let comb = zin - self.zin2 * r2;
        self.zin2 = self.zin1;
        self.zin1 = zin;
        let live = self.n as usize >= FN / 2;
        let mut y = 0.0f32;
        for j in self.first..=self.last {
            let z = comb + self.coef[j] * self.z1[j] - r2 * self.z2[j];
            self.z0[j] = z;
            self.z2[j] = self.z1[j];
            self.z1[j] = z;
            if !live {
                continue;
            }
            let edge = j == self.first || j == self.last;
            y += match self.width {
                200 => {
                    if edge {
                        0.7389 * z
                    } else {
                        -z
                    }
                }
                500 => {
                    if edge {
                        0.10601 * z
                    } else if j == self.first + 1 || j == self.last - 1 {
                        -0.59383 * z
                    } else if j & 1 == 0 {
                        z
                    } else {
                        -z
                    }
                }
                1000 => {
                    if edge {
                        0.377 * z
                    } else if j & 1 == 0 {
                        z
                    } else {
                        -z
                    }
                }
                _ => {
                    if edge {
                        0.371 * z
                    } else if j & 1 == 0 {
                        z
                    } else {
                        -z
                    }
                }
            };
        }
        self.hist[self.put] = x;
        self.put = (self.put + 1) % 121;
        self.n = self.n.saturating_add(1);
        live.then(|| (y * (1.0 / 120.0)).clamp(-32700.0, 32700.0))
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Part {
    Idle,
    Leader,
    Header,
    FskData,
    PskRef,
    PskData,
    Trailer,
    Flush,
}

/// The transmitter. About 2.5 kB; holds one frame.
pub struct Modulator {
    bytes: [u8; MAX_ENCODED],
    len: usize,
    part: Part,
    /// Symbol index within the part and sample index within the symbol.
    sym: usize,
    k: usize,
    nsyms: usize,
    leader_syms: usize,
    modulation: Modulation,
    carriers: u8,
    baud: u16,
    per_carrier: usize,
    /// PSK: current symbol per carrier (phase index 0..7, bit 3 = half amplitude).
    psk: [u8; 8],
    scale: f32,
    drive: f32,
    filter: TxFilter,
    flushed: usize,
    clipped: u32,
}

impl Modulator {
    pub const fn new() -> Self {
        Modulator {
            bytes: [0; MAX_ENCODED],
            len: 0,
            part: Part::Idle,
            sym: 0,
            k: 0,
            nsyms: 0,
            leader_syms: 0,
            modulation: Modulation::Fsk4,
            carriers: 1,
            baud: 50,
            per_carrier: 0,
            psk: [0; 8],
            scale: 1.0,
            drive: 1.0,
            filter: TxFilter::new(),
            flushed: 0,
            clipped: 0,
        }
    }

    /// Drive level, percent of full scale (1..=100; ardopcf's DRIVELEVEL).
    pub fn set_drive(&mut self, percent: u8) {
        self.drive = percent.clamp(1, 100) as f32 / 100.0;
    }

    pub fn busy(&self) -> bool {
        self.part != Part::Idle
    }

    /// Samples that soft clipping changed in the last frame.
    pub fn clipped(&self) -> u32 {
        self.clipped
    }

    /// Start sending `frame` (from [`crate::encode::Encoded`]) after a
    /// leader of `leader_ms` (rounded down to 20 ms symbols, at least 2).
    pub fn start(&mut self, frame: &[u8], leader_ms: u16) -> Result<(), TxError> {
        if self.busy() {
            return Err(TxError::Busy);
        }
        let t = *frame.first().ok_or(TxError::Frame)?;
        let info = frames::info(t).ok_or(TxError::Frame)?;
        if info.baud == 600 || frame.len() > MAX_ENCODED {
            return Err(TxError::Frame);
        }
        let per = info.bytes_per_carrier(t);
        if frame.len() != 2 + per * info.carriers as usize {
            return Err(TxError::Frame);
        }
        self.bytes[..frame.len()].copy_from_slice(frame);
        self.len = frame.len();
        self.modulation = info.modulation;
        self.carriers = info.carriers;
        self.baud = info.baud;
        self.per_carrier = per;
        self.scale = match (info.carriers, info.modulation) {
            (1, _) => 1.2,
            (2, Modulation::Qam16) => 0.67,
            (2, _) => 0.65,
            (4, _) => 0.4,
            (_, Modulation::Qam16) => 0.27,
            _ => 0.25,
        };
        let width = if info.modulation == Modulation::Fsk4 {
            if info.baud == 50 {
                200
            } else {
                500
            }
        } else {
            match info.carriers {
                1 => 200,
                2 => 500,
                4 => 1000,
                _ => 2000,
            }
        };
        self.filter.init(width);
        self.leader_syms = (leader_ms as usize / 20).max(2);
        self.part = Part::Leader;
        self.sym = 0;
        self.k = 0;
        self.nsyms = self.leader_syms;
        self.flushed = 0;
        self.clipped = 0;
        Ok(())
    }

    /// Stop now.
    pub fn abort(&mut self) {
        self.part = Part::Idle;
    }

    /// Fill `out` with audio; returns samples written, fewer than asked
    /// only at the end of the frame (then 0 until the next start).
    pub fn fill(&mut self, out: &mut [i16]) -> usize {
        let mut n = 0;
        while n < out.len() {
            let Some(raw) = self.raw() else { break };
            if let Some(y) = self.filter.step(raw * self.drive) {
                out[n] = y as i16;
                n += 1;
            }
        }
        n
    }

    /// Samples in the whole frame once started (leader to flush).
    pub fn frame_samples(&self) -> usize {
        let data = match self.modulation {
            Modulation::Fsk4 => self.per_carrier * 4 * (RATE as usize / self.baud as usize),
            _ => {
                let bits = self.per_carrier * 8 / self.modulation.bits();
                (bits + 1) * 120
            }
        };
        self.leader_syms * 240 + 10 * 240 + data + TRAILER_SYMS * 120
    }

    /// The next unfiltered sample, or `None` at the end.
    fn raw(&mut self) -> Option<f32> {
        loop {
            let len = self.sym_len();
            if self.part == Part::Idle {
                return None;
            }
            if self.part == Part::Flush {
                // Run zeros through so the filter's last 60 samples come out.
                if self.flushed >= FN / 2 {
                    self.part = Part::Idle;
                    return None;
                }
                self.flushed += 1;
                return Some(0.0);
            }
            if self.sym >= self.nsyms {
                self.next_part();
                continue;
            }
            if self.k == 0 && matches!(self.part, Part::PskData) {
                self.next_psk_symbol();
            }
            let v = self.sample(self.k);
            self.k += 1;
            if self.k >= len {
                self.k = 0;
                self.sym += 1;
            }
            return Some(v);
        }
    }

    fn sym_len(&self) -> usize {
        match self.part {
            Part::Leader | Part::Header => 240,
            Part::FskData => RATE as usize / self.baud as usize,
            _ => 120,
        }
    }

    fn next_part(&mut self) {
        self.sym = 0;
        self.k = 0;
        let (part, n) = match self.part {
            Part::Leader => (Part::Header, 10),
            Part::Header => match self.modulation {
                Modulation::Fsk4 => (Part::FskData, self.per_carrier * 4),
                _ => (Part::PskRef, 1),
            },
            Part::PskRef => {
                self.psk = [0; 8];
                (Part::PskData, self.per_carrier * 8 / self.modulation.bits())
            }
            Part::FskData | Part::PskData => (Part::Trailer, TRAILER_SYMS),
            _ => (Part::Flush, 0),
        };
        self.part = part;
        self.nsyms = n;
    }

    /// Advance each carrier's differential phase by the next symbol's bits.
    fn next_psk_symbol(&mut self) {
        let bps = self.modulation.bits();
        let step = if self.modulation == Modulation::Psk4 {
            2
        } else {
            1
        };
        for c in 0..self.carriers as usize {
            let blk = &self.bytes[2 + c * self.per_carrier..2 + (c + 1) * self.per_carrier];
            let v = read_bits(blk, self.sym * bps, bps);
            let phase = ((self.psk[c] & 7) + v * step) & 7;
            self.psk[c] = phase | (v & 8);
        }
    }

    fn sample(&mut self, k: usize) -> f32 {
        let t = k as f32 / RATE as f32;
        match self.part {
            Part::Leader => {
                // ardopcf: sign starts negative for an odd count and
                // alternates; the last (sync) symbol keeps the sign of the
                // one before it.
                let l = self.leader_syms;
                let s0 = if l & 1 == 1 { -1.0 } else { 1.0 };
                let mut sign = if self.sym & 1 == 0 { s0 } else { -s0 };
                if self.sym == l - 1 {
                    sign = -sign;
                }
                sign * leader_template(k)
            }
            Part::Header => {
                let s = header_symbols(self.bytes[0], self.bytes[0] ^ self.bytes[1])[self.sym];
                let sign = if self.sym & 1 == 0 { 1.0 } else { -1.0 };
                sign * AMP * 1.1 * sinf(2.0 * PI * FSK50[s as usize] * t)
            }
            Part::FskData => {
                let byte = self.bytes[2 + self.sym / 4];
                let s = (byte >> (6 - 2 * (self.sym % 4))) & 3;
                let f = if self.baud == 50 {
                    FSK50[s as usize]
                } else {
                    FSK100[s as usize]
                };
                let sign = if self.sym & 1 == 0 { 1.0 } else { -1.0 };
                sign * AMP * 1.1 * sinf(2.0 * PI * f * t)
            }
            Part::PskRef | Part::PskData => {
                let env = AMP * sinf(PI * k as f32 / 119.0);
                let mut acc = 0.0f32;
                for c in 0..self.carriers as usize {
                    let sym = if self.part == Part::PskRef {
                        0
                    } else {
                        self.psk[c]
                    };
                    let ph = (sym & 7) as f32 * PI / 4.0;
                    let a = if sym & 8 != 0 { 0.5 } else { 1.0 };
                    acc += a * env * sinf(ph + 2.0 * PI * psk_freq(self.carriers, c) * t);
                }
                self.soft_clip(acc * self.scale)
            }
            Part::Trailer => AMP * sinf(PI * k as f32 / 119.0) * sinf(2.0 * PI * 1500.0 * t),
            Part::Idle | Part::Flush => 0.0,
        }
    }

    fn soft_clip(&mut self, x: f32) -> f32 {
        if x > 30_000.0 {
            self.clipped += 1;
            (30_000.0 + 20.0 * sqrtf(x - 30_000.0)).min(32_700.0)
        } else if x < -30_000.0 {
            self.clipped += 1;
            (-30_000.0 - 20.0 * sqrtf(-(x + 30_000.0))).max(-32_700.0)
        } else {
            x
        }
    }
}

impl Default for Modulator {
    fn default() -> Self {
        Self::new()
    }
}

/// One symbol of the two-tone leader: sin(1475 t) - sin(1525 t), scaled.
fn leader_template(k: usize) -> f32 {
    let t = k as f32 / RATE as f32;
    AMP * 0.55 * (sinf(2.0 * PI * 1475.0 * t) - sinf(2.0 * PI * 1525.0 * t))
}

/// `n` bits (n <= 8) starting at bit `at` of `blk`, most significant first;
/// bits past the end read as 0.
pub fn read_bits(blk: &[u8], at: usize, n: usize) -> u8 {
    let mut v = 0u8;
    for i in 0..n {
        let b = at + i;
        let bit = blk.get(b / 8).map_or(0, |&x| (x >> (7 - b % 8)) & 1);
        v = (v << 1) | bit;
    }
    v
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::encode::Encoded;

    fn render(frame: &[u8], leader: u16) -> Vec<i16> {
        let mut m = Modulator::new();
        m.start(frame, leader).unwrap();
        let mut out = vec![];
        let mut buf = [0i16; 500];
        loop {
            let n = m.fill(&mut buf);
            out.extend_from_slice(&buf[..n]);
            if n < buf.len() {
                break;
            }
        }
        out
    }

    #[test]
    fn length_matches_the_frame_layout() {
        let mut e = Encoded::new();
        e.ack(90, 0x55);
        let a = render(e.as_slice(), 240);
        // 12 leader/sync symbols + 10 header symbols of 240, 3 trailer of 120
        assert_eq!(a.len(), 22 * 240 + 360);
        let mut m = Modulator::new();
        m.start(e.as_slice(), 240).unwrap();
        assert_eq!(m.frame_samples(), a.len());
        e.data(0x50, 0x55, &[1, 2, 3]).unwrap();
        let p = render(e.as_slice(), 160);
        // 99 bytes -> 396 symbols + reference
        assert_eq!(p.len(), (8 + 10) * 240 + 397 * 120 + 360);
    }

    #[test]
    fn peak_level_is_near_full_scale_without_overflow() {
        let mut e = Encoded::new();
        for t in [0x48u8, 0x4A, 0x40, 0x46, 0x54, 0x64, 0x74] {
            e.data(t, 0x11, &[0xA5; 1024]).unwrap();
            let a = render(e.as_slice(), 240);
            let peak = a.iter().map(|&x| (x as i32).abs()).max().unwrap();
            assert!(peak > 15_000 && peak <= 32_700, "{t:#x}: {peak}");
        }
    }

    #[test]
    fn refuses_bad_frames_and_a_second_start() {
        let mut m = Modulator::new();
        assert_eq!(m.start(&[], 240), Err(TxError::Frame));
        assert_eq!(m.start(&[0x50, 0x50], 240), Err(TxError::Frame));
        assert_eq!(m.start(&[0x20, 0x20], 240), Err(TxError::Frame));
        m.start(&[0x23, 0x23], 240).unwrap();
        assert_eq!(m.start(&[0x23, 0x23], 240), Err(TxError::Busy));
        m.abort();
        assert!(!m.busy());
    }

    #[test]
    fn bits_read_msb_first() {
        let b = [0b1011_0010, 0b0110_0000];
        assert_eq!(read_bits(&b, 0, 3), 0b101);
        assert_eq!(read_bits(&b, 3, 3), 0b100);
        assert_eq!(read_bits(&b, 6, 3), 0b100);
        assert_eq!(read_bits(&b, 14, 4), 0);
    }
}
