//! The launch block's TUNE record with a receiver in it.
//!
//! docs/APP_PLATFORM_PLAN.md section 6 has u32 hz, u8 mode, u8 filter, u8
//! data-mode: 7 bytes. The receiver goes last, as byte 8. Each record
//! carries its length, so an old reader that takes the first 7 bytes still
//! works, and an old 7-byte record means the main receiver.

use crate::{Desc, RxId, RX_MAIN};

/// Bytes in the record as planned before.
pub const LEN_V1: usize = 7;
/// Bytes with the receiver.
pub const LEN: usize = 8;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TuneRec {
    pub hz: u32,
    pub mode: u8,
    pub filter: u8,
    pub data: u8,
    pub rx: RxId,
}

impl TuneRec {
    /// Little-endian, as the ARM stores it.
    pub fn encode(&self) -> [u8; LEN] {
        let [a, b, c, d] = self.hz.to_le_bytes();
        [a, b, c, d, self.mode, self.filter, self.data, self.rx.0]
    }

    /// `None` when it is too short. Bytes past the ones known here are left
    /// alone for a later version.
    pub fn decode(b: &[u8]) -> Option<Self> {
        let [h0, h1, h2, h3, mode, filter, data, rest @ ..] = b else {
            return None;
        };
        Some(TuneRec {
            hz: u32::from_le_bytes([*h0, *h1, *h2, *h3]),
            mode: *mode,
            filter: *filter,
            data: *data,
            rx: rest.first().map_or(RX_MAIN, |&r| RxId(r)),
        })
    }

    /// Can this radio do it? A record for a receiver it does not have, or a
    /// frequency it cannot hear, is ignored whole: tuning Main instead would
    /// move the wrong one.
    pub fn fits(&self, desc: &Desc) -> bool {
        usize::from(self.rx.0) < desc.count() && desc.can_tune(self.hz)
    }
}
