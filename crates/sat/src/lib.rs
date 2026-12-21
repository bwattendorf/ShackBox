//! Satellite tracking for ShackBox, receive side: two-line element sets,
//! SGP4 orbit propagation, look angles from a GPS position, pass
//! prediction, sky-plot tracks and Doppler-corrected receive frequency.
//!
//! `no_std`, no allocation. Nothing here transmits or tunes the radio: it
//! says where the satellite is and what frequency to listen on; the
//! firmware decides what to do with that.
#![cfg_attr(not(test), no_std)]

pub mod birds;
pub mod deep;
pub mod look;
pub mod pass;
pub mod sgp4;
pub mod time;
pub mod tle;
pub mod uplink;

pub use look::{Look, Observer};
pub use pass::Pass;
pub use sgp4::{Error, Sgp4, State};
pub use tle::{CardFile, Entry, Tle, TleError};
pub use uplink::{Freqs, PlanError, Planner, Transponder};
