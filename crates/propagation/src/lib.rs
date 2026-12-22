//! A simple HF propagation estimate for ShackBox: the maximum and lowest
//! usable frequencies (MUF and LUF) for a path between two Maidenhead
//! locators, from the 10.7 cm solar flux, the geomagnetic K index and the
//! time of day, with a per-hour table of which amateur bands are open.
//!
//! It is an ESTIMATE from published textbook and ITU relations, never
//! measured data, and it should be shown that way (as `crates/hamclock`'s
//! band-conditions panel is). The relations and their sources are in the
//! module docs and in docs/PROVENANCE.md; the chain is:
//!
//! 1. [`grid::to_point`] turns each locator into a position, and
//!    [`geo`] gives the great-circle path length and mid-point.
//! 2. [`solar`] puts the Sun in the sky over the mid-point for the day and
//!    hour, giving `cos(zenith)` (day or night, how high).
//! 3. [`iono`] estimates the mid-point foF2 (Chapman `(cos z)^0.25` scaled
//!    by the flux) and the daytime D-region absorption LUF.
//! 4. [`path`] applies the secant law over the right number of hops to
//!    turn foF2 into the path MUF.
//!
//! This crate is the geographic, path-based sibling of
//! `crates/hamclock`'s `bands` module (a non-geographic good/fair/poor
//! guess from the same space weather); it does not duplicate it. It uses
//! `libm` `f64` for the trig, as `crates/aprs` (`radar.rs`) and
//! `crates/sat` do; every input and output is an integer or fixed-point
//! value, and nothing here is a float across the C interface.
//!
//! `no_std`, no allocation, no clock, no randomness, no network, no
//! transmit.
#![cfg_attr(not(test), no_std)]

pub mod geo;
pub mod grid;
pub mod iono;
pub mod path;
pub mod solar;

pub use grid::Point;

/// The space-weather inputs. `sfi_x10` is the 10.7 cm flux in tenths of a
/// solar flux unit and `kp_x10` the planetary K index in tenths (Kp 0..9),
/// matching the numbers `crates/weather` reads from NOAA SWPC (its
/// `kp_x100` divided by ten).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Solar {
    pub sfi_x10: u16,
    pub kp_x10: u16,
}

impl Solar {
    pub const fn new(sfi_x10: u16, kp_x10: u16) -> Solar {
        Solar { sfi_x10, kp_x10 }
    }
}

/// The estimate for one path at one moment. Frequencies are kHz.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PathEst {
    /// Ground range used, km (short or long path).
    pub dist_km: u32,
    /// Hops the path takes.
    pub hops: u8,
    /// Maximum usable frequency, kHz.
    pub muf_khz: u32,
    /// Lowest usable frequency from daytime absorption, kHz (0 at night).
    pub luf_khz: u32,
    /// The mid-point foF2 used, kHz.
    pub fof2_khz: u32,
    /// The sunspot number the flux implies (Covington).
    pub ssn: u16,
    /// Is the Sun up at the path mid-point?
    pub day: bool,
}

/// Where a band sits relative to the path's usable window.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum BandState {
    /// Below the LUF: daytime D-region absorption too strong.
    Absorbed,
    /// Between LUF and MUF: the path is open.
    Open,
    /// Above the MUF: the layer will not reflect it.
    Closed,
}

impl BandState {
    pub fn name(self) -> &'static str {
        match self {
            BandState::Absorbed => "absorbed",
            BandState::Open => "open",
            BandState::Closed => "closed",
        }
    }
    pub fn is_open(self) -> bool {
        matches!(self, BandState::Open)
    }
}

/// An HF band, by a representative dial frequency (kHz).
#[derive(Clone, Copy, Debug)]
pub struct Band {
    pub name: &'static str,
    pub khz: u32,
}

