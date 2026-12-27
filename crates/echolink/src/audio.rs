//! GSM 06.10 audio packetisation for the EchoLink RTP payload.
//!
//! The RTP payload (after the 12-byte header, [`crate::rtp`]) is a whole
//! number of 33-byte GSM 06.10 full-rate frames ([`gsm610::FRAME_BYTES`]),
//! each 20 ms of 8000 Hz audio. EchoLink commonly sends several frames per
//! datagram; a frequently-observed count is four (80 ms, timestamp step
//! 640). That count is a convention, not a published fact, so it is a
//! caller choice ([`DEFAULT_FRAMES_PER_PACKET`]) and the reader accepts any
//! whole number of frames.
//!
//! This module only groups and splits frames; the codec itself is
//! `gsm610`. Nothing here connects to a network.

pub use gsm610::FRAME_BYTES;

/// How many 20 ms frames EchoLink commonly puts in one datagram.
pub const DEFAULT_FRAMES_PER_PACKET: usize = 4;

/// The timestamp step for one frame (160 samples at 8000 Hz).
pub const FRAME_TS: u32 = 160;

/// How many whole GSM frames an RTP payload holds (trailing odd bytes are
/// not counted).
pub fn frame_count(payload: &[u8]) -> usize {
    payload.len() / FRAME_BYTES
}

/// Whether the payload is a whole number of GSM frames with none left over.
pub fn is_whole(payload: &[u8]) -> bool {
    !payload.is_empty() && payload.len().is_multiple_of(FRAME_BYTES)
}

/// Borrow the `i`-th 33-byte GSM frame of a payload, or `None` if there is
/// no such whole frame.
pub fn frame_at(payload: &[u8], i: usize) -> Option<&[u8; FRAME_BYTES]> {
    let start = i.checked_mul(FRAME_BYTES)?;
    let end = start.checked_add(FRAME_BYTES)?;
    let slice = payload.get(start..end)?;
    slice.try_into().ok()
}

/// Build an RTP payload by concatenating `frames` (each a packed 33-byte GSM
/// frame) into `out`, returning the byte length written. Fails if `out`
/// cannot hold them.
pub fn pack(out: &mut [u8], frames: &[[u8; FRAME_BYTES]]) -> Result<usize, PackError> {
    let total = frames.len() * FRAME_BYTES;
    if out.len() < total {
        return Err(PackError::OutputTooSmall);
    }
    for (i, f) in frames.iter().enumerate() {
        let start = i * FRAME_BYTES;
        if let Some(dst) = out.get_mut(start..start + FRAME_BYTES) {
            dst.copy_from_slice(f);
        }
    }
    Ok(total)
}

/// Why [`pack`] failed.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PackError {
    /// The output slice is too small.
    OutputTooSmall,
}
