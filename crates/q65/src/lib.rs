//! Q65 for ShackBox: a 65-tone FSK weak-signal mode used on 6 m and for EME.
//!
//! **Receive only.** Nothing here keys the radio; transmit is a later task.
//!
//! What is faithful to Q65, and from where
//! --------------------------------------
//! The frame and timing come from the published Q65 description and are
//! written here in our own words (no WSJT-X or other GPL source was read;
//! see `docs/PROVENANCE.md`):
//!
//! - 65-tone FSK. Tone 0 is the synchronising tone; data symbols 0..=63
//!   are sent on tones 1..=64.
//! - A transmission is 85 channel symbols: 63 carry the forward-error-
//!   corrected message and 22 are the tone-0 sync sequence, spread through
//!   the transmission.
//! - Messages are the ones shared with FT4/FT8/FST4/MSK144: a 77-bit
//!   payload (reused from [`ft8::message`]).
//! - Sub-modes A..E set the tone spacing: A = the symbol rate `1/T`, and
//!   each later letter doubles it (B = 2x, C = 4x, D = 8x, E = 16x).
//! - T/R periods 15, 30, 60, 120 and 300 s set the symbol length `T`
//!   (0.15, 0.30, 0.60, 1.333, 3.456 s); a transmission lasts `85 T`.
//!
//! What is **not** Q65 here (not in any usable published document)
//! -------------------------------------------------------------
//! The exact 22-symbol sync pattern, the Q-ary repeat-accumulate (QRA)
//! generator and its interleaver, and the CRC placement are defined only in
//! WSJT-X's source, which is GPL and was not read. Rather than guess them,
//! this crate uses its **own** stand-ins so the whole chain can be built
//! and tested end to end:
//!
//! - [`SYNC`] is our own 85/22 pattern (searched for low autocorrelation),
//!   not Q65's.
//! - The FEC is a Reed-Solomon `(63,15)` code over GF(64) ([`rs`]), the
//!   same symbol size and roughly the same dimension as Q65's documented
//!   `(63,13)` QRA code, with a 12-bit CRC ([`code`]). It is a decodable
//!   stand-in, **not** Q65's QRA code.
//!
//! So this receiver decodes signals made by its own encoder; it does
//! **not** interoperate with real Q65 transmissions. See `docs/cloud/q65.md`
//! for the honest status and the list of what is and is not done.
//!
//! `no_std`, no allocation (`libm` only). The large [`rx::Receiver`] is a
//! plain value a caller places in lent memory, as the other receivers are.
#![cfg_attr(not(test), no_std)]

pub mod code;
pub mod gf;
pub mod rs;
pub mod rx;

/// Re-export of the shared 77-bit message layer (FT4/FT8/FST4/Q65).
pub mod message {
    pub use ft8::message::{pack, unpack, Error, Msg, Unpacked};
}

/// Channel symbols in a Q65 transmission.
pub const SYMBOLS: usize = 85;
/// Symbols that carry the coded message (the rest are sync).
pub const DATA_SYMBOLS: usize = 63;
/// Sync (tone-0) symbols.
pub const SYNC_SYMBOLS: usize = 22;
/// Tones (0..=64); tone 0 is sync, data symbols use tones 1..=64.
pub const TONES: usize = 65;
/// Message symbols fed to the FEC (six bits each: 90 bits).
pub const MESSAGE_SYMBOLS: usize = 15;

/// Q65 sub-mode: how wide the tones are spaced.
///
/// The tone spacing is `2^index * symbol_rate`, so A is the narrowest
/// (spacing equal to the symbol rate `1/T`, the minimum for orthogonal
/// non-coherent FSK) and E the widest.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Submode {
    A,
    B,
    C,
    D,
    E,
}

impl Submode {
    /// 0 for A .. 4 for E.
    pub const fn index(self) -> u32 {
        match self {
            Submode::A => 0,
            Submode::B => 1,
            Submode::C => 2,
            Submode::D => 3,
            Submode::E => 4,
        }
    }

    /// Tone spacing as a multiple of the symbol rate: 1, 2, 4, 8 or 16.
    pub const fn spacing_mult(self) -> u32 {
        1u32 << self.index()
    }

    /// A..E from 0..=4.
    pub const fn from_index(i: i32) -> Option<Submode> {
        match i {
            0 => Some(Submode::A),
            1 => Some(Submode::B),
            2 => Some(Submode::C),
            3 => Some(Submode::D),
            4 => Some(Submode::E),
            _ => None,
        }
    }
}

/// Q65 T/R period, which sets the symbol length.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Period {
    S15,
    S30,
    S60,
    S120,
    S300,
}

impl Period {
    /// Symbol length in seconds (the published values).
    pub const fn symbol_s(self) -> f32 {
        match self {
            Period::S15 => 0.150,
            Period::S30 => 0.300,
            Period::S60 => 0.600,
            Period::S120 => 1.333,
            Period::S300 => 3.456,
        }
    }

