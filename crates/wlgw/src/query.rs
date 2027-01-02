//! Nearest gateways first: offer channels one at a time (from the card
//! file as it is read, or straight from the API's answer) and keep the
//! `N` nearest that pass the filter, with distance and bearing from the
//! radio and the dial frequency.

use crate::{band_bit, Channel, Family, Modem, FLAG_NO_POS, FLAG_PUBLIC, MODEM_LEN};

/// Names kept of the modems that are no [`Family`] ([`Nearest::others`]).
pub const OTHERS_MAX: usize = 8;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Filter {
    /// The radio's position, 1e-7 degrees.
    pub lat_e7: i32,
    pub lon_e7: i32,
    /// Farthest kept, km (0: no limit).
    pub max_km: u32,
    /// Bits of [`crate::BANDS`] (0: any frequency, in a band or not).
    pub bands: u32,
    /// [`crate::Family::bit`]s (0: any).
    pub families: u32,
    /// Now, Unix seconds (0: ages not checked).
    pub now: u32,
    /// Drop channels last seen longer ago than this (0: no limit).
    /// Channels with no time given are kept.
    pub max_age_s: u32,
    /// Only channels open to everybody ([`FLAG_PUBLIC`]).
    pub public_only: bool,
    /// Only the modem of this name ([`crate::modem`]; zero: any).
    pub modem: Modem,
}

impl Filter {
    pub const fn at(lat_e7: i32, lon_e7: i32) -> Filter {
        Filter {
            lat_e7,
            lon_e7,
            max_km: 0,
            bands: 0,
            families: 0,
            now: 0,
            max_age_s: 0,
            public_only: false,
            modem: [0; MODEM_LEN],
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Found {
    pub ch: Channel,
    pub dist_m: u32,
    /// Degrees true, 0..359.
    pub bearing: u16,
}

pub struct Nearest<const N: usize> {
    pub filter: Filter,
    best: [Option<Found>; N],
    /// Channels offered, and those that passed the filter.
    pub offered: u32,
    pub matched: u32,
    others: [Modem; OTHERS_MAX],
}

impl<const N: usize> Nearest<N> {
    pub const fn new(filter: Filter) -> Self {
        Nearest {
            filter,
            best: [None; N],
            offered: 0,
            matched: 0,
            others: [[0; MODEM_LEN]; OTHERS_MAX],
        }
    }

    /// Does `c` pass everything but the distance?
    pub fn passes(&self, c: &Channel) -> bool {
        let f = &self.filter;
        if c.flags & FLAG_NO_POS != 0 || c.freq_hz == 0 {
            return false;
        }
        if f.bands != 0 && band_bit(c.freq_hz) & f.bands == 0 {
            return false;
        }
        if f.families != 0 && c.family.bit() & f.families == 0 {
            return false;
        }
        if f.modem != [0; MODEM_LEN] && c.modem != f.modem {
            return false;
        }
        if f.public_only && c.flags & FLAG_PUBLIC == 0 {
            return false;
        }
        if f.now != 0 && f.max_age_s != 0 && c.last_seen != 0 {
            if c.last_seen > f.now.saturating_add(3600) {
                return false; // from the future: a broken clock somewhere
            }
            if f.now.saturating_sub(c.last_seen) > f.max_age_s {
                return false;
            }
        }
        true
    }

    pub fn offer(&mut self, c: &Channel) {
        self.offered = self.offered.wrapping_add(1);
        self.note_other(c);
        if !self.passes(c) {
            return;
        }
        let f = &self.filter;
        let (d_km, b) = aprs::stations::distance_bearing(
            f64::from(f.lat_e7) / 1e7,
            f64::from(f.lon_e7) / 1e7,
            f64::from(c.lat_e7) / 1e7,
            f64::from(c.lon_e7) / 1e7,
        );
        if !d_km.is_finite() || !b.is_finite() {
            return;
        }
        if f.max_km != 0 && d_km > f64::from(f.max_km) {
            return;
        }
        self.matched = self.matched.wrapping_add(1);
        let item = Found {
            ch: *c,
            dist_m: libm::round(d_km * 1000.0) as u32,
            bearing: (libm::round(b) as u32 % 360) as u16,
        };
        // in distance order (equal distances keep the order offered),
        // the farthest dropped when full
        let Some(pos) = self
            .best
            .iter()
            .position(|s| s.is_none_or(|x| item.dist_m < x.dist_m))
        else {
            return;
        };
        let mut carry = Some(item);
        for slot in self.best.iter_mut().skip(pos) {
            carry = core::mem::replace(slot, carry);
            if carry.is_none() {
                break;
            }
        }
    }

    /// A modem that is no family, by name, for the page's filter: every
    /// one in the list (that is open, when only those are asked for), not
    /// only those found.
    fn note_other(&mut self, c: &Channel) {
        if c.family != Family::Other
            || c.modem == [0; MODEM_LEN]
            || (self.filter.public_only && c.flags & FLAG_PUBLIC == 0)
        {
            return;
        }
        for s in self.others.iter_mut() {
            if *s == c.modem {
                return;
            }
            if *s == [0; MODEM_LEN] {
                *s = c.modem;
                return;
            }
        }
    }

    /// The names of the list's modems that are no [`Family`], in the
    /// order they came, at most [`OTHERS_MAX`].
    pub fn others(&self) -> impl Iterator<Item = &Modem> {
        self.others.iter().filter(|m| **m != [0; MODEM_LEN])
    }

    pub fn found(&self) -> impl Iterator<Item = &Found> {
        self.best.iter().map_while(|s| s.as_ref())
    }

    pub fn count(&self) -> usize {
        self.found().count()
    }

    pub fn get(&self, i: usize) -> Option<&Found> {
        self.best.get(i).and_then(|s| s.as_ref())
    }
}
