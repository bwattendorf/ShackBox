//! Where to point: the observer, Earth-fixed coordinates, look angles,
//! the point under the satellite and Doppler.
//!
//! The observer is on the WGS-84 ellipsoid (GPS latitude, longitude and
//! height above the ellipsoid). SGP4's TEME frame is turned into the
//! Earth-fixed frame by Greenwich mean sidereal time only; polar motion
//! (under 15 m) and the equation of the equinoxes (under about 1.2 s of
//! rotation, ~0.5 km at the equator) are left out, both well below what
//! a pointing or Doppler display needs.

use crate::sgp4::{Error, Sgp4, State};
use crate::time::gmst;
use core::f64::consts::PI;

/// WGS-84 equatorial radius (km) and flattening.
pub const WGS84_A: f64 = 6378.137;
pub const WGS84_F: f64 = 1.0 / 298.257_223_563;
/// Earth's rotation rate, rad/s.
pub const OMEGA_E: f64 = 7.292_115_146_706_979e-5;
/// Speed of light, km/s.
pub const C_KM_S: f64 = 299_792.458;
const DEG: f64 = PI / 180.0;

/// Where the station is.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Observer {
    pub lat_rad: f64,
    pub lon_rad: f64,
    pub height_km: f64,
    ecef: [f64; 3],
}

impl Observer {
    /// From degrees and metres above the WGS-84 ellipsoid. `None` if the
    /// latitude is outside -90..90, the longitude outside -180..360, or
    /// the height outside -1 km..100 km.
    pub fn new(lat_deg: f64, lon_deg: f64, height_m: f64) -> Option<Observer> {
        if !(-90.0..=90.0).contains(&lat_deg)
            || !(-180.0..=360.0).contains(&lon_deg)
            || !(-1000.0..=100_000.0).contains(&height_m)
        {
            return None;
        }
        let lat = lat_deg * DEG;
        let lon = lon_deg * DEG;
        let h = height_m / 1000.0;
        Some(Observer {
            lat_rad: lat,
            lon_rad: lon,
            height_km: h,
            ecef: geodetic_to_ecef(lat, lon, h),
        })
    }

    /// The observer's Earth-fixed position, km.
    pub fn ecef(&self) -> [f64; 3] {
        self.ecef
    }

    /// Look angles to a satellite state given in TEME at `days` (since 1970).
    pub fn look_at(&self, st: &State, days: f64) -> Look {
        let (r, v) = teme_to_ecef(st, gmst(days));
        let rho = [
            r[0] - self.ecef[0],
            r[1] - self.ecef[1],
            r[2] - self.ecef[2],
        ];
        let (sl, cl) = (libm::sin(self.lat_rad), libm::cos(self.lat_rad));
        let (so, co) = (libm::sin(self.lon_rad), libm::cos(self.lon_rad));
        let south = sl * co * rho[0] + sl * so * rho[1] - cl * rho[2];
        let east = -so * rho[0] + co * rho[1];
        let up = cl * co * rho[0] + cl * so * rho[1] + sl * rho[2];
        let range = libm::sqrt(rho[0] * rho[0] + rho[1] * rho[1] + rho[2] * rho[2]);
        let el = libm::asin((up / range).clamp(-1.0, 1.0));
        let mut az = libm::atan2(east, -south);
        if az < 0.0 {
            az += 2.0 * PI;
        }
        // -0.0 or a tiny negative wraps to exactly 2π: keep 0..360.
        if az >= 2.0 * PI {
            az -= 2.0 * PI;
        }
        // The observer does not move in the Earth-fixed frame.
        let range_rate = (rho[0] * v[0] + rho[1] * v[1] + rho[2] * v[2]) / range;
        let (lat, lon, alt) = ecef_to_geodetic(r);
        Look {
            az_deg: az / DEG,
            el_deg: el / DEG,
            range_km: range,
            range_rate_km_s: range_rate,
            sat_lat_deg: lat / DEG,
            sat_lon_deg: lon / DEG,
            sat_alt_km: alt,
        }
    }