    /// Symbol rate `1/T` in Hz (sub-mode A's tone spacing).
    pub const fn baud(self) -> f32 {
        1.0 / self.symbol_s()
    }

    /// Nominal transmission length, `85 * T` seconds.
    pub const fn tx_s(self) -> f32 {
        SYMBOLS as f32 * self.symbol_s()
    }

    /// The T/R period in seconds.
    pub const fn period_s(self) -> u32 {
        match self {
            Period::S15 => 15,
            Period::S30 => 30,
            Period::S60 => 60,
            Period::S120 => 120,
            Period::S300 => 300,
        }
    }
}

/// Tone spacing in Hz for a period and sub-mode.
pub fn tone_hz(period: Period, submode: Submode) -> f32 {
    period.baud() * submode.spacing_mult() as f32
}

/// Our own 85/22 sync pattern: 1 where the symbol is the tone-0 sync tone.
///
/// This is **not** Q65's sync sequence (that is not published); it was
/// searched for a low off-peak autocorrelation so the time offset can be
/// found. The tests check its 22 ones and side lobes.
pub const SYNC: [u8; SYMBOLS] = [
    0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 0,
    0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 0, 0, 1, 1, 1,
];

/// The channel positions of the 63 data symbols, in order (the non-sync
/// positions of [`SYNC`]).
pub const fn data_positions() -> [u8; DATA_SYMBOLS] {
    let mut out = [0u8; DATA_SYMBOLS];
    let mut n = 0;
    let mut i = 0;
    while i < SYMBOLS {
        if SYNC[i] == 0 && n < DATA_SYMBOLS {
            out[n] = i as u8;
            n += 1;
        }
        i += 1;
    }
    out
}

/// [`data_positions`], computed once.
pub const DATA_AT: [u8; DATA_SYMBOLS] = data_positions();

/// The 85 tone numbers of a coded message: 0 at each sync position, and
/// `value + 1` (1..=64) at each data position, where `data` holds the 63
/// code symbols (each 0..=63) in order.
pub fn tones(data: &[u8; DATA_SYMBOLS]) -> [u8; SYMBOLS] {
    let mut t = [0u8; SYMBOLS];
    for (&pos, &v) in DATA_AT.iter().zip(data) {
        t[pos as usize] = (v & 63) + 1;
    }
    t
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sync_has_22_ones_and_small_side_lobes() {
        assert_eq!(SYNC.iter().filter(|&&s| s == 1).count(), SYNC_SYMBOLS);
        let peak: u32 = SYNC.iter().map(|&s| s as u32).sum();
        assert_eq!(peak, SYNC_SYMBOLS as u32);
        for lag in 1..SYMBOLS {
            let c: u32 = (0..SYMBOLS - lag)
                .map(|i| (SYNC[i] & SYNC[i + lag]) as u32)
                .sum();
            // every off-peak overlap is well under the peak of 22
            assert!(c * 3 < peak, "lag {lag}: {c}");
        }
    }

    #[test]
    fn layout_counts_add_up() {
        assert_eq!(DATA_SYMBOLS + SYNC_SYMBOLS, SYMBOLS);
        assert_eq!(DATA_AT.len(), DATA_SYMBOLS);
        // every data position is a non-sync slot, all distinct and in range
        let mut seen = [false; SYMBOLS];
        for &p in DATA_AT.iter() {
            let p = p as usize;
            assert!(p < SYMBOLS && SYNC[p] == 0 && !seen[p]);
            seen[p] = true;
        }
    }

    #[test]
    fn spacing_doubles_per_submode() {
        assert_eq!(Submode::A.spacing_mult(), 1);
        assert_eq!(Submode::E.spacing_mult(), 16);
        // 30 s period, sub-mode A: spacing is the symbol rate 1/0.30 = 3.33 Hz
        let a = tone_hz(Period::S30, Submode::A);
        assert!((a - 3.3333).abs() < 0.01, "{a}");
        assert!((tone_hz(Period::S30, Submode::B) - 2.0 * a).abs() < 0.01);
        // 85 symbols at 0.30 s = 25.5 s transmission
        assert!((Period::S30.tx_s() - 25.5).abs() < 0.01);
    }

    #[test]
    fn tones_place_sync_and_data() {
        let mut data = [0u8; DATA_SYMBOLS];
        for (i, v) in data.iter_mut().enumerate() {
            *v = ((i * 7) & 63) as u8;
        }
        let t = tones(&data);
        for (i, &s) in SYNC.iter().enumerate() {
            if s == 1 {
                assert_eq!(t[i], 0);
            } else {
                assert!((1..=64).contains(&t[i]));
            }
        }
    }
}
