//! PSKReporter spotting for ShackBox.
//!
//! ShackBox's own decoders (FT8, FT4, WSPR, JT65, JT9, PSK, the CW
//! skimmer, Olivia, RTTY, Scout's band scans) hear stations; this crate
//! turns what they hear into reception reports for PSKReporter, the way a
//! receiving station reports, and leaves sending to the firmware (one UDP
//! datagram to `report.pskreporter.info` port 4739 at a time).
//!
//! The format and the rules come only from PSKReporter's own developer
//! page (<https://pskreporter.info/pskdev.html>, read 2026-12-20); see
//! `docs/cloud/pskreporter.md`. In short:
//!
//! - [`encode`]: the IPFIX datagram (header, record format descriptors,
//!   the receiver record, the sender records), byte for byte as the page
//!   describes, into a caller's buffer, at most [`encode::MAX_DATAGRAM`]
//!   bytes.
//! - [`report::Reporter`]: OFF until the operator turns it on; takes spots
//!   from the decoders, refuses the same call within five minutes (and on
//!   the same band within an hour), keeps a bounded queue, and gives the
//!   firmware at most one datagram every five minutes, timed from when it
//!   was turned on plus a random delay (never on the clock's minute).
//! - [`grid`]: Maidenhead locators: checking the one the operator types,
//!   and (only if the operator picks it) making one from a GPS position.
//!
//! `no_std`, no allocation, no floats, no panics.
#![cfg_attr(not(test), no_std)]

pub mod encode;
pub mod grid;
pub mod report;

/// Where reports go (UDP).
pub const SERVER_HOST: &str = "report.pskreporter.info";
/// Report port (UDP).
pub const SERVER_PORT: u16 = 4739;
/// PSKReporter's test listener (analyses packets; results on its site).
pub const TEST_HOST: &str = "pskreporter.info";
/// Test listener port (UDP).
pub const TEST_PORT: u16 = 14739;
