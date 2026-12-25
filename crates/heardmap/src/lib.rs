//! "Who heard my call" for ShackBox: a query **planner** and answer
//! **parsers**, turning reception spots into points for the map. Offline
//! parts only.
//!
//! **There is NO network code here.** The firmware owns the socket; this
//! crate only builds the query string the firmware sends and reads the
//! answer the firmware gives back. Two public sources:
//!
//! - **wspr.live** (`db1.wspr.live`): WSPR spots, through its ClickHouse
//!   HTTP query interface. See [`query::wspr_live`] and [`wspr`].
//! - **PSKReporter** (`retrieve.pskreporter.info`): FT8 and the other
//!   reporting modes, through its retrieve interface. See
//!   [`query::pskreporter`] and [`psk`]. PSKReporter asks that the same
//!   data be retrieved no more than once every five minutes
//!   ([`plan::PSK_MIN_INTERVAL_S`]); [`plan::Planner`] enforces that.
//! - **PSKReporter over MQTT** (`mqtt.pskreporter.info`): the same spots
//!   pushed live, which PSKReporter's author recommends over polling the
//!   retrieve interface. See [`mqtt`] (the [`crate::mqtt`] module parses a
//!   broker message; the `mqtt` *crate* is the firmware's MQTT client).
//!
//! The query only ever carries the operator's own call ([`callsign`]
//! rejects anything that is not a plain callsign, so nothing can be
//! injected into the wspr.live SQL). Each spot becomes a [`spot::Spot`]:
//! the receiver's position from its 4- or 6-character Maidenhead grid
//! ([`grid`]), the great-circle distance and bearing from our grid
//! ([`geo`]), the SNR, band, frequency and time, newest first, with
//! anything older than a settable age dropped.
//!
//! Sources and the two sites' published terms and rate limits are written
//! up in `docs/cloud/heard-map.md`.
//!
//! `no_std`, no allocation, no panics; the caller lends every output
//! buffer. Floats are used inside [`geo`] only; none crosses the C ABI.
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod callsign;
pub mod geo;
pub mod grid;
pub mod jsonrow;
pub mod mqtt;
pub mod plan;
pub mod psk;
pub mod query;
pub mod spot;
pub mod wspr;

pub use plan::{Planner, Source};
pub use spot::{Collector, Spot};
