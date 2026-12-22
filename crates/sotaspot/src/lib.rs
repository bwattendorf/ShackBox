//! SOTA (Summits on the Air) spotting for ShackBox, offline parts only.
//!
//! **Nothing here connects to anything.** SOTA's API terms ask developers
//! to join its "API-consumers" group, give new applications read-only
//! access, and say software written with AI may not connect without the
//! SOTA team's prior approval. That approval has not been given, so this
//! crate only builds and reads the bytes; the firmware must not send them
//! to SOTA until the SOTA team says yes (see `docs/cloud/sota-spot.md`).
//!
//! - [`reference`]: summit references (`W1/HA-001`): parse, check, print.
//! - [`spot`]: a spot to post and its JSON request body.
//! - [`auth`]: the caller's sign-in token turned into request headers, and
//!   masked text for screens. The token is never stored by this crate.
//! - [`list`]: the spot list answer read into fixed records.
//! - [`queue`]: spots waiting for Wi-Fi, with back-off, give-up and expiry;
//!   every spot that is not sent is handed back to the caller, never
//!   dropped quietly.
//! - [`json`]: the small JSON reader the list uses (bounded, never loops).
//!
//! Field names come from SOTA's public pages (see `docs/PROVENANCE.md`);
//! anything not documented there is left out.
//!
//! `no_std`, no allocation, no floats, no panics.
#![cfg_attr(not(test), no_std)]

pub mod auth;
pub mod json;
pub mod list;
pub mod queue;
pub mod reference;
pub mod spot;
pub mod text;

pub use reference::SummitRef;
pub use spot::SpotRequest;
pub use text::Text;
