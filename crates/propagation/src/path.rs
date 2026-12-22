//! Path geometry and the secant law: how many hops a path takes and how
//! much the oblique geometry raises the usable frequency above the
//! vertical critical frequency.
//!
//! The maximum usable frequency of a path is `MUF = foF2 * sec(phi)`, with
//! `phi` the angle of incidence at the reflecting layer (the secant law;
//! ITU-R P.1240, K. Davies "Ionospheric Radio" 1990). For a single hop of
//! ground range `d` reflecting at height `h` over an Earth of radius `R`:
//!
//! ```text
//!   gamma = d / (2 R)                      (half-hop Earth-centre angle)
//!   Delta = atan2(cos gamma - R/(R+h), sin gamma)   (take-off elevation)
//!   phi   = asin( R cos(Delta) / (R + h) )          (incidence at layer)
//!   sec(phi) = 1 / cos(phi)
//! ```
//!
//! A path longer than one hop can reach is split into equal hops; the path
//! MUF is then the single-hop MUF of one of those hops. Reflection is taken
//! at a mean F2 height of 300 km.

use libm::{acos, asin, atan2, cos};

const R_KM: f64 = 6371.0;
const H_KM: f64 = 300.0;

/// `sec(phi)` for one hop of the given ground range (km), in thousandths
/// (1000 is vertical incidence). At least 1000.
pub fn single_hop_sec_x1000(ground_km: f64) -> u32 {
    let gamma = (ground_km / 2.0) / R_KM;
    let ratio = R_KM / (R_KM + H_KM);
    let delta = atan2(cos(gamma) - ratio, libm::sin(gamma));
    let sin_phi = (ratio * cos(delta)).clamp(0.0, 1.0);
    let phi = asin(sin_phi);
    let sec = 1.0 / cos(phi);
    (sec * 1000.0 + 0.5) as u32
}

/// The longest ground range a single F2 hop can span, km (the ray leaves
/// at the horizon, take-off angle zero).
pub fn max_hop_km() -> u32 {
    let gamma = acos(R_KM / (R_KM + H_KM));
    (2.0 * R_KM * gamma + 0.5) as u32
}

/// How many equal hops a path of this ground range takes (at least 1).
pub fn hops(dist_km: u32) -> u8 {
    if dist_km == 0 {
        return 1;
    }
    let max = max_hop_km().max(1);
    let n = dist_km.div_ceil(max);
    n.clamp(1, 255) as u8
}

/// The path MUF (kHz), the hop count and the per-hop `sec(phi)` (x1000)
/// for a ground range and a mid-point foF2.
pub fn path(dist_km: u32, fof2_khz: u32) -> (u32, u8, u32) {
    let n = hops(dist_km);
    let ground = f64::from(dist_km) / f64::from(n);
    let sec_x1000 = single_hop_sec_x1000(ground);
    let muf = (u64::from(fof2_khz) * u64::from(sec_x1000) / 1000) as u32;
    (muf, n, sec_x1000)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn vertical_incidence_at_zero_range() {
        // Straight up: sec(phi) = 1, so the MUF equals foF2.
        assert_eq!(single_hop_sec_x1000(0.0), 1000);
        let (muf, n, sec) = path(0, 7_000);
        assert_eq!((muf, n, sec), (7_000, 1, 1000));
    }

    #[test]
    fn secant_law_worked_example_3000km() {
        // Davies/ITU: the MUF factor M(3000)F2 for a 3000 km hop at a
        // 300 km layer is about 3.0-3.4. Hand value here ~3.28.
        let sec = single_hop_sec_x1000(3000.0);
        assert!((3_000..=3_400).contains(&sec), "M(3000) = {sec}/1000");
        // So a 3000 km path over a 7 MHz foF2 opens to ~23 MHz.
        let (muf, hops, _) = path(3000, 7_000);
        assert_eq!(hops, 1);
        assert!((21_000..=24_000).contains(&muf), "MUF {muf} kHz");
    }

    #[test]
    fn longer_single_hops_give_a_bigger_factor() {
        let mut prev = single_hop_sec_x1000(0.0);
        for d in [200.0, 500.0, 1000.0, 2000.0, 3000.0, 3800.0] {
            let s = single_hop_sec_x1000(d);
            assert!(s >= prev, "sec not monotone at {d}: {s} < {prev}");
            prev = s;
        }
        // The one-hop factor never runs away (incidence stays below 90).
        assert!(single_hop_sec_x1000(3800.0) < 4_000);
    }

    #[test]
    fn max_hop_is_about_3800km() {
        let m = max_hop_km();
        assert!((3_700..=3_950).contains(&m), "max hop {m} km");
    }

    #[test]
    fn long_paths_take_several_hops() {
        assert_eq!(hops(0), 1);
        assert_eq!(hops(1000), 1);
        assert_eq!(hops(max_hop_km()), 1);
        assert_eq!(hops(max_hop_km() + 1), 2);
        assert_eq!(hops(12_000), 4);
        // A 20 000 km path: a handful of hops, MUF still well above foF2.
        let (muf, n, _) = path(20_000, 8_000);
        assert!((5..=7).contains(&n), "{n} hops");
        assert!(muf > 20_000, "long-path MUF {muf} kHz");
    }

    #[test]
    fn angles_stay_sane() {
        // Internal sanity: take-off elevation at the max hop is ~0.
        let gamma = acos(R_KM / (R_KM + H_KM));
        let delta = atan2(cos(gamma) - R_KM / (R_KM + H_KM), libm::sin(gamma));
        assert!(delta.abs() < 0.01, "delta {} rad", delta);
    }
}
