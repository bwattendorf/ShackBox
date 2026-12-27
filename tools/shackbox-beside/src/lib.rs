//! ShackBox beside a stock IC-7110 (docs/ports/IC7110_GAP.md, stage S2).
//!
//! [`session::Session`] decides what to ask and what is known. It does no
//! input or output and has no clock of its own, so all of it is tested on a
//! PC. [`fake::FakeRadio`] answers like Icom's CI-V guide says, and
//! [`page`] shows the result in a browser on the same computer.
//!
//! Sound takes another way: [`pcm`] reads a recording or a recorder program,
//! [`clock`] says when each sample was heard, and [`listen`] runs the WWV,
//! Hell and JT65/JT9 receivers on it. Sound only comes in; nothing is played.
//!
//! It reads. Nothing here can key a radio, tune it or change a setting: every
//! frame goes through `civ::ic7110::frame`, which has no way to ask for the
//! first or the last. There is no code to open a real port yet, on purpose:
//! opening one raises its control lines, and a radio set to key on them would
//! transmit before the first question could be asked.
#![forbid(unsafe_code)]

pub mod clock;
pub mod fake;
pub mod feed;
pub mod listen;
pub mod page;
pub mod pcm;
pub mod session;
