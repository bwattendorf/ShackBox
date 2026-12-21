//! Uplink and downlink planning through a pass: FM birds and linear
//! transponders.
//!
//! Library only. Nothing here keys a radio, asks for transmit or touches
//! PTT: it works out the frequencies (and the CTCSS tone) a radio would
//! use, second by second. Whether anything is ever sent on them is the
//! firmware's transmit check (switch, power cap, SWR trip, watchdog).
//!
//! # Doppler
//!
//! The same first-order Doppler as [`crate::look`]: a signal sent at `f`
//! by one end is heard at `f (1 - rr / c)` by the other, where `rr` is
//! the range rate (positive while the range grows). So:
//!
//! - downlink: the ground hears `f_sat (1 - rr / c)`;
//! - uplink: to make the satellite hear `f_sat`, the ground sends
//!   `f_sat / (1 - rr / c)`.
//!
//! While the satellite approaches (`rr < 0`) the downlink is heard high
//! and the uplink is sent low; after closest approach the other way
//! round. The relativistic term (about 1e-10) is left out.
//!
//! # FM birds
//!
//! The satellite listens on a fixed uplink and talks on a fixed downlink:
//! the planner pre-corrects the uplink so the satellite hears its nominal
//! frequency, and gives the downlink as the ground hears it.
//!
//! # Linear transponders and "one true frequency"
//!
//! A linear transponder repeats a slice of uplink passband into the
//! downlink passband, either the same way up (non-inverting: the bottom of
//! the uplink comes out at the bottom of the downlink) or turned over
//! (inverting: the bottom comes out at the top, and USB sent comes back
//! as LSB, which is why inverting birds are worked LSB up, USB down). The
//! operator picks one point in the downlink passband, in the satellite's
//! own frame; the planner keeps that point fixed for the whole pass by
//! moving both the uplink and the downlink every second, so a QSO partner
//! doing the same stays put on the transponder.
//!
//! # Limits
//!
//! Every frequency the planner gives out, nominal or Doppler-shifted, must
//! lie inside an amateur-satellite allocation in the direction it is used
//! ([`SAT_BANDS`]); otherwise the plan is refused, never clamped. Note
//! that this refuses some real transponders whose uplink sits outside
//! the allocations (AO-7's mode B uplink at 432.125-432.175 MHz, say).
//!
//! Frequencies are rounded to the radio's tuning step on request (the
//! IC-705 tunes in 1 Hz steps in SSB and CW; FM channels in 5 kHz and the
//! like). The rounding moves what the satellite hears by at most half a
//! step (times `1 - rr/c`).

use crate::look::{Look, Observer, C_KM_S};
use crate::sgp4::{Error, Sgp4};
use crate::time::days_to_unix_ms;

/// Which way a frequency is used.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Leg {
    /// Earth to space (the ground transmits).
    Up,
    /// Space to Earth (the ground receives).
    Down,
}

/// An amateur-satellite allocation: Hz, both edges included, and the
/// directions allowed in it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SatBand {
    pub lo_hz: u64,
    pub hi_hz: u64,
    pub up: bool,
    pub down: bool,
}

const fn band(lo_hz: u64, hi_hz: u64, up: bool, down: bool) -> SatBand {
    SatBand {
        lo_hz,
        hi_hz,
        up,
        down,
    }
}

/// The amateur-satellite service's bands up to 24 GHz, from the ITU Radio
/// Regulations' table of allocations (Article 5) as summarised in the
/// ARRL's band chart and AMSAT's frequency pages (docs/PROVENANCE.md).
/// Where an allocation is one way only (1260-1270 MHz and 5650-5670 MHz
/// Earth to space, 5830-5850 MHz space to Earth) only that way is
/// allowed. 3400-3410 MHz and 2400-2450 MHz are left as both ways though
/// national rules differ: the radio cannot reach them anyway.
pub const SAT_BANDS: [SatBand; 15] = [
    band(7_000_000, 7_100_000, true, true),
    band(14_000_000, 14_250_000, true, true),
    band(18_068_000, 18_168_000, true, true),
    band(21_000_000, 21_450_000, true, true),
    band(24_890_000, 24_990_000, true, true),
    band(28_000_000, 29_700_000, true, true),
    band(144_000_000, 146_000_000, true, true),
    band(435_000_000, 438_000_000, true, true),
    band(1_260_000_000, 1_270_000_000, true, false),
    band(2_400_000_000, 2_450_000_000, true, true),
    band(3_400_000_000, 3_410_000_000, true, true),
    band(5_650_000_000, 5_670_000_000, true, false),
    band(5_830_000_000, 5_850_000_000, false, true),
    band(10_450_000_000, 10_500_000_000, true, true),
    band(24_000_000_000, 24_050_000_000, true, true),
];

