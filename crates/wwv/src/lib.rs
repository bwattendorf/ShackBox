//! WWV/WWVH 100 Hz time-code receiver for ShackBox.
//!
//! WWV (Fort Collins) and WWVH (Hawaii) broadcast a UTC time code on a
//! 100 Hz subcarrier of their AM signal. One bit a second, a 60-second
//! frame, BCD; a receiver that locks to it gets the full UTC date and time,
//! the daylight-saving flags, a leap-second warning and the UT1 - UTC
//! correction, so the radio's clock can be set or checked with no GPS and
//! no internet.
//!
//! - [`code`]: the frame layout and the BCD decode (pure logic).
//! - [`tone`]: the 100 Hz subcarrier envelope from AM audio.
//! - [`rx`]: the receiver that ties them together and emits [`rx::Decode`]s.
//!
//! Source: NIST Special Publication 432, *NIST Time and Frequency Services*
//! (public domain); see [`code`]. Written from the publication, no other
//! decoder's code read. Receive only: nothing here transmits or keys a
//! radio. `no_std`, no allocation; `f32` inside, never across the C
//! boundary (the FFI passes integers and pointers only).
#![cfg_attr(not(test), no_std)]

pub mod code;
pub mod rx;
pub mod soft;
pub mod tone;

pub use code::{decode_frame, doy_to_date, is_leap, Sym, TimeCode, FRAME_LEN};
pub use rx::{Decode, Receiver};
