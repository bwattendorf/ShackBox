//! JT65 for ShackBox: message to 126 channel symbols and back.
//!
//! Written from K1JT's published description of the protocol ("The JT65
//! Communications Protocol", QEX September/October 2005) and textbook
//! Reed-Solomon algorithms, not from any WSJT or other GPL code. Several
//! constants are from memory of that description and are marked so in
//! `docs/PROVENANCE.md`: no known-answer vector from another program has
//! been checked yet, so interoperability is unverified.
//!
//! - [`message`]: two callsigns and a grid or report (72 bits), or 13
//!   characters of free text.
//! - [`rs`]: Reed-Solomon (63,12) over GF(64), encode and an
//!   errors-and-erasures decoder.
//! - [`channel_symbols`]: the 63 code symbols interleaved (7 x 9) and Gray
//!   coded; [`tones`] puts them between the 63 sync symbols of the
//!   pseudo-random [`SYNC`] vector: tone 0 is sync, data symbol `v` is tone
//!   `v + 2`.
//! - [`modulator`]: frequency samples for Open705's 24 kHz transmit path,
//!   and audio samples at any rate.
//! - [`rx`]: a one-minute 12 kHz receiver.
//!
//! Timing: a symbol is 4096/11025 s (0.3715 s); 126 symbols take 46.8 s,
//! starting 1 s into a UTC minute. Tone spacing is 11025/4096 Hz
//! (2.6917 Hz) for JT65A, twice that for B and four times for C.
//!
//! `no_std`, no allocation. Nothing here transmits: the modulators only
//! produce samples.
#![cfg_attr(not(test), no_std)]

pub mod message;
pub mod modulator;
pub mod rs;
pub mod rx;

/// Channel symbols in a transmission.
pub const SYMBOLS: usize = 126;
/// Reed-Solomon code symbols (data symbols on the air).
pub const CODE_SYMBOLS: usize = 63;
/// Message symbols (6 bits each: 72 bits).
pub const MESSAGE_SYMBOLS: usize = 12;
/// Symbol length: 4096 samples at 11025 Hz.
pub const SYMBOL_SAMPLES_11025: u32 = 4096;
/// Tone spacing of JT65A, Hz (11025 / 4096).
pub const TONE_HZ: f32 = 11025.0 / 4096.0;
/// Symbol length, seconds.
pub const SYMBOL_S: f32 = 4096.0 / 11025.0;
/// Nominal start of a transmission after the UTC minute, seconds.
pub const START_S: f32 = 1.0;

/// JT65 sub-mode: the tone spacing.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Submode {
    A,
    B,
    C,
}

impl Submode {
    /// Tone spacing in units of [`TONE_HZ`]: 1, 2 or 4.
    pub const fn spacing(self) -> u32 {
        match self {
            Submode::A => 1,
            Submode::B => 2,
            Submode::C => 4,
        }
    }

    /// 0 A, 1 B, 2 C.
    pub const fn from_index(i: i32) -> Option<Submode> {
        match i {
            0 => Some(Submode::A),
            1 => Some(Submode::B),
            2 => Some(Submode::C),
            _ => None,
        }
    }
}

/// The pseudo-random sync vector: 1 where a symbol is the sync tone. 126
/// entries, 63 ones. From memory of the published protocol description
/// (see `docs/PROVENANCE.md`); the tests check its count and that its
/// autocorrelation has no large side lobes.
pub const SYNC: [u8; SYMBOLS] = [
    1, 0, 0, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0, 1, 0, 0, 0, 1,
    1, 1, 0, 0, 1, 1, 1, 1, 0, 1, 1, 0, 1, 1, 1, 1, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0, 1, 1, 0, 0, 1, 1,
    0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0,
    1, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
];

/// The channel positions of the 63 data symbols, in order.
pub const fn data_positions() -> [u8; CODE_SYMBOLS] {
    let mut out = [0u8; CODE_SYMBOLS];
    let mut n = 0;
    let mut i = 0;
    while i < SYMBOLS {
        if SYNC[i] == 0 && n < CODE_SYMBOLS {
            out[n] = i as u8;
            n += 1;
        }
        i += 1;
    }
    out
}