/// Whether `hz` lies in an amateur-satellite band that allows `leg`.
pub fn in_sat_band(hz: u64, leg: Leg) -> bool {
    SAT_BANDS
        .iter()
        .any(|b| hz >= b.lo_hz && hz <= b.hi_hz && if leg == Leg::Up { b.up } else { b.down })
}

/// Whether the IC-705 can transmit on `hz` (its amateur transmit ranges:
/// 1.8-54 MHz, 144-148 MHz, 430-450 MHz; the band plan of the radio's
/// region narrows these further, which is the firmware's table).
pub fn ic705_can_transmit(hz: u64) -> bool {
    (1_800_000..=54_000_000).contains(&hz)
        || (144_000_000..=148_000_000).contains(&hz)
        || (430_000_000..=450_000_000).contains(&hz)
}

/// Whether the IC-705 can receive on `hz` (0.03-199.999 MHz and
/// 400-470 MHz).
pub fn ic705_can_receive(hz: u64) -> bool {
    (30_000..=199_999_999).contains(&hz) || (400_000_000..=470_000_000).contains(&hz)
}

/// Largest tuning step accepted, Hz.
pub const MAX_STEP_HZ: u32 = 100_000;

/// Round `hz` to the nearest multiple of `step_hz` (halves away from
/// zero). A step of 0 or 1 is 1 Hz. `None` for a negative, non-finite or
/// absurd frequency (over 1 THz).
pub fn round_to_step(hz: f64, step_hz: u32) -> Option<u64> {
    if !hz.is_finite() || !(0.0..=1e12).contains(&hz) {
        return None;
    }
    let step = f64::from(step_hz.max(1));
    let k = libm::floor(hz / step + 0.5);
    // In range: 1e12 / 1 is well inside u64 and exactly representable.
    Some((k * step) as u64)
}

/// Doppler factor `1 - rr / c` for a range rate in km/s.
pub fn doppler_factor(range_rate_km_s: f64) -> f64 {
    1.0 - range_rate_km_s / C_KM_S
}

/// What the ground sends so the satellite hears `f_sat_hz`.
pub fn uplink_for(f_sat_hz: f64, range_rate_km_s: f64) -> f64 {
    f_sat_hz / doppler_factor(range_rate_km_s)
}

/// What the ground hears from a satellite sending `f_sat_hz`.
pub fn downlink_heard(f_sat_hz: f64, range_rate_km_s: f64) -> f64 {
    f_sat_hz * doppler_factor(range_rate_km_s)
}

/// A satellite's transponder, in the satellite's frame.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Transponder {
    /// FM repeater: one uplink, one downlink, an optional CTCSS tone on
    /// the uplink (tenths of a hertz, 0 for none).
    Fm {
        up_hz: u64,
        dn_hz: u64,
        ctcss_dhz: u16,
    },
    /// Linear transponder: uplink and downlink passbands of the same
    /// width, turned over or not.
    Linear {
        up_lo_hz: u64,
        up_hi_hz: u64,
        dn_lo_hz: u64,
        dn_hi_hz: u64,
        inverting: bool,
    },
}

/// Why a plan was refused.
#[derive(Debug, Clone, Copy, PartialEq)]
pub enum PlanError {
    /// A frequency outside the amateur-satellite bands for that direction.
    OutsideSatBand(Leg),
    /// The chosen point is outside the transponder's downlink passband.
    OutsidePassband,
    /// Passband edges reversed or the two passbands differ in width.
    BadPassband,
    /// The CTCSS tone is not one of the 50 standard tones.
    BadTone,
    /// Tuning step over [`MAX_STEP_HZ`].
    BadStep,
    /// A range rate that is not a number or not believable (over 20 km/s).
    BadRangeRate,
    /// The orbit model stopped (a decayed satellite, say).
    Orbit(Error),
}

/// Fastest believable range rate, km/s (Earth escape plus Earth rotation
/// is under 12 km/s).
const MAX_RANGE_RATE: f64 = 20.0;

/// The frequencies for one moment.
#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct Freqs {
    /// Days since 1970 (0 when worked out from a bare range rate).
    pub t: f64,
    pub unix_ms: i64,
    pub az_deg: f64,
    pub el_deg: f64,
    pub range_rate_km_s: f64,
    /// Ground transmit frequency (rounded), Hz.
    pub up_hz: u64,
    /// Ground receive frequency (rounded), Hz.
    pub dn_hz: u64,
    /// CTCSS tone on the uplink, tenths of a hertz (0: none).
    pub ctcss_dhz: u16,
    /// What the satellite hears from `up_hz`.
    pub up_sat_hz: f64,
    /// Which satellite-frame downlink frequency `dn_hz` is tuned to.
    pub dn_sat_hz: f64,
}

