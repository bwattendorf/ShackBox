//! A tiny MQTT 3.1.1 client for ShackBox.
//!
//! ShackBox subscribes to PSKReporter's public MQTT broker to learn who
//! heard its call (`mqtt.pskreporter.info`, recommended by PSKReporter's
//! author over polling the retrieve interface). This crate is the
//! protocol only: it never opens a socket. The firmware owns the TCP (or
//! TLS) connection; this crate turns bytes into packets and back and keeps
//! the session alive.
//!
//! - [`packet`]: the control packets ShackBox needs, QoS 0 only
//!   ([`packet::connect`], [`packet::subscribe`], [`packet::publish`],
//!   [`packet::pingreq`], [`packet::disconnect`] into a caller buffer;
//!   [`packet::decode`] reads one incoming packet). Byte for byte as the
//!   OASIS standard describes; see `docs/PROVENANCE.md`.
//! - [`client::Client`]: a state machine the firmware drives. It says when
//!   to open the socket, what bytes to send (CONNECT, then SUBSCRIBE, then
//!   PINGREQ to keep alive), and when to close and retry (reconnect with a
//!   growing backoff). Incoming PUBLISH messages are handed back through a
//!   callback. It does no I/O and keeps no clock of its own: the caller
//!   passes a monotonic second count.
//!
//! Source: the MQTT Version 3.1.1 OASIS Standard (2014-10-29), written
//! from its wire-format description in our own code; no client library's
//! source was read. QoS 1 and 2, wills, authentication, retained-message
//! publishing and topic aliases are not implemented (ShackBox only needs a
//! clean-session subscriber).
//!
//! `no_std`, no allocation, no floats, no panics; every buffer is the
//! caller's.
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod client;
pub mod packet;

/// The PSKReporter MQTT broker (the firmware opens the socket; nothing
/// here connects).
pub const PSKR_HOST: &str = "mqtt.pskreporter.info";
/// Plain MQTT over TCP.
pub const PSKR_PORT_TCP: u16 = 1883;
/// MQTT over TLS.
pub const PSKR_PORT_TLS: u16 = 1884;
