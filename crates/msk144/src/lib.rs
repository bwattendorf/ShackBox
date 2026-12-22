//! MSK144 (meteor scatter) for ShackBox.
//!
//! `no_std`, no allocation. Nothing here transmits: the modulator only
//! builds audio samples; the receiver only reads them.
//!
//! Written from the PUBLISHED protocol description (S. Franke K9AN and
//! J. Taylor K1JT, "The MSK144 Protocol for Meteor-Scatter Communication",
//! QEX September/October 2017), not from WSJT-X or any other GPL source.
//! The paper describes, and this crate implements, the physical layer:
//! continuous-phase MSK (OQPSK, half-sine 1 ms pulses) at 2000 baud, a
//! 1500 Hz carrier (tones 1000 and 2000 Hz), the 144-bit frame
//! `{S8, D48, S8, D80}` sent as a sequence of identical frames, a 72-bit
//! message, an 8-bit CRC and a (128,80) LDPC code, and a receiver that
//! finds short pings in a slot and coherently averages up to seven frames.
//!
//! The paper does NOT publish the LDPC parity-check matrix or the S8 sync
//! word (it points to WSJT-X, which is GPL and was not read). So the LDPC
//! matrix here ([`tables`], built by `gen_ldpc.py`) and the [`SYNC`] word
//! are OUR OWN, chosen to meet the paper's stated properties (a 48x128
//! matrix, three 1s per column and eight per row). The crate is therefore
//! self-consistent (its own encoder and decoder round-trip) but is NOT
//! bit-compatible with WSJT-X, and nothing here was tested against a real
//! MSK144 signal. See `docs/PROVENANCE.md`.
#![cfg_attr(not(test), no_std)]

pub mod crc;
pub mod ldpc;
pub mod message;
pub mod modulator;
pub mod rx;
pub mod tables;

/// Audio sample rate the receiver works at, and the modulator's default, Hz.
pub const FS_HZ: u32 = 12_000;
/// Keying rate, baud (bits per second).
pub const BAUD: u32 = 2_000;
/// Carrier frequency, Hz (upper-sideband audio). Tones at 1000 and 2000 Hz.
pub const CARRIER_HZ: f32 = 1_500.0;
/// Samples per bit at [`FS_HZ`] (12000 / 2000).
pub const SPB: usize = (FS_HZ / BAUD) as usize;

/// Message information bits packed from two calls and a grid or report.
pub const MSG_BITS: usize = 72;
/// CRC bits appended to the message.
pub const CRC_BITS: usize = 8;
/// Information bits fed to the code (message + CRC).
pub const INFO_BITS: usize = MSG_BITS + CRC_BITS; // 80
/// Codeword bits out of the LDPC code.
pub const CODE_BITS: usize = tables::N; // 128
/// Bits in one transmitted frame: two 8-bit sync words plus the 128 code bits.
pub const FRAME_BITS: usize = 2 * SYNC.len() + CODE_BITS; // 144
/// Audio samples in one frame at [`FS_HZ`].
pub const FRAME_SAMPLES: usize = FRAME_BITS * SPB; // 864

/// Our own 8-bit sync word S8 (the paper does not publish WSJT-X's).
/// Used for both sync positions in the frame.
pub const SYNC: [u8; 8] = [1, 1, 1, 0, 0, 1, 0, 1];

/// Lay out a frame's 144 bits from a 128-bit codeword as `{S8, D48, S8, D80}`
/// (D48 = the first 48 code bits, D80 = the last 80), per the paper.
pub fn frame_bits(code: &[u8; CODE_BITS]) -> [u8; FRAME_BITS] {
    let mut f = [0u8; FRAME_BITS];
    let mut i = 0;
    for &b in SYNC.iter() {
        f[i] = b;
        i += 1;
    }
    for &b in code.iter().take(48) {
        f[i] = b;
        i += 1;
    }
    for &b in SYNC.iter() {
        f[i] = b;
        i += 1;
    }
    for &b in code.iter().skip(48) {
        f[i] = b;
        i += 1;
    }
    f
}

/// Recover the 128 code bits from a frame's 144 bits (inverse of
/// [`frame_bits`]); the sync positions are dropped.
pub fn code_from_frame(frame: &[u8; FRAME_BITS]) -> [u8; CODE_BITS] {
    let mut c = [0u8; CODE_BITS];
    // D48: frame bits 8..56, D80: frame bits 64..144.
    for (o, &b) in c.iter_mut().zip(frame.iter().skip(SYNC.len()).take(48)) {
        *o = b;
    }
    for (o, &b) in c
        .iter_mut()
        .skip(48)
        .zip(frame.iter().skip(2 * SYNC.len() + 48))
    {
        *o = b;
    }
    c
}

/// Encode message text into the 128-bit codeword, or `None` if the text
/// cannot be packed into a 72-bit message (see [`message::pack`]).
pub fn encode(text: &str) -> Option<[u8; CODE_BITS]> {
    let msg = message::pack(text)?;
    let info = crc::append(&msg);
    Some(ldpc::encode(&info))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn frame_layout_round_trips() {
        let mut code = [0u8; CODE_BITS];
        for (i, b) in code.iter_mut().enumerate() {
            *b = ((i * 7 + 3) % 2) as u8;
        }
        let f = frame_bits(&code);
        assert_eq!(f.len(), 144);
        // sync words in place
        assert_eq!(&f[..8], &SYNC);
        assert_eq!(&f[56..64], &SYNC);
        assert_eq!(code_from_frame(&f), code);
    }

    #[test]
    fn constants_are_consistent() {
        assert_eq!(SPB, 6);
        assert_eq!(FRAME_BITS, 144);
        assert_eq!(FRAME_SAMPLES, 864);
        assert_eq!(INFO_BITS, tables::K);
        assert_eq!(CODE_BITS, 128);
    }

    #[test]
    fn encode_text_gives_a_valid_codeword() {
        let code = encode("CQ K1ABC FN42").expect("packable");
        // every LDPC parity check is satisfied
        assert!(ldpc::parity_ok(&code));
    }
}
