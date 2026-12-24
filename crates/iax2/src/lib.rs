//! IAX2 (Inter-Asterisk eXchange version 2) node library for ShackBox, the
//! wire and state-machine side of an AllStar Link node: it turns datagrams
//! into fields and back, runs the call and registration state machines
//! (including the MD5 challenge), carries 8 kHz G.711 mu-law audio, and
//! buffers incoming media. There are no sockets and no network code here:
//! the firmware owns the one UDP socket on the Wi-Fi chip and the clock,
//! calls these with the bytes that arrive and a millisecond clock, and
//! sends out the datagrams this produces.
//!
//! On RF an AllStar node is plain analog FM; only this network link is
//! IAX2. ShackBox's own microphone and speaker talk to an AllStar node or
//! hub over Wi-Fi ("network node", nothing keys the radio). The RF link
//! node and any transmit path stay elsewhere, bench-locked through
//! `tx_guard`; nothing here keys a radio.
//!
//! # Sources, read and cited, never any program's source code
//! Asterisk, `chan_iax2`, `app_rpt`, `libiax`, and the AllStarLink (ASL)
//! software are GPL and were not read. Everything here is rebuilt in our
//! own words and code from:
//! - **RFC 5456**, "IAX: Inter-Asterisk eXchange Version 2" (IETF, 2010):
//!   the full/mini/meta frame formats (section 8.1-8.3), the frame types
//!   and subclasses (section 8.4), the information elements (section 8.6),
//!   the media format bitmask (section 8.7), the sequence-number and
//!   retransmission rules (section 6.1-6.2), the call set-up, registration
//!   and MD5 authentication exchanges (sections 6, 7), and the timestamp
//!   definition (section 6.4).
//! - **RFC 1321**, "The MD5 Message-Digest Algorithm" (IETF, 1992): the
//!   hash used for the challenge response (see [`md5`]). The 64 sine
//!   constants are computed and checked in the tests.
//! - **ITU-T G.711** (1988): the 8-bit mu-law companding of 8 kHz audio
//!   (see [`g711`]). The segment/quantisation table is the standard one,
//!   typed and checked against the well-known reference values.
//!
//! All of the field tables, the subclass and IE numbers, and the format
//! constants are typed from those documents' descriptions, not copied
//! verbatim, and are cited in `docs/PROVENANCE.md`.
//!
//! `no_std`, no allocation, no floating point in the wire and state-machine
//! code, so the C interface passes no float by value. (G.711's mu-law table
//! is built once at compile time with integer arithmetic; the tests use
//! `std` and floats only to check constants and generate test audio.)
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod call;
pub mod frames;
pub mod g711;
pub mod ie;
pub mod jitter;
pub mod md5;
pub mod reg;

/// The largest datagram this library builds or expects. An IAX2 control
/// datagram is a 12-byte full-frame header plus a handful of short
/// information elements, and a media datagram is a 12-byte header plus one
/// 20 ms G.711 frame (160 bytes) at most; 1024 bytes is comfortably above
/// both and still fits one UDP datagram.
pub const MAX_DATAGRAM: usize = 1024;

/// Smallest and largest valid call numbers. Zero is reserved (it marks a
/// meta frame, or "no call yet" in the destination field of the first
/// `NEW`); call numbers run 1..=32767 (15 bits).
pub const MIN_CALL_NO: u16 = 1;
/// The largest call number (15 bits).
pub const MAX_CALL_NO: u16 = 0x7FFF;

/// The IAX protocol version this library speaks (the `VERSION` IE value).
pub const IAX_PROTO_VERSION: u16 = 2;

/// Media format bitmask bits (RFC 5456 section 8.7), as used in the
/// `CAPABILITY` and `FORMAT` information elements and as a full-frame voice
/// subclass. Only the ones ShackBox needs are named; the field is a 32-bit
/// mask so others pass through as raw bits.
pub mod format {
    /// G.723.1.
    pub const G723_1: u32 = 1 << 0;
    /// GSM full rate.
    pub const GSM: u32 = 1 << 1;
    /// G.711 mu-law (what AllStar uses).
    pub const ULAW: u32 = 1 << 2;
    /// G.711 A-law.
    pub const ALAW: u32 = 1 << 3;
    /// G.726.
    pub const G726: u32 = 1 << 4;
    /// IMA ADPCM.
    pub const ADPCM: u32 = 1 << 5;
    /// LPC-10.
    pub const LPC10: u32 = 1 << 6;
    /// G.729.
    pub const G729: u32 = 1 << 7;
    /// Speex.
    pub const SPEEX: u32 = 1 << 8;
    /// iLBC.
    pub const ILBC: u32 = 1 << 9;
}

/// `AUTHMETHODS` bitmask values (RFC 5456 section 8.6.14): which
/// authentication methods a peer offers or a client chooses.
pub mod auth {
    /// Plain-text password (the password travels in the clear; avoid).
    pub const PLAINTEXT: u16 = 1 << 0;
    /// MD5 challenge/response (what this library uses).
    pub const MD5: u16 = 1 << 1;
    /// RSA (not built here).
    pub const RSA: u16 = 1 << 2;
}

/// Everything that can go wrong parsing or building a datagram. No variant
/// carries a program's wording; each is a fact about the bytes.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    /// The datagram is shorter than the header it claims to be.
    TooShort,
    /// An information element runs past the end of the datagram.
    TruncatedIe,
    /// A value does not fit the field (a call number over 15 bits, a
    /// buffer too small to hold what was asked, and the like).
    Overflow,
    /// The frame kind is not one this library handles (for example a meta
    /// trunk frame, which is recognised but not decoded).
    Unsupported,
}

/// Result alias for this crate.
pub type Result<T> = core::result::Result<T, Error>;
