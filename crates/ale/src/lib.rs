//! 2G ALE (Automatic Link Establishment) receive for ShackBox.
//!
//! MIL-STD-188-141 Appendix A, the same waveform as the public Federal
//! Standard FED-STD-1045A: an 8-ary FSK signal, eight tones 750..2500 Hz
//! spaced 250 Hz, each 8 ms (125 symbols a second, three bits a tone,
//! 375 bit/s). An ALE word is 24 bits (a 3-bit preamble naming the word
//! type, then three 7-bit characters); each half is extended-Golay (24,12)
//! coded, the 48 bits are interleaved with one stuff bit into 49 bits, and
//! the 49-bit word is sent three times for a bit-by-bit 2-of-3 majority
//! vote. One word is 49 tones = 392 ms.
//!
//! This crate is the receiver only: nothing transmits. A test-only
//! modulator in the crate's tests makes the audio the tests decode.
//!
//! - [`golay`]: the extended Golay (24,12,8) code.
//! - [`word`]: the 24-bit word, its preamble types and characters.
//! - [`code`]: a word to and from its 49 tribit tones (Golay, interleave,
//!   stuff bit, triple redundancy, the majority vote).
//! - [`demod`]: 8-FSK audio to tribit tone values.
//! - [`frame`]: the word stream to call addresses, soundings and a
//!   heard-stations list.
//! - [`rx`]: the whole chain, [`rx::Receiver`].
//!
//! `no_std`, no allocation; `f32`/`libm` inside, never across a C interface.
#![cfg_attr(not(test), no_std)]

pub mod code;
pub mod demod;
pub mod frame;
pub mod golay;
pub mod rx;
pub mod word;

pub use frame::Heard;
pub use rx::Receiver;
pub use word::{Word, WordType};