    /// Propagate and look, at `days` since 1970.
    pub fn look(&self, sat: &Sgp4, days: f64) -> Result<Look, Error> {
        let st = sat.at_days(days)?;
        Ok(self.look_at(&st, days))
    }
}

/// What the observer sees.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Look {
    /// Azimuth from true north, clockwise, 0..360.
    pub az_deg: f64,
    /// Elevation above the horizon (geodetic), -90..90.
    pub el_deg: f64,
    pub range_km: f64,
    /// Rate of change of range: negative while approaching.
    pub range_rate_km_s: f64,
    /// The point under the satellite (geodetic) and its height.
    pub sat_lat_deg: f64,
    pub sat_lon_deg: f64,
    pub sat_alt_km: f64,
}

impl Look {
    /// The frequency heard on the ground for a downlink sent at
    /// `downlink_hz`: f (1 - range rate / c). Higher while approaching.
    pub fn rx_freq_hz(&self, downlink_hz: f64) -> f64 {
        doppler_rx(downlink_hz, self.range_rate_km_s)
    }
}

/// Received frequency for a transmitter at `f_hz` moving away at
/// `range_rate_km_s` (first order; the relativistic term is about 1e-10).
pub fn doppler_rx(f_hz: f64, range_rate_km_s: f64) -> f64 {
    f_hz * (1.0 - range_rate_km_s / C_KM_S)
}

/// Geodetic (radians, km) to Earth-fixed (km).
pub fn geodetic_to_ecef(lat: f64, lon: f64, h: f64) -> [f64; 3] {
    let e2 = WGS84_F * (2.0 - WGS84_F);
    let s = libm::sin(lat);
    let n = WGS84_A / libm::sqrt(1.0 - e2 * s * s);
    let c = libm::cos(lat);
    [
        (n + h) * c * libm::cos(lon),
        (n + h) * c * libm::sin(lon),
        (n * (1.0 - e2) + h) * s,
    ]
}

/// Earth-fixed (km) to geodetic: latitude and longitude in radians
/// (longitude -π..π), height in km. Fixed-point iteration on latitude,
/// converged to well under a millimetre for heights from the ground to
/// geostationary orbit; at the poles the longitude is 0.
pub fn ecef_to_geodetic(r: [f64; 3]) -> (f64, f64, f64) {
    let e2 = WGS84_F * (2.0 - WGS84_F);
    let p = libm::sqrt(r[0] * r[0] + r[1] * r[1]);
    let lon = if p > 0.0 {
        libm::atan2(r[1], r[0])
    } else {
        0.0
    };
    let mut lat = libm::atan2(r[2], p * (1.0 - e2));
    let mut n = WGS84_A;
    for _ in 0..8 {
        let s = libm::sin(lat);
        n = WGS84_A / libm::sqrt(1.0 - e2 * s * s);
        lat = libm::atan2(r[2] + n * e2 * s, p);
    }
    let s = libm::sin(lat);
    let c = libm::cos(lat);
    // Height: the form that stays well-conditioned near the poles.
    let h = if c.abs() > 1e-3 {
        p / c - n
    } else {
        r[2] / s - n * (1.0 - e2)
    };
    (lat, lon, h)
}

/// TEME position and velocity to Earth-fixed, by the sidereal angle.
pub fn teme_to_ecef(st: &State, gmst_rad: f64) -> ([f64; 3], [f64; 3]) {
    let (s, c) = (libm::sin(gmst_rad), libm::cos(gmst_rad));
    let r = [
        c * st.r[0] + s * st.r[1],
        -s * st.r[0] + c * st.r[1],
        st.r[2],
    ];
    let vr = [
        c * st.v[0] + s * st.v[1],
        -s * st.v[0] + c * st.v[1],
        st.v[2],
    ];
    // Take out the Earth's turning: v_fixed = R v - omega x r_fixed.
    let v = [vr[0] + OMEGA_E * r[1], vr[1] - OMEGA_E * r[0], vr[2]];
    (r, v)
}
