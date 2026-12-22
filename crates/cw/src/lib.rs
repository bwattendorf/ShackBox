//! CW for ShackBox: Morse tables, a text keyer and an adaptive decoder.
//!
//! - [`morse`]: characters and prosigns to dots and dashes, and back.
//! - [`keyer`]: queued text to key-down/key-up at a tick rate you choose,
//!   with WPM, Farnsworth spacing and weight. On the radio the ARM switches
//!   Open705's CW key line from this; `tx.c` already shapes the keying
//!   (5 ms raised cosine), so the keyer only does timing.
//! - [`decoder`]: CW audio (the SSB/CW audio tap) to text, with an adaptive
//!   threshold and speed tracking.
//! - [`matched`]: an alternative CW decoder that integrates the complex
//!   baseband coherently over a dot (a matched filter) with its own
//!   symbol-timing recovery, for better weak-signal copy.
//! - [`keyin`]: a key's on/off state (straight key or paddle keyer) to text.
//! - [`paddle`]: dit/dah paddle contacts to a tone on/off (iambic A/B,
//!   ultimatic, non-squeeze, straight key), for the trainer's sidetone.
//! - [`sidetone`]: text to keyed sine audio for the speaker only (the
//!   start-up greeting); never a key line or PTT.
//!
//! `no_std`, no allocation; everything is tested on a PC with `cargo test`.
#![cfg_attr(not(test), no_std)]

pub mod decoder;
pub mod keyer;
pub mod matched;
pub mod keyin;
pub mod morse;
pub mod paddle;
pub mod sidetone;

/// Length of a dit, seconds, at `wpm` words a minute ("PARIS" timing).
pub fn dit_seconds(wpm: f32) -> f32 {
    1.2 / wpm
}
