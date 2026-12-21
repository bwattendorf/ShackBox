//! A POTA activator for ShackBox, as a library the firmware's POTA page
//! calls:
//!
//! - [`refs`]: park references (ADIF's POTARef form) and lists of them;
//! - [`parkfile`]: a park list on the card, looked up a line at a time;
//! - [`log`]: the activation log, POTA's duplicate rule and the count of
//!   10 per park per UTC day, multi-park (two-fer) and park to park;
//! - [`adif`]: one upload file per park per day, and reading it back.
//!
//! No network code (spotting is not here) and nothing transmits. No SOTA:
//! the firmware page keeps SOTA's form check and count in C. `no_std`, no
//! allocation, no floating point; the caller lends all memory.
#![cfg_attr(not(test), no_std)]

pub mod adif;
pub mod log;
pub mod parkfile;
pub mod refs;

pub use log::{Added, Contact, Log, Reject, NEEDED};
pub use refs::{Ref, RefList};
