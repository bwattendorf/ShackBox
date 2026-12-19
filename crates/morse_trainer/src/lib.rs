//! Morse trainer for ShackBox: everything a stand-alone Morse practice
//! keyer does, as logic the IC-705's screens can drive.
//!
//! - [`settings`]: every trainer setting with its range and default, the
//!   settings file layout and eight snapshots.
//! - [`gen`]: practice text (random groups, Koch lessons, words,
//!   abbreviations, call signs and prefixes, made-up QSOs, the operator's
//!   own files), deterministic for a seed.
//! - [`file`]: checks and indexes the operator's training files.
//! - [`echo`]: the echo trainer (it sends, you key it back, speed adapts).
//! - [`copy`]: scoring of head copy and copy tests (character error rate,
//!   per-character statistics).
//! - [`qso`]: a QSO practice bot that answers what you send.
//! - [`game`], [`chain`], [`pileup`]: games as state machines.
//! - [`progress`]: per-character accuracy, Koch level, high scores.
//! - [`book`]: plays a plain-text book sentence by sentence and remembers
//!   where you stopped.
//!
//! The paddle keyer, keyed-input decoder and speaker sidetone are in the
//! `cw` crate. **Nothing here transmits**: the trainer makes text, timings
//! and sidetone requests only; it has no key line, PTT or transmit request.
//!
//! `no_std`, no allocation, no floating point; every part is tested on a PC.
#![cfg_attr(not(test), no_std)]

pub mod book;
pub mod chain;
pub mod chars;
pub mod content;
pub mod copy;
pub mod echo;
pub mod file;
pub mod game;
pub mod gen;
pub mod pileup;
pub mod progress;
pub mod qso;
pub mod settings;
pub mod util;
