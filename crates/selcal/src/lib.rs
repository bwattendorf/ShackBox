//! Airband SELCAL (SELective CALling) tone decoder for ShackBox.
//!
//! SELCAL alerts an aircraft crew that a ground station wants them: the
//! station sends a short burst of tones, two pulses of two tones each,
//! that spell the aircraft's four-character code. This crate listens to
//! the radio's AM receive audio and decodes those codes, with an alert
//! when a chosen code is heard. It is **receive only**: nothing here
//! transmits, keys a radio or connects anywhere.
//!
//! Two tone sets are supported ([`Alphabet`]): the original 16 tones
//! (SELCAL-16, designations A to S) and the 32 tones of the SELCAL 32
//! expansion (SELCAL-32, adding T to Z and the digits 1 to 9).
//!
//! The format and every tone frequency are from ICAO Annex 10 Volume III
//! (and its Amendment 91 for the expansion); see [`tables`] and
//! docs/PROVENANCE.md. No decoder's source code was read or copied.
//!
//! Airband listening is not allowed everywhere: it is fine in the US, an
//! offence in the UK (Wireless Telegraphy Act 2006 s.48) and Germany, and
//! Japan forbids divulging or using what is heard (the same note as
//! ACARS). The firmware must say so.
//!
//! `no_std`, no allocation; floating point (f32) inside, none across the
//! C interface.
#![cfg_attr(not(test), no_std)]

pub mod detect;
pub mod tables;

pub use detect::{Decode, Decoder, Params, Stats, CODE_LEN};
pub use tables::{Alphabet, DESIGNATIONS, FREQ_CHZ};
