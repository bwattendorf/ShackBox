//! dPMR receive for ShackBox (ETSI TS 102 658 V2.3.1, TS 102 490 V1.8.1).
//!
//! 4FSK at 2400 symbols/s, +-1050 and +-350 Hz, from the radio's FM
//! discriminator (24 kHz, 5 units a Hz, as Open705's SHARC sends it). The
//! receiver finds the frame syncs (FS1 header, FS2 superframe, FS3 end,
//! FS4 packet header), reads the channel code, decodes the header (MI),
//! the control channel (CCH) of each payload frame and the END frame with
//! their CRC, Hamming FEC, interleaving and scrambling, and hands out each
//! frame's four 72-bit TCH blocks as received: the voice (AMBE+2 with its
//! own FEC) is for a vocoder, which this crate does not have.
//!
//! Receive only: nothing here builds a transmission.
#![no_std]

pub mod coding;
pub mod fields;
pub mod rx;

pub use fields::{Cch, End, Header};
pub use rx::{Event, HeaderKind, Receiver};

/// Discriminator sample rate.
pub const RATE: u32 = 24_000;
/// Symbol rate.
pub const BAUD: u32 = 2_400;
/// Samples a symbol.
pub const SPS: usize = 10;
/// Discriminator units per Hz.
pub const UNITS_PER_HZ: i32 = 5;

/// Frame Sync 1 (48 bits): header frames.
pub const FS1: u64 = 0x57FF_5F75_D577;
/// Frame Sync 2 (24 bits): payload frames 1 and 3.
pub const FS2: u32 = 0x5F_F77D;
/// Frame Sync 3 (24 bits): end frame.
pub const FS3: u32 = 0x7D_DFF5;
/// Frame Sync 4 (48 bits): packet data header (symbol-wise complement of
/// FS1).
pub const FS4: u64 = 0xFD55_F5DF_7FDD;
/// Preamble byte, repeated at least 9 times.
pub const PREAMBLE: u8 = 0x5F;

/// The 64 channel codes (24 bits each), TS 102 658 table 6.1.
pub const CHANNEL_CODES: [u32; 64] = [
    0x575F77, 0x577577, 0x57DD75, 0x57F775, 0x55577D, 0x557D7D, 0x55D57F, 0x55FF7F, 0x5F555F,
    0x5F7F5F, 0x5FD75D, 0x5FFD5D, 0x5D5D55, 0x5D7755, 0x5DDF57, 0x5DF557, 0x775DD7, 0x7777D7,
    0x77DFD5, 0x77F5D5, 0x7555DD, 0x757FDD, 0x75D7DF, 0x75FDDF, 0x7F57FF, 0x7F7DFF, 0x7FD5FD,
    0x7FFFFD, 0x7D5FF5, 0x7D75F5, 0x7DDDF7, 0x7DF7F7, 0xD755F7, 0xD77FF7, 0xD7D7F5, 0xD7FDF5,
    0xD55DFD, 0xD577FD, 0xD5DFFF, 0xD5F5FF, 0xDF5FDF, 0xDF75DF, 0xDFDDDD, 0xDFF7DD, 0xDD57D5,
    0xDD7DD5, 0xDDD5D7, 0xDDFFD7, 0xF75757, 0xF77D57, 0xF7D555, 0xF7FF55, 0xF55F5D, 0xF5755D,
    0xF5DD5F, 0xF5F75F, 0xFF5D7F, 0xFF777F, 0xFFDF7D, 0xFFF57D, 0xFD5575, 0xFD7F75, 0xFDD777,
    0xFDFD77,
];

/// Dibit (bit 1 first) to symbol level: 01 +3, 00 +1, 10 -1, 11 -3
/// (TS 102 490 table 12.1).
pub const fn dibit_to_symbol(d: u8) -> i8 {
    match d & 3 {
        0b01 => 3,
        0b00 => 1,
        0b10 => -1,
        _ => -3,
    }
}

/// Symbol level (nearest of -3, -1, 1, 3) to its dibit.
pub const fn symbol_to_dibit(s: i8) -> u8 {
    if s >= 2 {
        0b01
    } else if s >= 0 {
        0b00
    } else if s >= -2 {
        0b10
    } else {
        0b11
    }
}

/// The symbols of the first `nbits` bits of `v` (most significant first).
pub fn pattern_symbols(v: u64, nbits: u32, out: &mut [i8]) {
    let n = (nbits / 2) as usize;
    for (i, o) in out.iter_mut().enumerate().take(n) {
        let shift = nbits - 2 - 2 * i as u32;
        *o = dibit_to_symbol(((v >> shift) & 3) as u8);
    }
}

/// Channel code number from the channel centre frequency (TS 102 658
/// clause 6.1.5.1): 64 x the fractional part of f / 0.4 MHz on a 12.5 kHz
/// raster, less 0.5 on a 6.25 kHz raster. `None` if the frequency is not
/// on that raster.
pub fn channel_code_for(freq_hz: u64, raster_6k25: bool) -> Option<u8> {
    let r = (freq_hz % 400_000) * 64;
    let v = if raster_6k25 {
        r.checked_sub(200_000)?
    } else {
        r
    };
    if v % 400_000 != 0 {
        return None;
    }
    u8::try_from(v / 400_000).ok().filter(|&c| c < 64)
}
