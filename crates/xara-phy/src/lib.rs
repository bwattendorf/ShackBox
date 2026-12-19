//! XARA's physical layer, ported to `no_std` for ShackBox: coding,
//! modulation, receivers and the turbo decoder of a VARA-compatible HF and
//! FM modem.
//!
//! Ported from XARA's `xara-phy` crate, <https://github.com/VA7DBI/fork-xara>
//! at commit 09a9201381b00499ada9d9c816bd05bb8f175705 (v0.1.3), MIT,
//! "Copyright (c) 2026 x0rro"; the notice is in this crate's `LICENSE`.
//! See `docs/PROVENANCE.md` and `docs/XARA_PORT.md` for what was changed:
//! `std` became `core` + `alloc`; `rustfft` became [`fft`]; the
//! `std::sync` cells became [`sync`]; float functions go through [`fx`]
//! (`libm`); the turbo decoder and blind search run on one thread instead
//! of several (same results: the work is split the same way, see
//! `turbo::engine`). Nothing here keys a transmitter.
//!
//! This crate allocates (`alloc`): the radio's C interface gives it a fixed
//! heap (`shackbox-ffi`'s `xara_if`).
#![no_std]

extern crate alloc;
#[cfg(test)]
extern crate std;

pub mod fft;
pub mod fx;
pub(crate) mod prelude;
pub mod sync;

pub mod busy;
pub mod call;
pub mod constellation;
pub mod crc;
pub mod cwid;
pub mod dat;
pub mod decode;
pub mod demap;
pub mod dsp;
mod eq;
pub mod fec;
pub mod fm;
pub mod hf;
mod ofdm;
pub mod phasor;
mod receiver;
pub mod rnd;
pub mod seq;
pub mod stream;
pub mod turbo;
