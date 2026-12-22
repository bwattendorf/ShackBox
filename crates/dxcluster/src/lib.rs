//! DX cluster spots for ShackBox.
//!
//! A DX cluster is a telnet service that streams one line per event:
//! "DX de" spot lines, "WWV de" / "WCY de" solar-index lines,
//! announcements, and a lot of login prompts and chatter. The firmware
//! owns the telnet socket; this crate only turns the bytes it reads into
//! structured events and keeps the recent spots. It never transmits and
//! has no network code.
//!
//! - [`line`]: parse one line into a [`Line`] ([`Spot`], solar indices, an
//!   announcement, or [`Line::Ignore`] for a prompt or chatter). Robust to
//!   broken and truncated input: a line it cannot read is ignored, never a
//!   panic.
//! - [`store`]: a fixed-size [`store::SpotStore`] with dedup (the same
//!   spotter, call and frequency within a window refreshes the one spot)
//!   and age-out.
//! - [`prefix`]: a built-in callsign-prefix table giving a spotted call's
//!   continent and DXCC entity (facts from the public ARRL DXCC list and
//!   the ITU prefix allocation; see the module and `docs/PROVENANCE.md`).
//! - [`filter`]: keep spots by band, mode and continent.
//! - [`worked`]: mark a spot "needed" when its entity/band/mode is not in
//!   the log's worked list.
//!
//! `no_std`, no allocation, no floating point.
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod band;
pub mod filter;
pub mod line;
pub mod mode;
pub mod prefix;
pub mod store;
pub mod worked;

pub use filter::Filter;
pub use line::{Announce, Line, Solar, Spot};
pub use mode::ModeClass;
pub use prefix::{Continent, Loc};
pub use store::{AddResult, SpotStore};
pub use worked::{Needed, WorkedList};

/// Longest callsign kept (a base call with a prefix and a suffix).
pub const CALL_LEN: usize = 16;
/// Longest spot comment kept.
pub const COMMENT_LEN: usize = 40;
/// Longest announcement text kept.
pub const ANNOUNCE_LEN: usize = 80;

/// A short fixed-capacity byte buffer for a callsign or comment, holding up
/// to `N` bytes. Longer input is cut; nothing is allocated.
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct Buf<const N: usize> {
    bytes: [u8; N],
    len: u8,
}

impl<const N: usize> Buf<N> {
    /// An empty buffer.
    pub const fn new() -> Buf<N> {
        Buf {
            bytes: [0; N],
            len: 0,
        }
    }

    /// A buffer holding the first `N` bytes of `src`.
    pub fn from_bytes(src: &[u8]) -> Buf<N> {
        let mut b = Buf::new();
        let n = src.len().min(N);
        for (d, &s) in b.bytes.iter_mut().zip(src.iter().take(n)) {
            *d = s;
        }
        b.len = n as u8;
        b
    }

    /// The bytes held.
    pub fn as_bytes(&self) -> &[u8] {
        self.bytes.get(..self.len as usize).unwrap_or(&[])
    }

    /// Number of bytes held.
    pub fn len(&self) -> usize {
        self.len as usize
    }

    /// Whether the buffer is empty.
    pub fn is_empty(&self) -> bool {
        self.len == 0
    }
}

impl<const N: usize> Default for Buf<N> {
    fn default() -> Buf<N> {
        Buf::new()
    }
}

impl<const N: usize> core::fmt::Debug for Buf<N> {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        for &b in self.as_bytes() {
            write!(f, "{}", b as char)?;
        }
        Ok(())
    }
}