/// The HF amateur bands, lowest first, each at a mid-band dial frequency.
pub const BANDS: [Band; 10] = [
    Band {
        name: "160m",
        khz: 1_900,
    },
    Band {
        name: "80m",
        khz: 3_700,
    },
    Band {
        name: "60m",
        khz: 5_350,
    },
    Band {
        name: "40m",
        khz: 7_100,
    },
    Band {
        name: "30m",
        khz: 10_125,
    },
    Band {
        name: "20m",
        khz: 14_100,
    },
    Band {
        name: "17m",
        khz: 18_100,
    },
    Band {
        name: "15m",
        khz: 21_100,
    },
    Band {
        name: "12m",
        khz: 24_900,
    },
    Band {
        name: "10m",
        khz: 28_300,
    },
];

/// Number of HF bands in [`BANDS`].
pub const NBANDS: usize = BANDS.len();

/// The core estimate for a path at a day-of-year and UTC hour (tenths).
/// `long` picks the long path round the great circle.
fn estimate_hour(a: Point, b: Point, s: Solar, doy: u16, hour_x10: u16, long: bool) -> PathEst {
    let short = geo::distance_km(a, b);
    let dist = if long {
        geo::long_path_km(short)
    } else {
        short
    };
    let mid = geo::midpoint(a, b);
    let dec = solar::declination_deg(doy);
    let subsolar = solar::subsolar_lon_deg(hour_x10);
    let cz = solar::cos_zenith_q15(mid.lat_e6, mid.lon_e6, dec, subsolar);
    let fof2 = iono::fof2_khz(s.sfi_x10, cz, s.kp_x10);
    let (muf, hops, sec) = path::path(dist, fof2);
    let luf = iono::luf_khz(s.sfi_x10, cz, sec, s.kp_x10);
    PathEst {
        dist_km: dist,
        hops,
        muf_khz: muf,
        luf_khz: luf,
        fof2_khz: fof2,
        ssn: iono::ssn_from_sfi_x10(s.sfi_x10),
        day: solar::is_day(cz),
    }
}

/// The short-path estimate at a Unix time (seconds since 1970 UTC).
pub fn estimate(a: Point, b: Point, s: Solar, utc_secs: u32) -> PathEst {
    let (doy, hour) = solar::from_unix(utc_secs);
    estimate_hour(a, b, s, doy, hour, false)
}

/// The long-path estimate at a Unix time.
pub fn estimate_long(a: Point, b: Point, s: Solar, utc_secs: u32) -> PathEst {
    let (doy, hour) = solar::from_unix(utc_secs);
    estimate_hour(a, b, s, doy, hour, true)
}

/// Where a band sits for this estimate.
pub fn band_state(est: &PathEst, dial_khz: u32) -> BandState {
    if dial_khz > est.muf_khz {
        BandState::Closed
    } else if dial_khz < est.luf_khz {
        BandState::Absorbed
    } else {
        BandState::Open
    }
}

/// For each band in [`BANDS`], its state at each of the 24 UTC hours of the
/// given day (short path). `out[band][hour]`.
pub fn band_hours(a: Point, b: Point, s: Solar, doy: u16) -> [[BandState; 24]; NBANDS] {
    let mut out = [[BandState::Closed; 24]; NBANDS];
    for hour in 0u16..24 {
        let est = estimate_hour(a, b, s, doy, hour * 10, false);
        for (bi, band) in BANDS.iter().enumerate() {
            out[bi][hour as usize] = band_state(&est, band.khz);
        }
    }
    out
}

/// For each band, a 24-bit mask of the UTC hours it is open (bit `h` set =
/// open at hour `h`), short path. Handy for the firmware and the web page.
pub fn band_open_mask(a: Point, b: Point, s: Solar, doy: u16) -> [u32; NBANDS] {
    let table = band_hours(a, b, s, doy);
    let mut mask = [0u32; NBANDS];
    for (bi, hours) in table.iter().enumerate() {
        for (h, st) in hours.iter().enumerate() {
            if st.is_open() {
                mask[bi] |= 1 << h;
            }
        }
    }
    mask
}

#[cfg(test)]
mod tests {
    use super::*;

    fn p(g: &[u8]) -> Point {
        grid::to_point(g).unwrap()
    }

    // 2026-06-21 ~12:00 UTC (June solstice, European daytime).
    const JUN_NOON: u32 = 1_781_956_800;
    // 2026-06-21 ~00:00 UTC (night over Europe/N. America).
    const JUN_MIDNIGHT: u32 = 1_781_913_600;

