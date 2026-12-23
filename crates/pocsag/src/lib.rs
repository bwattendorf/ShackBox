//! POCSAG paging receive for ShackBox (ITU-R M.584).
//!
//! POCSAG is two-level FSK (about +-4.5 kHz) at 512, 1200 or 2400 bit/s,
//! so the radio's ordinary FM discriminator carries it. A transmission is
//! a preamble of alternating bits, then batches: a synchronisation
//! codeword and sixteen 32-bit codewords in eight frames of two. Each
//! codeword is a BCH(31,21) code plus an even parity bit. An address
//! codeword (first bit 0) carries 18 bits of the pager's address (the
//! frame it sits in gives the low 3 bits) and 2 function bits; message
//! codewords (first bit 1) carry 20 bits of numeric (4-bit) or
//! alphanumeric (7-bit) text.
//!
//! - [`bch`]: encoding, syndromes, correction of up to two bit errors.
//! - [`demod`]: discriminator samples to bits (DC removal, bit clock from
//!   the transitions).
//! - [`proto`]: bits to messages (sync in either polarity, batches,
//!   addresses, text).
//! - [`Receiver`]: both together, for one bit rate.
//!
//! Receive only: nothing here transmits. `no_std`, no allocation, no
//! floating point.
#![cfg_attr(not(test), no_std)]

pub mod bch;
pub mod demod;
pub mod proto;

pub use proto::{Kind, Message};

/// One bit rate's demodulator and decoder.
pub struct Receiver {
    demod: demod::Demod,
    proto: proto::Decoder,
}

impl Receiver {
    /// Discriminator samples at `rate` Hz for POCSAG at `baud` (512, 1200
    /// or 2400; 8 to 100 samples a bit). `None` if refused.
    pub fn new(rate: u32, baud: u32) -> Option<Self> {
        if !matches!(baud, 512 | 1200 | 2400) {
            return None;
        }
        Some(Receiver {
            demod: demod::Demod::new(rate, baud)?,
            proto: proto::Decoder::new(),
        })
    }

    /// Start again (messages waiting are dropped).
    pub fn reset(&mut self) {
        self.demod.reset();
        self.proto = proto::Decoder::new();
    }

    /// Discriminator samples in (signed 16-bit, any scale, either polarity).
    pub fn push(&mut self, x: &[i16]) {
        for &s in x {
            if let Some(b) = self.demod.push(s) {
                self.proto.push(b);
            }
        }
    }

    /// The decoder (counts, messages waiting).
    pub fn decoder(&self) -> &proto::Decoder {
        &self.proto
    }

    /// The oldest complete message, taken off the queue.
    pub fn read(&mut self) -> Option<Message> {
        self.proto.read()
    }

    /// End of transmission (squelch closed): finish a message in progress.
    pub fn flush(&mut self) {
        self.proto.flush();
    }
}
