//! The data side of ShackBox's WEATHER page (and the CLOCK page's solar
//! panel): readers for the US National Weather Service API's answers,
//! Open-Meteo's and MET Norway's forecast answers (global, for outside
//! the US; see [`openmeteo`] and [`metno`]) and NOAA SWPC's space-weather
//! files, display units, a
//! fixed-layout cache record for the SD card, the "why is there no data"
//! reason, and a fetch planner that says what to ask for next and when.
//!
//! This crate has no network code. The firmware does the HTTPS request
//! (with [`request::USER_AGENT`] and nothing that names the operator),
//! hands the whole answer's bytes in, and tells the planner how it went.
//!
//! `no_std`, no allocation. Every reader takes untrusted bytes: bad, cut
//! or huge input gives an error, never a panic, and strings are cut to
//! fixed sizes. JSON is walked with the `hamclock` crate's bounded reader
//! (no recursion, nesting limited); SWPC's Kp, flux and A readers are the
//! `hamclock` crate's, reused here.
#![cfg_attr(not(test), no_std)]

pub mod alerts;
pub mod cache;
pub mod fetch;
pub mod http;
pub mod jsonr;
pub mod metno;
pub mod nws;
pub mod openmeteo;
pub mod plan;
pub mod request;
pub mod store;
pub mod swpc;
pub mod text;
pub mod time;
pub mod units;
pub mod why;

pub use store::Weather;
