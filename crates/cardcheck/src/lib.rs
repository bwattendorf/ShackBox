//! Start-up SD-card self-test for ShackBox (`no_std`, no allocation, no
//! float, `#![forbid(unsafe_code)]`).
//!
//! Counterfeit "fake-capacity" SD cards report far more space than the flash
//! really holds: the controller wraps high addresses back onto low ones, so
//! a file written past the real size silently overwrites earlier data, and
//! logs or a card write are corrupted later without warning. A bad card can
//! also drop writes or return garbage on a worn block. ShackBox wants to
//! catch both at start-up, before it trusts the card.
//!
//! This crate is the logic only: it never touches the card. The firmware
//! owns the FAT file system and does the reads and writes; it asks this
//! crate what to write where, and hands back what it read so this crate can
//! judge it. The whole self-test stays **inside one scratch file** the
//! firmware creates in free space and deletes afterwards, so a card holding
//! the user's logs, settings and maps is never touched outside that file.
//!
//! Three parts:
//!
//! - [`pattern`]: a block pattern keyed by its own file offset and a
//!   per-run seed. Each block carries a header naming the offset it was
//!   written for, so a read-back can tell its own data ([`Reading::Match`])
//!   from the same run's data for a **different** offset
//!   ([`Reading::Aliased`]) — which is exactly what a wrapping fake card
//!   produces — from a partial or rotten block ([`Reading::Corrupt`]) and
//!   from anything else ([`Reading::Foreign`]).
//! - [`plan`]: a [`Plan`] that spreads a bounded number of probe blocks
//!   across the scratch file, so the check is quick and paced for a slow
//!   start-up rather than filling the whole card.
//! - [`check`]: a [`Checker`] the firmware feeds each read-back into, giving
//!   a [`Verdict`] (healthy, fake capacity with an estimate, or bad blocks).
//! - [`fat32`]: FAT32 boot-sector sanity and free-space, read from the
//!   512-byte boot sector and the FSInfo sector with no I/O.
//!
//! How a fake card is caught: the firmware writes every probe block in
//! increasing-offset order, then reads them all back. On a genuine card each
//! probe reads back its own pattern. On a card whose real size is `R`, a
//! write to file offset `L >= R` lands physically at `L mod R`, overwriting
//! whatever probe shares that physical block; the lower of the two then
//! reads back the *other* probe's pattern. The header names that other
//! offset, so [`Checker`] sees the aliasing directly and reports
//! [`Verdict::FakeCapacity`]. A dropped write or a worn block reads back as
//! [`Reading::Corrupt`] (or [`Reading::Foreign`]) and becomes
//! [`Verdict::BadBlocks`].
//!
//! The scratch file lies in free space, so the probe can only reach as far
//! as the free space extends. That is the honest limit of a quick, safe
//! start-up check: it verifies the space it is given and catches a fake
//! whose claimed free space runs past the real flash, which is the common
//! case for a freshly formatted counterfeit card.
//!
//! No source of any other program was read; the technique of writing a
//! block's own address into the block and reading it back is a general one,
//! described in public write-ups of flash-capacity testing. See
//! `docs/cloud/card-check.md`.

#![no_std]
#![forbid(unsafe_code)]

pub mod check;
pub mod fat32;
pub mod pattern;
pub mod plan;

pub use check::{Checker, Verdict};
pub use fat32::{Fat32, FatError, FsInfo};
pub use pattern::{fill_block, read_block, Reading, HEADER_LEN, MAGIC};
pub use plan::{Plan, MIN_BLOCK};
