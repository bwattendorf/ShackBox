//! EchoLink client building blocks for ShackBox: the clean, open-standard
//! parts of talking on EchoLink from the radio's microphone and speaker over
//! Wi-Fi.
//!
//! EchoLink is a privately run VoIP network for licensed amateurs. ShackBox
//! connects as the operator's **own** validated station (the operator enters
//! their callsign and password on the radio; this crate never ships or
//! embeds credentials, and the password is held only so the firmware can use
//! it — never logged, screenshotted or put in a bug report, the `WIFI.TXT`
//! rule). The feature is **off by default** and refuses to connect until the
//! operator turns it on; **nothing here opens a socket or keys a radio**, and
//! there is **no link to any other voice network and no cross-mode**, which
//! EchoLink's access policy forbids (`docs/ECHOLINK_RESEARCH.md`).
//!
//! # What is built, and from what
//! The audio and control wire formats are open IETF standards, built here in
//! our own code:
//! - [`rtp`] — the RTP fixed header (RFC 3550) with the GSM payload type 3
//!   (RFC 3551), for the audio datagrams (UDP 5198).
//! - [`rtcp`] — RTCP (RFC 3550) SDES and BYE, for the control datagrams
//!   (UDP 5199).
//! - [`audio`] — grouping GSM 06.10 frames (the [`gsm610`] codec) into and
//!   out of an RTP payload.
//! - [`jitter`] — a fixed-size jitter buffer for incoming 20 ms frames.
//! - [`session`] — the half-duplex session state machine (our own logic).
//! - [`config`] — the `\SHACKBOX\CONFIG\ECHOLINK.TXT` card settings file
//!   (no settings bytes are used).
//!
//! # What is left out on purpose
//! The EchoLink **directory-login wire framing** (TCP 5200) and the exact
//! **directory-reply field layout** are not published outside GPL programs,
//! which were not read. [`dir`] codes only the public facts (the ports, the
//! server names, the documented `ONLINE` status text) and defines the entry
//! shape; it does **not** invent the leading record bytes, the password
//! handling or the field delimiters. The "What must be captured" section of
//! `docs/cloud/rc1-22-echolink.md` says exactly what the operator can record
//! from their own use of the official program to finish those pieces.
//!
//! `no_std`, no allocation, no floating point in the wire or state-machine
//! code, so nothing crosses the C interface by value as a float. (Tests use
//! `std`.)
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod audio;
pub mod config;
pub mod dir;
pub mod jitter;
pub mod rtcp;
pub mod rtp;
pub mod session;

/// The EchoLink UDP/TCP ports (public facts).
pub mod ports {
    /// RTP audio (UDP), both directions.
    pub const AUDIO: u16 = 5198;
    /// RTCP control (UDP), both directions.
    pub const CONTROL: u16 = 5199;
    /// Directory / addressing server (TCP).
    pub const DIRECTORY: u16 = 5200;
}

pub use config::Config;
pub use session::{Action, Event, Session, State, Talker};
