//! Emergency mode logic for ShackBox (ARES / go-kit use).
//!
//! Only the parts that need no radio code live here:
//!
//! - [`activate`]: the quick-press detector (N short presses of one key in a
//!   time window; a long hold never counts) and the confirm screen's state
//!   machine, which cancels by itself when nobody answers.
//! - [`netlist`]: the operator's net list, a small CSV file on the card,
//!   checked strictly with line-numbered errors. Nothing is preset.
//! - [`checkin`]: the check-in and message log with UTC time, written as
//!   ADIF (through the `logbook` crate's writer) and as plain text lines.
//! - [`battery`]: hours left from level samples over time, "unknown" until
//!   there is enough data, and the effect of a power-saving profile from
//!   current-draw figures the caller supplies (none are built in).
//! - [`ics213`]: the ICS-213 General Message form: fields, checks and a
//!   plain-text rendering for reading; [`ics213_text`]: a layout of it
//!   that reads back (Winlink body, packet, card).
//! - [`radiogram`]: the ARRL radiogram (NTS): fields, the check count,
//!   precedence and handling, a layout that reads back and a screen view;
//!   [`rgconvert`]: plain text to radiogram text.
//! - [`wrap`]: word wrapping to a width in characters.
//!
//! **Nothing here transmits, and nothing here can turn transmit on.**
//! Entering emergency mode only tells the caller to show screens, dim the
//! display and load the net list ([`activate::Effects`]); the transmit
//! switch, power cap and watchdog stay in the firmware's transmit code.
//!
//! `no_std`, no allocation, no floating point.
#![cfg_attr(not(test), no_std)]

pub mod activate;
pub mod battery;
pub mod checkin;
pub mod ics213;
pub mod ics213_text;
pub mod netlist;
pub mod radiogram;
pub mod rgconvert;
pub mod text;
pub mod wrap;