/// [`data_positions`], computed once.
pub const DATA_AT: [u8; CODE_SYMBOLS] = data_positions();

/// The 7 x 9 interleave: symbol `i + 7 j` (i < 7, j < 9) goes to `j + 9 i`.
pub fn interleave(x: &[u8; CODE_SYMBOLS]) -> [u8; CODE_SYMBOLS] {
    let mut out = [0u8; CODE_SYMBOLS];
    for i in 0..7 {
        for j in 0..9 {
            out[j + 9 * i] = x[i + 7 * j];
        }
    }
    out
}

/// Where code symbol `k` sits after [`interleave`].
pub const fn interleaved_index(k: usize) -> usize {
    (k / 7) + 9 * (k % 7)
}

/// Undo [`interleave`].
pub fn deinterleave(x: &[u8; CODE_SYMBOLS]) -> [u8; CODE_SYMBOLS] {
    let mut out = [0u8; CODE_SYMBOLS];
    for (k, o) in out.iter_mut().enumerate() {
        *o = x[interleaved_index(k)];
    }
    out
}

/// Binary-reflected Gray code of a 6-bit value.
pub const fn gray(v: u8) -> u8 {
    (v ^ (v >> 1)) & 63
}

/// Undo [`gray`].
pub const fn ungray(g: u8) -> u8 {
    let mut v = g & 63;
    let mut s = g & 63;
    while s != 0 {
        s >>= 1;
        v ^= s;
    }
    v
}

/// The 12 message symbols to the 63 on-air data values (Reed-Solomon,
/// interleave, Gray code), each 0..=63.
pub fn channel_symbols(msg: &[u8; MESSAGE_SYMBOLS]) -> [u8; CODE_SYMBOLS] {
    let cw = rs::encode(msg);
    let mut x = interleave(&cw);
    for v in x.iter_mut() {
        *v = gray(*v);
    }
    x
}

/// The 126 tone numbers of a message: 0 for sync, `v + 2` for data value
/// `v` (so 2..=65).
pub fn tones(msg: &[u8; MESSAGE_SYMBOLS]) -> [u8; SYMBOLS] {
    let data = channel_symbols(msg);
    let mut t = [0u8; SYMBOLS];
    for (&pos, &v) in DATA_AT.iter().zip(&data) {
        t[pos as usize] = v + 2;
    }
    t
}

/// Message text straight to the 126 tone numbers.
pub fn tones_for(text: &str) -> Result<[u8; SYMBOLS], message::Error> {
    Ok(tones(&message::pack(text)?.symbols()))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_sync_vector_has_63_ones_and_small_side_lobes() {
        assert_eq!(SYNC.iter().filter(|&&s| s == 1).count(), 63);
        let v: Vec<i32> = SYNC.iter().map(|&s| 2 * s as i32 - 1).collect();
        let peak: i32 = v.iter().map(|x| x * x).sum();
        for lag in 1..64 {
            let c: i32 = (0..SYMBOLS - lag).map(|i| v[i] * v[i + lag]).sum();
            assert!(c.abs() * 5 < peak, "lag {lag}: {c}");
        }
    }

    #[test]
    fn interleave_and_gray_undo() {
        let mut x = [0u8; 63];
        for (i, v) in x.iter_mut().enumerate() {
            *v = (i * 37 % 64) as u8;
        }
        assert_eq!(deinterleave(&interleave(&x)), x);
        let y = interleave(&x);
        for k in 0..63 {
            assert_eq!(y[interleaved_index(k)], x[k]);
        }
        for v in 0..64u8 {
            assert_eq!(ungray(gray(v)), v);
            // neighbours in Gray code differ in one bit
            if v < 63 {
                assert_eq!((gray(v) ^ gray(v + 1)).count_ones(), 1);
            }
        }
    }

    #[test]
    fn tones_put_sync_and_data_where_the_vector_says() {
        let t = tones_for("CQ K1ABC FN42").unwrap();
        for (i, &s) in SYNC.iter().enumerate() {
            if s == 1 {
                assert_eq!(t[i], 0);
            } else {
                assert!((2..=65).contains(&t[i]));
            }
        }
    }
}
