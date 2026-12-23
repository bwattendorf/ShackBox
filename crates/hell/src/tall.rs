//! Feld Hell at its full resolution: 14 slots a column, at 245 slots a
//! second (two slots to Hell's "pixel"; half-height pixels are what Rudolf
//! Hell's font uses for finer shapes, and what software that sends a 14 x 7
//! font puts on the air). The column rate is the same as the plain mode's
//! (17.5 a second); a column is two 7-slot columns of the ordinary receiver,
//! the lower half first.
//!
//! Where a column starts is not in the signal, and now there are 14 places
//! it can: [`TallDecoder::slip_one`] steps through all of them.

use crate::decoder::Decoder;
use crate::ROWS;

/// Slots in a tall column.
pub const TALL_ROWS: usize = 2 * ROWS;
/// Slots a second.
pub const SLOT_RATE: f32 = 245.0;

pub struct TallDecoder {
    dec: Decoder,
    /// The lower half waiting for the upper.
    low: Option<[u8; ROWS]>,
    /// Slips so far, 0..14.
    slips: usize,
    /// Drop the next half column (the pairing moved by one).
    drop_next: bool,
}

impl TallDecoder {
    /// `sample_rate` of 8000, 12000, 24000 or 48000 Hz; the tone at `tone_hz`.
    pub fn new(sample_rate: u32, tone_hz: f32) -> Self {
        TallDecoder {
            dec: Decoder::with_pixel_rate(sample_rate, tone_hz, SLOT_RATE),
            low: None,
            slips: 0,
            drop_next: false,
        }
    }

    /// Move the start of a column one slot later (14 slips come back round).
    pub fn slip_one(&mut self) {
        self.dec.slip_one();
        self.slips = (self.slips + 1) % TALL_ROWS;
        // After seven slips the inner receiver's columns are back where they
        // started, a half column late: swap which half is which.
        if self.slips == ROWS || self.slips == 0 {
            self.low = None;
            self.drop_next = !self.drop_next;
        }
    }

    pub fn signal_present(&self) -> bool {
        self.dec.signal_present()
    }

    /// Feed audio; each finished column goes to `out`, top slot first, 0
    /// (off) to 255 (on).
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(&[u8; TALL_ROWS])) {
        let (low, drop_next) = (&mut self.low, &mut self.drop_next);
        self.dec.push(x, &mut |half| {
            if core::mem::take(drop_next) {
                return;
            }
            match low.take() {
                None => *low = Some(*half),
                Some(l) => {
                    let mut col = [0u8; TALL_ROWS];
                    col[..ROWS].copy_from_slice(half);
                    col[ROWS..].copy_from_slice(&l);
                    out(&col);
                }
            }
        });
    }
}