/// A plan for one transponder: the point in it and the tuning step.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Planner {
    xp: Transponder,
    /// Satellite-frame uplink and downlink being kept fixed.
    up_sat: f64,
    dn_sat: f64,
    step_hz: u32,
}

fn check_step(step_hz: u32) -> Result<(), PlanError> {
    if step_hz > MAX_STEP_HZ {
        Err(PlanError::BadStep)
    } else {
        Ok(())
    }
}

impl Planner {
    /// An FM bird. The nominal uplink and downlink must lie in the
    /// amateur-satellite bands; the tone, if any, must be a standard one.
    pub fn fm(up_hz: u64, dn_hz: u64, ctcss_dhz: u16, step_hz: u32) -> Result<Planner, PlanError> {
        check_step(step_hz)?;
        if !in_sat_band(up_hz, Leg::Up) {
            return Err(PlanError::OutsideSatBand(Leg::Up));
        }
        if !in_sat_band(dn_hz, Leg::Down) {
            return Err(PlanError::OutsideSatBand(Leg::Down));
        }
        if ctcss_dhz != 0 && tonesq::tables::ctcss_index(ctcss_dhz).is_none() {
            return Err(PlanError::BadTone);
        }
        Ok(Planner {
            xp: Transponder::Fm {
                up_hz,
                dn_hz,
                ctcss_dhz,
            },
            up_sat: up_hz as f64,
            dn_sat: dn_hz as f64,
            step_hz,
        })
    }

    /// A linear transponder, worked at `dn_sat_hz` in the downlink
    /// passband (the satellite's frame). Both passbands must lie wholly in
    /// the amateur-satellite bands and be the same width.
    pub fn linear(
        up_lo_hz: u64,
        up_hi_hz: u64,
        dn_lo_hz: u64,
        dn_hi_hz: u64,
        inverting: bool,
        dn_sat_hz: u64,
        step_hz: u32,
    ) -> Result<Planner, PlanError> {
        check_step(step_hz)?;
        if up_lo_hz > up_hi_hz || dn_lo_hz > dn_hi_hz || up_hi_hz - up_lo_hz != dn_hi_hz - dn_lo_hz
        {
            return Err(PlanError::BadPassband);
        }
        if !in_sat_band(up_lo_hz, Leg::Up) || !in_sat_band(up_hi_hz, Leg::Up) {
            return Err(PlanError::OutsideSatBand(Leg::Up));
        }
        if !in_sat_band(dn_lo_hz, Leg::Down) || !in_sat_band(dn_hi_hz, Leg::Down) {
            return Err(PlanError::OutsideSatBand(Leg::Down));
        }
        let mut p = Planner {
            xp: Transponder::Linear {
                up_lo_hz,
                up_hi_hz,
                dn_lo_hz,
                dn_hi_hz,
                inverting,
            },
            up_sat: 0.0,
            dn_sat: 0.0,
            step_hz,
        };
        p.set_point(dn_sat_hz)?;
        Ok(p)
    }

    /// The transponder.
    pub fn transponder(&self) -> Transponder {
        self.xp
    }

    /// The tuning step, Hz (0 and 1 both mean 1 Hz).
    pub fn step_hz(&self) -> u32 {
        self.step_hz
    }

    /// Change the tuning step.
    pub fn set_step(&mut self, step_hz: u32) -> Result<(), PlanError> {
        check_step(step_hz)?;
        self.step_hz = step_hz;
        Ok(())
    }

    /// The uplink's CTCSS tone, tenths of a hertz (0: none).
    pub fn ctcss_dhz(&self) -> u16 {
        match self.xp {
            Transponder::Fm { ctcss_dhz, .. } => ctcss_dhz,
            Transponder::Linear { .. } => 0,
        }
    }

    /// A phase-continuous generator for the uplink's CTCSS tone
    /// (crates/tonesq), at `rate` Hz and peak `amplitude`. `None` when the
    /// bird needs no tone or tonesq refuses the rate. It only makes
    /// samples: sending them is the firmware's transmit path.
    pub fn tone_encoder(&self, rate: u32, amplitude: i16) -> Option<tonesq::encode::CtcssTx> {
        match self.ctcss_dhz() {
            0 => None,
            t => tonesq::encode::CtcssTx::new(rate, t, amplitude),
        }
    }

    /// The satellite-frame uplink and downlink kept fixed.
    pub fn sat_frame(&self) -> (f64, f64) {
        (self.up_sat, self.dn_sat)
    }

