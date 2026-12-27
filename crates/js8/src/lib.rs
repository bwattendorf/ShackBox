//! JS8 for ShackBox, ported from JS8Core (MIT).
//!
//! JS8 is 8-FSK in timed slots: 79 symbols, three 7-symbol Costas sync
//! blocks at symbols 0, 36 and 72, 29 symbols of LDPC parity after the
//! first block and 29 of message after the second. Each symbol carries
//! three code bits as the tone number (no Gray code). The code is
//! LDPC(174,87): 72 message bits (twelve 6-bit characters), the 3-bit frame
//! type (first, last, fast data) and a 12-bit CRC.
//!
//! - this module: the submodes and their timing.
//! - [`code`]: CRC-12, the generator, the 79 tones of a frame.
//! - [`ldpc`]: belief-propagation decoding.
//! - [`fft`]: the mixed-radix transform the receiver uses.
//! - [`rx`]: the receiver, in buffers the caller lends.
//! - [`tx`]: an audio generator for a frame's tones (library and tests;
//!   nothing here keys a radio).
//! - [`varicode`], [`jsc`], [`message`]: the message layer (heartbeat, CQ,
//!   directed commands, compound calls, groups, Huffman and JSC text) and
//!   [`assemble`]: joining a message's frames.
//! - [`inbox`]: store-and-forward notes and the one-hop relay (MSG,
//!   MSG TO:, QUERY MSGS, `>`), with one card file.
//!
//! The protocol constants, tables and the message-layer rules are from
//! JS8Core (github.com/JS8Call-improved/JS8Core, MIT, commit 3d9fc41), whose
//! copyright notices are in `LICENSE-js8core`; see docs/PROVENANCE.md. The
//! receiver's method is ShackBox's own (the shape of `crates/ft8`'s).
//!
//! `no_std`, no allocation.
#![cfg_attr(not(test), no_std)]

pub mod assemble;
pub mod code;
pub mod fft;
pub mod inbox;
pub mod jsc;
pub mod ldpc;
pub mod message;
pub mod osd;
pub mod rx;
pub mod tables;
pub mod text;
pub mod tx;
pub mod varicode;

/// Sample rate of the modem, Hz.
pub const SAMPLE_RATE: u32 = 12_000;
/// Channel symbols in a frame.
pub const SYMBOLS: usize = 79;
/// Start of each Costas block.
pub const SYNC_AT: [usize; 3] = [0, 36, 72];
/// First symbol of the parity bits and of the message bits.
pub const PARITY_AT: usize = 7;
pub const DATA_AT: usize = 43;

/// The JS8 speeds.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Submode {
    /// JS8 A: 15 s slots, 6.25 baud, 50 Hz wide.
    Normal,
    /// JS8 B: 10 s slots, 10 baud, 80 Hz.
    Fast,
    /// JS8 C: 6 s slots, 20 baud, 160 Hz. JS8Core's library no longer
    /// decodes it; its parameters are from JS8Core's decoder test.
    Turbo,
    /// JS8 E: 30 s slots, 3.125 baud, 25 Hz.
    Slow,
    /// JS8 I ("Ultra", JS8 40): 4 s slots, 31.25 baud, 250 Hz. As Turbo,
    /// from JS8Core's decoder test only.
    Ultra,
}

/// The original Costas array (Normal), the same in all three blocks.
pub const COSTAS_ORIGINAL: [[u8; 7]; 3] = [
    [4, 2, 5, 6, 1, 3, 0],
    [4, 2, 5, 6, 1, 3, 0],
    [4, 2, 5, 6, 1, 3, 0],
];
/// The modified Costas arrays (every other submode), one per block.
pub const COSTAS_MODIFIED: [[u8; 7]; 3] = [
    [0, 6, 2, 3, 5, 4, 1],
    [1, 5, 0, 2, 3, 6, 4],
    [2, 5, 0, 6, 4, 1, 3],
];

impl Submode {
    pub const ALL: [Submode; 5] = [
        Submode::Normal,
        Submode::Fast,
        Submode::Turbo,
        Submode::Slow,
        Submode::Ultra,
    ];

    /// Samples (12 kHz) in one symbol; the tones are `12000 / sym` Hz apart.
    pub const fn symbol_samples(self) -> usize {
        match self {
            Submode::Normal => 1920,
            Submode::Fast => 1200,
            Submode::Turbo => 600,
            Submode::Slow => 3840,
            Submode::Ultra => 384,
        }
    }

    /// Slot length, seconds (a slot starts on a multiple of it, UTC).
    pub const fn slot_seconds(self) -> u32 {
        match self {
            Submode::Normal => 15,
            Submode::Fast => 10,
            Submode::Turbo => 6,
            Submode::Slow => 30,
            Submode::Ultra => 4,
        }
    }

    /// How far into its slot a transmission starts, milliseconds.
    pub const fn start_ms(self) -> u32 {
        match self {
            Submode::Normal | Submode::Slow => 500,
            Submode::Fast => 200,
            Submode::Turbo | Submode::Ultra => 100,
        }
    }

    /// The Costas blocks this submode sends.
    pub const fn costas(self) -> &'static [[u8; 7]; 3] {
        match self {
            Submode::Normal => &COSTAS_ORIGINAL,
            _ => &COSTAS_MODIFIED,
        }
    }

    /// Tone spacing (the symbol rate), millihertz.
    pub const fn tone_mhz(self) -> u32 {
        SAMPLE_RATE * 1000 / self.symbol_samples() as u32
    }

    /// Samples in a slot.
    pub const fn slot_samples(self) -> usize {
        self.slot_seconds() as usize * SAMPLE_RATE as usize
    }

    /// Does this submode send text as "fast data" (JSC only, frame type bit
    /// 4)? Every submode but Normal does (JS8Core's `build_message_frames`).
    pub const fn fast_data(self) -> bool {
        !matches!(self, Submode::Normal)
    }

    /// A short name.
    pub const fn name(self) -> &'static str {
        match self {
            Submode::Normal => "Normal",
            Submode::Fast => "Fast",
            Submode::Turbo => "Turbo",
            Submode::Slow => "Slow",
            Submode::Ultra => "Ultra",
        }
    }
}
