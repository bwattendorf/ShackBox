//! Keeping spots by band, mode and continent.
//!
//! A [`Filter`] holds three masks. An empty mask means "any": a filter
//! with no bands selected keeps every band. A spot passes when it matches
//! every non-empty mask. The continent comes from [`crate::prefix`]; a
//! spot whose DX call does not resolve to a continent is dropped only when
//! a continent mask is set (so an unknown station is never kept by a
//! continent filter, and never dropped when no continent filter is on).

use crate::line::Spot;
use crate::mode::ModeClass;
use crate::band;
use crate::prefix::{self, Continent};

/// A band/mode/continent filter.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Filter {
    /// Bit per band index ([`band`]); 0 = any.
    pub bands: u32,
    /// Bit per [`ModeClass`]; 0 = any.
    pub modes: u32,
    /// Bit per [`Continent`]; 0 = any.
    pub continents: u8,
}

impl Filter {
    /// A filter that keeps everything.
    pub const fn all() -> Filter {
        Filter {
            bands: 0,
            modes: 0,
            continents: 0,
        }
    }

    /// Select a band index (ignored if out of range).
    pub fn allow_band(&mut self, idx: u8) -> &mut Filter {
        self.bands |= band::bit(idx);
        self
    }

    /// Select a mode class.
    pub fn allow_mode(&mut self, m: ModeClass) -> &mut Filter {
        self.modes |= m.bit();
        self
    }

    /// Select a continent.
    pub fn allow_continent(&mut self, c: Continent) -> &mut Filter {
        self.continents |= c.bit();
        self
    }

    /// Does `spot` pass the filter?
    pub fn passes(&self, spot: &Spot) -> bool {
        if self.bands != 0 {
            match spot.band {
                Some(i) if band::bit(i) & self.bands != 0 => {}
                _ => return false,
            }
        }
        if self.modes != 0 && spot.mode.bit() & self.modes == 0 {
            return false;
        }
        if self.continents != 0 {
            match prefix::lookup(spot.dx.as_bytes()) {
                Some(loc) if loc.continent.bit() & self.continents != 0 => {}
                _ => return false,
            }
        }
        true
    }
}