    /// Move the "one true frequency" of a linear transponder to
    /// `dn_sat_hz` (satellite frame). Refused for an FM bird (its
    /// frequencies are fixed) and outside the passband; the plan is
    /// unchanged when refused.
    pub fn set_point(&mut self, dn_sat_hz: u64) -> Result<(), PlanError> {
        let Transponder::Linear {
            up_lo_hz,
            up_hi_hz,
            dn_lo_hz,
            dn_hi_hz,
            inverting,
        } = self.xp
        else {
            return Err(PlanError::OutsidePassband);
        };
        if dn_sat_hz < dn_lo_hz || dn_sat_hz > dn_hi_hz {
            return Err(PlanError::OutsidePassband);
        }
        let off = dn_sat_hz - dn_lo_hz;
        let up = if inverting {
            up_hi_hz - off
        } else {
            up_lo_hz + off
        };
        self.dn_sat = dn_sat_hz as f64;
        self.up_sat = up as f64;
        Ok(())
    }

    /// For a linear transponder: the satellite-frame downlink that a
    /// ground receiver tuned to `heard_hz` is listening to at this range
    /// rate (to move the point to where the operator tuned by ear, then
    /// [`Planner::set_point`] with it). `None` if the range rate is bad.
    pub fn point_from_heard(heard_hz: u64, range_rate_km_s: f64) -> Option<u64> {
        if !range_rate_km_s.is_finite() || range_rate_km_s.abs() > MAX_RANGE_RATE {
            return None;
        }
        round_to_step(heard_hz as f64 / doppler_factor(range_rate_km_s), 1)
    }

    /// The frequencies at a range rate (km/s).
    pub fn at_range_rate(&self, range_rate_km_s: f64) -> Result<Freqs, PlanError> {
        if !range_rate_km_s.is_finite() || range_rate_km_s.abs() > MAX_RANGE_RATE {
            return Err(PlanError::BadRangeRate);
        }
        let k = doppler_factor(range_rate_km_s);
        let up = round_to_step(self.up_sat / k, self.step_hz)
            .ok_or(PlanError::OutsideSatBand(Leg::Up))?;
        let dn = round_to_step(self.dn_sat * k, self.step_hz)
            .ok_or(PlanError::OutsideSatBand(Leg::Down))?;
        if !in_sat_band(up, Leg::Up) {
            return Err(PlanError::OutsideSatBand(Leg::Up));
        }
        if !in_sat_band(dn, Leg::Down) {
            return Err(PlanError::OutsideSatBand(Leg::Down));
        }
        let ctcss_dhz = self.ctcss_dhz();
        Ok(Freqs {
            range_rate_km_s,
            up_hz: up,
            dn_hz: dn,
            ctcss_dhz,
            up_sat_hz: up as f64 * k,
            dn_sat_hz: dn as f64 / k,
            ..Freqs::default()
        })
    }

    /// The frequencies for a look at `t` (days since 1970).
    pub fn at_look(&self, look: &Look, t: f64) -> Result<Freqs, PlanError> {
        let mut f = self.at_range_rate(look.range_rate_km_s)?;
        f.t = t;
        f.unix_ms = days_to_unix_ms(t);
        f.az_deg = look.az_deg;
        f.el_deg = look.el_deg;
        Ok(f)
    }

    /// Propagate and plan at `t` (days since 1970).
    pub fn at(&self, sat: &Sgp4, obs: &Observer, t: f64) -> Result<Freqs, PlanError> {
        let l = obs.look(sat, t).map_err(PlanError::Orbit)?;
        self.at_look(&l, t)
    }

    /// The frequencies every `step_s` seconds from `from` to `to` (days
    /// since 1970; the last point at `to`), at most `out.len()` points.
    /// Returns how many were written. Stops at the first refused point.
    /// `step_s` below 0.1 s or `to < from` writes nothing.
    pub fn plan(
        &self,
        sat: &Sgp4,
        obs: &Observer,
        from: f64,
        to: f64,
        step_s: f64,
        out: &mut [Freqs],
    ) -> Result<usize, PlanError> {
        if step_s.is_nan() || step_s < 0.1 || to.is_nan() || from.is_nan() || to < from {
            return Ok(0);
        }
        let step = step_s / 86_400.0;
        let mut n = 0usize;
        let mut i = 0u32;
        for slot in out.iter_mut() {
            let mut t = from + f64::from(i) * step;
            let last = t >= to;
            if last {
                t = to;
            }
            *slot = self.at(sat, obs, t)?;
            n += 1;
            i = i.saturating_add(1);
            if last {
                break;
            }
        }
        Ok(n)
    }
}
