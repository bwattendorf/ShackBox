//! The radio's side of ShackBox's full-size HamClock web page
//! (`web/hamclock.html`, format in docs/HAMCLOCK_WEB.md).
//!
//! The radio keeps a small table of the stations its decoders place on the
//! map ([`spots`]), and answers the page's request with one JSON document
//! ([`feed`]): own position and grid, UTC, band, frequency and mode, the
//! stations, and solar data when it has any. The page draws the map, the
//! grey line and the panels itself, so the radio's screen stays free.
//!
//! Solar and geomagnetic data come from NOAA SWPC's public files
//! ([`solar`]): whoever fetches them (the radio over Wi-Fi if it ever can
//! do HTTPS, an ESP32 companion, or the browser itself) hands the bytes to
//! these readers. This crate has no network code.
//!
//! `no_std`, no allocation, no floating point. Output never holds half a
//! record at any buffer size.
#![cfg_attr(not(test), no_std)]

pub mod band;
pub mod bands;
pub mod fade;
pub mod hotspot;
mod jstr;
pub mod feed;
pub mod grid;
pub mod jscan;
pub mod num;
pub mod solar;
pub mod space;
pub mod spots;
pub mod time;
mod writer;

pub use writer::SliceWriter;
