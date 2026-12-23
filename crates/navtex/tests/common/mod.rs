//! Test-only NAVTEX transmitter, written from the same standards as the
//! receiver: ITU-R M.476-5 Annex 1 § 3.2 (Mode B: DX then RX four
//! characters later, phasing signal 2 in DX and 1 in RX, three alphas in DX
//! to end) and M.540-2 Annex II § 3 (phasing, ZCZC, space, B1B2B3B4, CR LF,
//! message, NNNN, CR LF LF). Audio is phase-continuous FSK, B the higher
//! tone. Nothing here is used by the receiver.
#![allow(dead_code)]

use navtex::ccir476::{find, ALPHA, FIGS, LTRS, REP, TABLE};

/// One character position: its DX and RX copies.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Pair {
    pub dx: u8,
    pub rx: u8,
}

pub const PHASING: Pair = Pair { dx: REP, rx: ALPHA };

fn shift_code(which: u8) -> u8 {
    TABLE
        .iter()
        .find(|t| t.letter == which)
        .map(|t| t.code)
        .unwrap()
}

/// Text to codes, with LTRS/FIGS where the case changes (starting with a
/// LTRS). Characters the code lacks are skipped.
pub fn codes(text: &[u8], figures: &mut bool) -> Vec<u8> {
    let mut v = Vec::new();
    for &c in text {
        let Some((code, case)) = find(c) else {
            continue;
        };
        if let Some(f) = case {
            if f != *figures {
                v.push(shift_code(if f { FIGS } else { LTRS }));
                *figures = f;
            }
        }
        v.push(code);
    }
    v
}

/// The message as M.540-2 frames it.
pub fn framed(id: &str, body: &str) -> Vec<u8> {
    format!("ZCZC {id}\r\n{body}\r\nNNNN\r\n\n").into_bytes()
}

/// A transmission: `phasing` pairs before each message, the messages, and
/// the end of emission. Returns the character positions.
pub fn transmission(messages: &[(&str, &str)], phasing: usize) -> Vec<Pair> {
    let mut v = Vec::new();
    for (id, body) in messages {
        v.extend(std::iter::repeat_n(PHASING, phasing));
        v.push(Pair {
            dx: shift_code(LTRS),
            rx: shift_code(LTRS),
        });
        let mut figs = false;
        for c in codes(&framed(id, body), &mut figs) {
            v.push(Pair { dx: c, rx: c });
        }
    }
    v
}

/// Slots in order (DX, RX alternate, DX first): DX(i) in slot 2i, RX(i) in
/// slot 2i + 5. RX slots before the first character carry alpha (phasing
/// signal 1); three alphas follow the last DX. `(code, is_dx, char index)`.
pub fn slots(pairs: &[Pair]) -> Vec<(u8, bool, i64)> {
    let n = pairs.len() as i64;
    let mut out = Vec::new();
    for s in 0..=(2 * n + 4) {
        if s % 2 == 0 {
            let i = s / 2;
            out.push((if i < n { pairs[i as usize].dx } else { ALPHA }, true, i));
        } else {
            let i = (s - 5) / 2;
            let c = if s < 5 { ALPHA } else { pairs[i as usize].rx };
            out.push((c, false, if s < 5 { -1 } else { i }));
        }
    }
    out
}

/// Bits, first emitted first, B = true.
pub fn bits(slots: &[(u8, bool, i64)]) -> Vec<bool> {
    slots
        .iter()
        .flat_map(|&(c, _, _)| (0..7).rev().map(move |k| c >> k & 1 == 1))
        .collect()
}

pub struct Fsk {
    pub rate: u32,
    pub center: f64,
    /// Added to both tones (the receiver mistuned).
    pub offset: f64,
    /// Bit length times this (1.001: the sender's clock 0.1% slow).
    pub clock: f64,
    /// Tones swapped (B low).
    pub reverse: bool,
    pub amp: f64,
}

impl Default for Fsk {
    fn default() -> Self {
        Fsk {
            rate: 8000,
            center: 1000.0,
            offset: 0.0,
            clock: 1.0,
            reverse: false,
            amp: 8000.0,
        }
    }
}

impl Fsk {
    /// Phase-continuous FSK; `lead` seconds of silence before and after.
    pub fn audio(&self, bits: &[bool], lead: f64) -> Vec<f64> {
        let mut a = vec![0.0; (lead * self.rate as f64) as usize];
        let per = self.rate as f64 / 100.0 * self.clock;
        let mut ph = 0.0f64;
        let mut t = 0.0f64;
        for (i, &b) in bits.iter().enumerate() {
            let hi = b != self.reverse;
            let f = self.center + self.offset + if hi { 85.0 } else { -85.0 };
            let end = per * (i + 1) as f64;
            while t < end {
                ph += 2.0 * std::f64::consts::PI * f / self.rate as f64;
                a.push(self.amp * ph.sin());
                t += 1.0;
            }
        }
        a.extend(vec![0.0; (lead * self.rate as f64) as usize]);
        a
    }
}

/// Small repeatable random numbers.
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
        (-2.0 * u.ln()).sqrt() * (2.0 * std::f64::consts::PI * v).cos()
    }
}

/// White Gaussian noise added for `snr_db` in a 500 Hz bandwidth (signal
/// power: a sine of amplitude `amp`).
pub fn add_noise(a: &mut [f64], amp: f64, snr_db: f64, rate: u32, seed: u64) {
    let ps = amp * amp / 2.0;
    let var = ps / 10f64.powf(snr_db / 10.0) / (500.0 / (rate as f64 / 2.0));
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

/// Edit distance (characters inserted, dropped or changed).
pub fn distance(a: &[u8], b: &[u8]) -> usize {
    let mut prev: Vec<usize> = (0..=b.len()).collect();
    for (i, &x) in a.iter().enumerate() {
        let mut cur = vec![i + 1; b.len() + 1];
        for (j, &y) in b.iter().enumerate() {
            cur[j + 1] = (prev[j] + (x != y) as usize)
                .min(prev[j + 1] + 1)
                .min(cur[j] + 1);
        }
        prev = cur;
    }
    prev[b.len()]
}

/// Made-up message text, the kind NAVTEX carries.
pub fn sample_text(r: &mut Rng, len: usize) -> String {
    const WORDS: [&str; 24] = [
        "GALE",
        "WARNING",
        "WIND",
        "SOUTHWEST",
        "7",
        "TO",
        "SEVERE",
        "GALE",
        "9",
        "SEA",
        "STATE",
        "ROUGH",
        "VISIBILITY",
        "MODERATE",
        "LIGHT",
        "BUOY",
        "UNLIT",
        "POSITION",
        "41-12.5N",
        "070-31.0W",
        "(AREA",
        "ALPHA)",
        "CANCEL",
        "1200UTC.",
    ];
    let mut s = String::new();
    while s.len() < len {
        if !s.is_empty() {
            s.push(if r.next().is_multiple_of(9) {
                '\n'
            } else {
                ' '
            });
        }
        s.push_str(WORDS[(r.next() % WORDS.len() as u64) as usize]);
    }
    s.replace('\n', "\r\n")
}