    #[test]
    fn day_and_night_flags_make_sense() {
        // London to Berlin at European midday: Sun up.
        let d = estimate(p(b"IO91"), p(b"JO62"), Solar::new(1200, 20), JUN_NOON);
        assert!(d.day);
        // The same path in the small hours: Sun down.
        let n = estimate(p(b"IO91"), p(b"JO62"), Solar::new(1200, 20), JUN_MIDNIGHT);
        assert!(!n.day);
        // Night LUF is zero; day LUF is not.
        assert_eq!(n.luf_khz, 0);
        assert!(d.luf_khz > 0);
    }

    #[test]
    fn short_path_muf_near_fof2_long_path_much_higher() {
        let s = Solar::new(1500, 20);
        // A short European hop.
        let short = estimate(p(b"IO91"), p(b"JO31"), s, JUN_NOON);
        assert_eq!(short.hops, 1);
        // MUF only a little above foF2 for a near-vertical short path.
        assert!(short.muf_khz < short.fof2_khz * 2);
        // A long DX path: several hops, MUF well above foF2.
        let dx = estimate(p(b"IO91"), p(b"QF56"), s, JUN_NOON); // London-Sydney
        assert!(dx.hops >= 4, "{} hops", dx.hops);
        assert!(dx.muf_khz > dx.fof2_khz * 2, "DX MUF {} kHz", dx.muf_khz);
    }

    #[test]
    fn long_path_is_longer_than_short() {
        let s = Solar::new(1500, 20);
        let a = p(b"FN42");
        let b = p(b"QF56");
        let sh = estimate(a, b, s, JUN_NOON);
        let lp = estimate_long(a, b, s, JUN_NOON);
        assert!(lp.dist_km > sh.dist_km);
    }

    #[test]
    fn band_classification() {
        let est = PathEst {
            dist_km: 3000,
            hops: 1,
            muf_khz: 21_000,
            luf_khz: 5_000,
            fof2_khz: 7_000,
            ssn: 50,
            day: true,
        };
        assert_eq!(band_state(&est, 1_900), BandState::Absorbed); // 160m
        assert_eq!(band_state(&est, 14_100), BandState::Open); // 20m
        assert_eq!(band_state(&est, 28_300), BandState::Closed); // 10m
                                                                 // The LUF/MUF edges are inclusive-open.
        assert_eq!(band_state(&est, 5_000), BandState::Open);
        assert_eq!(band_state(&est, 21_000), BandState::Open);
    }

    #[test]
    fn band_hours_table_is_plausible() {
        // A mid-latitude path, moderate conditions, equinox.
        let a = p(b"FN42"); // New England
        let b = p(b"IO91"); // England
        let s = Solar::new(1300, 20);
        let doy = 81; // ~equinox
        let table = band_hours(a, b, s, doy);
        let mask = band_open_mask(a, b, s, doy);

        // The table and the mask agree.
        for (bi, hours) in table.iter().enumerate() {
            for (h, st) in hours.iter().enumerate() {
                assert_eq!(st.is_open(), mask[bi] & (1 << h) != 0);
            }
        }
        // 40m (index 3) should be open for a good part of the day.
        let open40 = table[3].iter().filter(|s| s.is_open()).count();
        assert!(open40 >= 6, "40m open {open40} h");
        // The low 160m band is never above the MUF; where it is closed it
        // is by absorption, not by being over the MUF.
        for st in table[0] {
            assert_ne!(st, BandState::Closed, "160m should not exceed MUF");
        }
        // Not every band is open all day (there is a real pattern).
        let any_closed = table.iter().flatten().any(|s| !s.is_open());
        assert!(any_closed);
    }

    #[test]
    fn deterministic() {
        let a = p(b"FN42");
        let b = p(b"IO91");
        let s = Solar::new(1300, 20);
        assert_eq!(estimate(a, b, s, JUN_NOON), estimate(a, b, s, JUN_NOON));
        assert_eq!(band_open_mask(a, b, s, 81), band_open_mask(a, b, s, 81));
    }
}
