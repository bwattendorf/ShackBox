//! Icom CI-V for ShackBox: frames, BCD, a command table and a radio-side
//! responder that answers a PC program (CHIRP-style memory programming,
//! wfview-style and WSJT-X-style rig control) from a model of the radio.
//!
//! Protocol facts only, from Icom's published IC-705 CI-V reference guide
//! (see docs/PROVENANCE.md). No code from CHIRP, hamlib, wfview or flrig.
//!
//! Safety: the [`responder::Radio`] trait has no way to change the transmit
//! switch, the power cap or the band limits, and the responder refuses
//! (answers NG to) every command that would key the radio or change a
//! setting: PTT, tuner start, CW and voice memory sends, VOX, the TX power
//! on/off setting, user TX band edges and every `1A 05` setting write.
//! Anything not in the command table is answered NG (default deny).
//! Stock's undocumented service block `1A D0..EF` (factory reset with no
//! password, service mode, calibration writes) is refused before anything
//! else sees the frame. The refused list is [`guard::RULES`], which the
//! PC tools also use so they never send those commands to a stock radio.
#![no_std]

pub mod bandplan;
pub mod bcd;
pub mod command;
pub mod frame;
pub mod guard;
#[cfg(feature = "ic7110")]
pub mod ic7110;
pub mod mem;
pub mod model;
pub mod responder;

pub use command::{Command, Mode, Refused};
pub use frame::{EchoCheck, EchoResult, Event, Frame, Parser};
pub use mem::MemRec;
pub use responder::{Counts, Radio, Responder, Station};

/// The IC-705's default CI-V address.
pub const IC705_ADDR: u8 = 0xA4;
/// The usual controller (PC) address.
pub const CONTROLLER_ADDR: u8 = 0xE0;
