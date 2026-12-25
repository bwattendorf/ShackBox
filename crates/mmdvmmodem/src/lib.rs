//! The MMDVM modem serial protocol, so a ShackBox radio can be the *modem*
//! of a Raspberry Pi hotspot host (the kind of host software that runs on a
//! Pi and talks to a modem board over USB).
//!
//! # What this is and is not
//!
//! A hotspot is split in two: a **host** on a single-board computer that
//! handles the networks (reflectors, talk groups), and a **modem** that
//! does the radio: it decodes what comes in off-air into vocoder/data
//! frames for the host, and modulates what the host wants to send. The two
//! talk over a 115200-baud USB serial link with a simple framed protocol.
//! This crate is the modem half of that link: it parses the bytes the host
//! sends, builds the bytes the modem sends back, and keeps the small amount
//! of state a modem needs. The radio's own digital-voice receivers produce
//! the frames; this crate only carries them to and from the host.
//!
//! **Receive first, and nothing here keys the radio.** Frames the host asks
//! to transmit are turned into [`modem::TxEvent`]s that *describe* the
//! intent; the firmware alone decides whether to key, through its existing
//! transmit guard (`tx_guard`). This crate has its own run-time enable
//! ([`modem::Modem::set_tx_enabled`], off until set) so a caller cannot
//! turn host frames into transmit intent by accident, but that is a second
//! lock, never the only one.
//!
//! # Scope and provenance
//!
//! Every protocol fact here comes from **one published specification
//! document**, "The MMDVM Specification (20150922)" (see
//! `docs/MMDVM_MODEM_RESEARCH.md` and `docs/PROVENANCE.md`), rebuilt in our
//! own words and constants. **No GPL/LGPL/AGPL source (MMDVM, MMDVMHost,
//! MMDVM_HS, Pi-Star, WPSD or any fork) was read.** The document covers the
//! framing, the generic commands (version, status, config, mode, ACK, NAK),
//! and the **D-STAR, DMR and System Fusion (YSF)** frames, plus
//! calibration. It does **not** cover P25, NXDN or M17, nor the later
//! protocol revisions those hosts use now, so those are out of scope and
//! are not implemented here. Interoperation with a current Pi-Star / WPSD
//! host is therefore **not proven**; see the research note.
//!
//! `no_std`, no allocation, no `unsafe`, fixed buffers, no panics on any
//! input. No float crosses any interface.

#![no_std]
#![forbid(unsafe_code)]

pub mod frame;
pub mod modem;
pub mod msg;

pub use frame::{Framer, FRAME_START};
pub use modem::{Modem, RxReady, TxEvent};
pub use msg::{
    Config, DmrControl, HostCmd, ModeState, ModemMsg, NakReason, Status, CAL, DMR_CACH_SHORT_LC,
    DMR_DATA, DMR_IDLE, DMR_LOST, DMR_SET_EOT, DMR_TX_START, DSTAR_DATA, DSTAR_EOT, DSTAR_HEADER,
    DSTAR_LOST, GET_STATUS, GET_VERSION, OP_ACK, OP_NAK, SET_CONFIG, SET_MODE, YSF_DATA, YSF_LOST,
    YSF_SET_EOT,
};

/// The widest frame this crate builds or accepts, in bytes, including the
/// frame-start and length bytes. The protocol's length field is a single
/// byte, so the hard ceiling is 255; the widest frame the specification
/// defines is the 123-byte System Fusion data frame. `MAX_FRAME` is the
/// single byte's full range, so the [`Framer`] never has to reject a frame
/// for being longer than our buffer, only for being malformed.
pub const MAX_FRAME: usize = 255;

/// The most payload bytes any frame carries (frame length minus the three
/// header bytes: frame-start, length, type).
pub const MAX_PAYLOAD: usize = MAX_FRAME - 3;

/// The protocol version byte this modem reports in its Get Version reply,
/// as the published specification's example gives it.
pub const PROTOCOL_VERSION: u8 = 0x01;

/// What went wrong parsing or building a frame. Every variant is a refusal,
/// never a panic.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// A frame did not start with [`FRAME_START`].
    BadStart,
    /// The length byte is below the three header bytes, so no valid frame
    /// could have that length.
    BadLength,
    /// The caller's output buffer is too small for the frame.
    TooLong,
    /// The frame's length did not match the payload a message of that type
    /// requires (for example a D-STAR data frame that was not 12 bytes of
    /// payload).
    WrongLength,
    /// The type byte is one this crate does not know.
    UnknownType,
    /// A field inside the payload was out of its defined range (for example
    /// a modem state that is not idle/D-STAR/DMR/YSF/calibration).
    BadField,
    /// More payload bytes were given than any frame can hold.
    PayloadTooBig,
}

/// A convenience result for this crate.
pub type Result<T> = core::result::Result<T, Error>;
