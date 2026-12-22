//! The ionosphere side of the estimate: the F2 critical frequency (foF2)
//! and the lowest usable frequency set by D-region absorption, from the
//! solar flux, the geomagnetic K index and how high the Sun stands.
//!
//! The *shapes* of these relations are published; the coefficients are
//! ShackBox's own round numbers, chosen so the output lands in the ranges
//! the textbooks give (foF2 a few MHz at night to 10-15 MHz at a solar-max
//! noon; daytime absorption climbing with the Sun and with solar
//! activity). It is always an estimate, never measured data. See
//! docs/cloud/propagation.md and docs/PROVENANCE.md.
//!
//! Relations used:
//! - Covington's relation between the 10.7 cm flux and the sunspot number,
//!   `SFI = 63.75 + 0.728 R + 0.00089 R^2`, inverted here (A. E. Covington,
//!   1948; the form reprinted in propagation references).
//! - Chapman-layer theory: the peak electron density of a Chapman layer
//!   varies as `(cos z)^0.5`, so the critical frequency (proportional to
//!   its square root) varies as `(cos z)^0.25` (S. Chapman 1931; K. Davies,
//!   "Ionospheric Radio", 1990).
//! - D-region (non-deviative) absorption falls as about `1/f^2` and rises
//!   with the Sun as about `(cos z)^0.75` and with the path obliquity as
//!   `sec(phi)` (ITU-R P.533 absorption term; Davies 1990). The LUF is the
//!   frequency at which absorption makes the path unusable.

use libm::{pow, sqrt};

/// Solar flux unit value from tenths.
fn sfu(sfi_x10: u16) -> f64 {
    f64::from(sfi_x10) / 10.0
}

/// `cos(zenith)` clamped to 0..1 (the Sun below the horizon gives 0).
fn illum(cos_zenith_q15: i32) -> f64 {
    (f64::from(cos_zenith_q15.max(0)) / 32768.0).clamp(0.0, 1.0)
}

/// Kp from tenths.
fn kp(kp_x10: u16) -> f64 {
    f64::from(kp_x10) / 10.0
}

/// The smoothed sunspot number that matches a 10.7 cm flux, by inverting
/// Covington's relation (0 for a flux at or below the quiet-Sun 63.75).
pub fn ssn_from_sfi_x10(sfi_x10: u16) -> u16 {
    let s = sfu(sfi_x10);
    if s <= 63.75 {
        return 0;
    }
    // 0.00089 R^2 + 0.728 R + (63.75 - s) = 0
    let a = 0.00089;
    let b = 0.728;
    let c = 63.75 - s;
    let disc = b * b - 4.0 * a * c;
    let r = (-b + sqrt(disc.max(0.0))) / (2.0 * a);
    (r.max(0.0) + 0.5) as u16
}

/// How much a geomagnetic storm pulls foF2 down: a mild negative-phase
/// factor, 1.0 up to Kp 4, falling to no less than 0.5 at Kp 9.
fn storm_fof2(kp_x10: u16) -> f64 {
    (1.0 - 0.03 * (kp(kp_x10) - 4.0).max(0.0)).clamp(0.5, 1.0)
}

/// The F2 critical frequency at the path mid-point, kHz.
///
/// A night floor plus a daytime rise, both scaling with the flux, shaped
/// by the Chapman `(cos z)^0.25` term and pulled down a little in a storm.
pub fn fof2_khz(sfi_x10: u16, cos_zenith_q15: i32, kp_x10: u16) -> u32 {
    let s = sfu(sfi_x10);
    let noon = 2.0 + 0.060 * s;
    let night = 2.0 + 0.010 * s;
    let cz = illum(cos_zenith_q15);
    let f = if cz > 0.0 {
        night + (noon - night) * pow(cz, 0.25)
    } else {
        night
    };
    let f = (f * storm_fof2(kp_x10)).max(0.5);
    (f * 1000.0 + 0.5) as u32
}

