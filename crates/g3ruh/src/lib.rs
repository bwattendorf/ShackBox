//! 9600 baud G3RUH FSK packet for ShackBox (receive, and a library-only modulator).
//!
//! G3RUH's 9600 baud packet: the TNC's NRZI bits are scrambled with the
//! polynomial 1 + x^12 + x^17, low-pass filtered and sent as direct FM,
//! so the receiver's FM discriminator gives back the shaped baseband.
//! This crate takes those discriminator samples:
//!
//! - [`slicer`]: DC removal, a low-pass, and a data slicer with Gardner
//!   clock recovery and cubic interpolation, for any rate of 2.5 points
//!   a symbol or more. Shared with other direct-FM data (AIS).
//! - [`scramble`]: the G3RUH scrambler and descrambler, NRZI.
//! - [`rx`]: discriminator in, AX.25 frames out (through `aprs::hdlc`).
//! - [`tx`]: an AX.25 frame out as direct-FM frequency samples (library
//!   only: nothing keys).
//!
//! **It needs a wide discriminator.** Open705's FM path gives the
//! discriminator at 24 kHz through the narrow FM filter: 2.5 points a
//! symbol is enough for this slicer on paper, but the receiver's IF
//! filter must pass about +-7 kHz (deviation 3 kHz plus the 4.8 kHz
//! baseband) and the DSP has to deliver it unfiltered; that is DSP work
//! not done yet. Nothing here transmits: [`tx`] only makes samples.
#![cfg_attr(not(test), no_std)]

pub mod rx;
pub mod scramble;
pub mod slicer;
pub mod tx;

/// G3RUH's bit rate, per second.
pub const BAUD: u32 = 9600;
