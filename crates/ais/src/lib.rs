//! AIS (Automatic Identification System, ITU-R M.1371) receive for
//! ShackBox.
//!
//! Ships send short bursts on 161.975 MHz (channel A, 87B) and 162.025 MHz
//! (B, 88B): GMSK at 9600 bit/s (BT 0.4, deviation 2.4 kHz) carrying
//! NRZI-coded HDLC frames (training sequence, flag, data, CRC, flag) with
//! bit stuffing. The radio's FM discriminator gives back the data.
//!
//! - [`rx`]: discriminator in, messages out (four fixed bit timings
//!   decoded side by side; whichever passes the CRC is kept).
//! - [`msg`]: message fields (types 1, 2, 3, 5, 18, 24) and NMEA
//!   `!AIVDM` sentences for chart programs.
//!
//! Receive only (ships' channels; amateurs never transmit here). Like
//! 9600 baud packet it needs a wide discriminator (a 25 kHz channel) from
//! DSP work before it can run on the radio, and one receiver hears one
//! channel at a time.
#![cfg_attr(not(test), no_std)]

pub mod msg;
pub mod rx;

/// AIS bit rate.
pub const BAUD: u32 = 9600;