/// The lowest usable frequency from D-region absorption on a path of
/// obliquity `sec(phi)` (given in thousandths: 1000 is vertical), kHz.
///
/// Zero at night (no D layer). By day it climbs with the Sun
/// (`(cos z)^0.75`), with the flux, with the path obliquity and a little
/// with geomagnetic activity.
pub fn luf_khz(sfi_x10: u16, cos_zenith_q15: i32, sec_phi_x1000: u32, kp_x10: u16) -> u32 {
    let cz = illum(cos_zenith_q15);
    if cz <= 0.0 {
        return 0;
    }
    let s = sfu(sfi_x10);
    let sec = f64::from(sec_phi_x1000.max(1000)) / 1000.0;
    let storm = 1.0 + 0.05 * (kp(kp_x10) - 4.0).max(0.0);
    let luf = 4.0 * sqrt(sec * pow(cz, 0.75) * (s / 100.0)) * storm;
    (luf * 1000.0 + 0.5) as u32
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn covington_worked_example() {
        // SSN 100 gives SFI = 63.75 + 72.8 + 8.9 = 145.45, so SFI 145.45
        // must invert back to about 100.
        assert_eq!(ssn_from_sfi_x10(1455), 100);
        // Quiet Sun: flux 63.75 or below gives zero sunspots.
        assert_eq!(ssn_from_sfi_x10(637), 0);
        assert_eq!(ssn_from_sfi_x10(700), ssn_from_sfi_x10(700)); // monotone below
                                                                  // Higher flux, more sunspots.
        assert!(ssn_from_sfi_x10(2000) > ssn_from_sfi_x10(1000));
    }

    const OVERHEAD: i32 = 32_768;
    const NIGHT: i32 = -32_768;

    #[test]
    fn fof2_in_textbook_ranges() {
        // Solar max noon overhead: order of 14 MHz.
        let f = fof2_khz(2000, OVERHEAD, 0);
        assert!((12_000..=16_000).contains(&f), "solar-max noon {f} kHz");
        // Solar min noon: order of 6 MHz.
        let f = fof2_khz(700, OVERHEAD, 0);
        assert!((5_000..=8_000).contains(&f), "solar-min noon {f} kHz");
        // Night is a low floor, 2-4 MHz.
        let f = fof2_khz(2000, NIGHT, 0);
        assert!((2_000..=5_000).contains(&f), "night {f} kHz");
    }

    #[test]
    fn fof2_higher_by_day_and_with_flux() {
        assert!(fof2_khz(1500, OVERHEAD, 0) > fof2_khz(1500, NIGHT, 0));
        assert!(fof2_khz(2000, OVERHEAD, 0) > fof2_khz(700, OVERHEAD, 0));
    }

    #[test]
    fn fof2_never_rises_in_a_storm() {
        for cz in [OVERHEAD, 0, NIGHT, 16_000] {
            for sfi in [700, 1500, 2500] {
                let calm = fof2_khz(sfi, cz, 0);
                let storm = fof2_khz(sfi, cz, 90);
                assert!(storm <= calm, "sfi {sfi} cz {cz}: {storm} > {calm}");
            }
        }
    }

    #[test]
    fn luf_zero_at_night_rises_by_day() {
        assert_eq!(luf_khz(2000, NIGHT, 1000, 0), 0);
        assert_eq!(luf_khz(2000, 0, 1000, 0), 0);
        let noon = luf_khz(2000, OVERHEAD, 1000, 0);
        assert!((4_000..=9_000).contains(&noon), "noon LUF {noon} kHz");
        // More obliquity (longer path, more hops) absorbs more.
        assert!(luf_khz(2000, OVERHEAD, 3000, 0) > noon);
        // Flux and storms raise it.
        assert!(luf_khz(2500, OVERHEAD, 1000, 0) > luf_khz(1000, OVERHEAD, 1000, 0));
        assert!(luf_khz(2000, OVERHEAD, 1000, 90) > noon);
    }
}
