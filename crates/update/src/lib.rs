//! Online update checks for ShackBox (no_std, no allocation, no floats).
//!
//! The firmware fetches and writes; this crate decides and checks:
//! - [`ed25519`]: Ed25519 signature checking (RFC 8032), SHA-512;
//! - [`manifest`]: the signed release manifest and its strict reader
//!   (docs/UPDATE_MANIFEST.md);
//! - [`plan`]: the download / install / rollback / recovery planner.
//!
//! SHA-256 for the files is `webptt::sha256` (FIPS 180-4). Signing is only
//! built with the `sign` feature, for tests and an offline release tool.
#![cfg_attr(not(test), no_std)]

pub mod ed25519;
pub mod manifest;
pub mod plan;
pub mod sha512;

pub use manifest::{Channel, Entry, Manifest, MfError};
pub use plan::{Action, Cond, Consent, Kind, PlanError, Planner, Reason, State, Verdict};
