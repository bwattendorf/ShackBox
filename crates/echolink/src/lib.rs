//! EchoLink for ShackBox: the operator's own microphone and loudspeaker to
//! one EchoLink station or conference, over Wi-Fi.
//!
//! EchoLink is a privately run voice network for licensed amateurs. The
//! operator uses their **own** validated call sign and password, entered on
//! the radio. It is off until they turn it on.
//!
//! - [`dir`]: signing in at the directory, and its list of stations;
//! - [`wire`]: the datagrams;
//! - [`link`]: one contact.
//!
//! No sockets and no radio here. **EchoLink is not joined to any other voice
//! network, and nothing goes on the air**: its access policy forbids the
//! first (`docs/ECHOLINK_RESEARCH.md`), and this library has no way to do
//! either.
//!
//! Not built: calls from other stations, the EchoLink proxy, and the Speex
//! codec some conferences use between themselves.
//!
//! `no_std`, no allocation, integers only. (Tests use `std`.)
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod dir;
pub mod link;
pub mod wire;
