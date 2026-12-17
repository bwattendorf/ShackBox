//! HF weather fax (radiofax, WEFAX): a streaming receiver that hands over the
//! chart one line at a time, and an encoder that makes the audio of a chart.
//! No allocation, and the receiver never holds the picture.
//!
//! The signal, as an SSB receiver set 1.9 kHz below the published frequency
//! hears it (Australian Bureau of Meteorology, "Technical characteristics of
//! Voice and Fax HF transmissions"; NOAA "Worldwide Marine Radiofacsimile
//! Broadcast Schedules"; see docs/PROVENANCE.md):
//! - frequency modulation around 1900 Hz, black 400 Hz below (1500 Hz) and
//!   white 400 Hz above (2300 Hz); some stations use 425 Hz (`set_shift`);
//! - start signal: 5 s of black and white alternating at 300 Hz (IOC 576) or
//!   675 Hz (IOC 288);
//! - phasing: 30 s of lines, each white for the first 25 ms of 500 ms (5 %)
//!   and black for the rest; the white pulse marks where a line starts;
//! - the picture, line after line (120 lines a minute is usual; 60, 90 and
//!   240 also exist), each line starting with the same 5 % of white;
//! - stop signal: 5 s alternating at 450 Hz, then 10 s of black.
//!
//! A line of a chart sent with index of cooperation IOC has pi x IOC pixels
//! for square pixels (1810 for IOC 576, 905 for IOC 288; the IOC is the drum
//! diameter times the lines per unit length, so the line is pi x diameter
//! long). That relation is from memory of the usual description, not from
//! the WMO or ITU text itself.
//!
//! The receiver's lines cover the whole line period from the start of the
//! white pulse, so their first 5 % is the white margin the station sends.
#![cfg_attr(not(test), no_std)]

mod rx;
mod tx;

pub use rx::{Decoder, Event};
pub use tx::{Encoder, TxConfig};

/// Audio rate of the receiver.
pub const RX_RATE: u32 = 12_000;
/// The widest line the receiver gives (IOC 576).
pub const MAX_WIDTH: usize = 1810;
/// Frequency of the carrier (mid grey) in the receiver's audio.
pub const CENTRE_HZ: f32 = 1900.0;
/// Black to white, Hz (black 400 Hz below the centre, white 400 Hz above).
pub const SHIFT_HZ: f32 = 800.0;
/// Start tone for IOC 576.
pub const START_576_HZ: f32 = 300.0;
/// Start tone for IOC 288.
pub const START_288_HZ: f32 = 675.0;
/// Stop tone (both IOCs).
pub const STOP_HZ: f32 = 450.0;
/// Lines a minute the receiver accepts.
pub const LPM_MIN: u16 = 60;
pub const LPM_MAX: u16 = 240;

/// Pixels in a line of a chart sent with `ioc` (pi x IOC, rounded), at most
/// `MAX_WIDTH`.
pub fn ioc_width(ioc: u16) -> usize {
    let w = libm::round(core::f64::consts::PI * f64::from(ioc)) as usize;
    w.clamp(1, MAX_WIDTH)
}

/// The start tone that announces `ioc` (only 576 and 288 have one).
pub fn start_tone(ioc: u16) -> Option<f32> {
    match ioc {
        576 => Some(START_576_HZ),
        288 => Some(START_288_HZ),
        _ => None,
    }
}

/// Where the encoder gets its chart.
pub trait Picture {
    /// Fill `grey` (the encoder's width) with line `y`: 0 black, 255 white.
    fn line(&mut self, y: usize, grey: &mut [u8]);
}
