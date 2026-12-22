//! Receive group filters for ShackBox.
//!
//! The firmware's digital-voice receivers already decode each call's
//! destination (P25 talk-group and source unit, NXDN RAN and group ID,
//! the D-STAR header call fields). This crate holds the rules that decide
//! whether a decoded call is one the operator wants to hear, and gives a
//! short reason when it is held back so the screen can say why. It never
//! touches a radio, audio samples or the network: integers and already
//! decoded call fields in, a [`Decision`] out.
//!
//! - [`group::GroupFilter`]: P25 talk-group filter (and the group part of
//!   the NXDN filter). Up to [`group::MAX_GROUPS`] allowed group IDs, an
//!   ANY switch that passes every group call, and a private (individual)
//!   call that passes only when it is addressed to our own radio ID.
//! - [`group::NxdnFilter`]: the group filter plus an NXDN RAN gate (a
//!   wanted RAN, or any RAN). The RAN is checked before the group.
//! - [`dsql::Dsql`]: D-STAR digital call-sign squelch. It opens only for a
//!   received header whose UR CALL is addressed to our own call sign (and,
//!   as an option, for a CQ call); otherwise it holds the audio. The
//!   decision reads the header's call fields through the `dstar-dr` crate.
//!
//! Nothing here transmits. `no_std`, no allocation, no floating point.
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod dsql;
pub mod group;

pub use dsql::{Dsql, DsqlDecision, DsqlHeld};
pub use group::{Decision, Dest, GroupFilter, Held, NxdnFilter, MAX_GROUPS, NXDN_RAN_MAX};
