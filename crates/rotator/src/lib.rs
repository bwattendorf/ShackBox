//! Antenna rotator control for ShackBox, library side.
//!
//! Two jobs, kept apart:
//!
//! - [`gs232`] and [`spid`] turn an az/el target into the bytes a rotator
//!   controller wants, and read a controller's position reply back into an
//!   az/el. The two are the protocols ShackBox speaks: the Yaesu GS-232A/B
//!   ASCII command set and the SPID ROT2PROG binary frame. The firmware
//!   owns the serial port; nothing here does any I/O.
//! - [`track`] turns a wanted bearing (a satellite's az/el track from
//!   `crates/sat`, or a fixed station bearing) into the next target to
//!   command, applying the soft limits, the 360/450 overlap rule (a
//!   bearing in the overlap region can be reached two ways; pick the one
//!   that moves least and does not unwrap the cable), and a deadband so a
//!   jittery az/el source does not make the rotator chase noise.
//!
//! Angles are **centidegrees** (hundredths of a degree, `i32`) throughout
//! the public interface: azimuth 0..=45000 (0..=450 deg), elevation
//! 0..=18000 (0..=180 deg). The firmware converts the `sat` crate's
//! floating-point look angles to centidegrees before calling in, so no
//! float crosses this boundary (the C interface forbids float by value).
//!
//! `no_std`, no allocation, no panics. Nothing transmits and nothing has
//! been tried against a real rotator controller; see `docs/cloud/rotator.md`.

#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod gs232;
pub mod spid;
pub mod track;

/// A rotator target or reading, azimuth and elevation in centidegrees
/// (hundredths of a degree).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct AzEl {
    /// Azimuth, centidegrees. 0 = north, increasing clockwise; may exceed
    /// 36000 on a controller with an overlap range (e.g. a 450 rotator).
    pub az_cdeg: i32,
    /// Elevation, centidegrees above the horizon.
    pub el_cdeg: i32,
}

impl AzEl {
    /// A target in whole degrees.
    pub const fn from_deg(az: i32, el: i32) -> Self {
        AzEl {
            az_cdeg: az * 100,
            el_cdeg: el * 100,
        }
    }
}

/// Round centidegrees to whole degrees, toward nearest, ties away from
/// zero. Used by the GS-232 builders, which carry whole degrees only.
pub(crate) fn cdeg_to_deg_round(cdeg: i32) -> i32 {
    if cdeg >= 0 {
        (cdeg + 50) / 100
    } else {
        (cdeg - 50) / 100
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rounds_centidegrees() {
        assert_eq!(cdeg_to_deg_round(0), 0);
        assert_eq!(cdeg_to_deg_round(449), 4);
        assert_eq!(cdeg_to_deg_round(450), 5);
        assert_eq!(cdeg_to_deg_round(451), 5);
        assert_eq!(cdeg_to_deg_round(18000), 180);
        assert_eq!(cdeg_to_deg_round(-50), -1);
    }

    #[test]
    fn azel_from_deg() {
        assert_eq!(
            AzEl::from_deg(180, 45),
            AzEl {
                az_cdeg: 18000,
                el_cdeg: 4500
            }
        );
    }
}
