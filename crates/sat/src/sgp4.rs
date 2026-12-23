//! SGP4/SDP4 orbit propagation.
//!
//! Written from the published model: Hoots and Roehrich, "Models for
//! Propagation of NORAD Element Sets", Spacetrack Report #3 (1980), with the
//! corrections and conventions of Vallado, Crawford, Hujsak and Kelso,
//! "Revisiting Spacetrack Report #3", AIAA 2006-6753 (WGS-72 constants,
//! the "improved" operation mode, error codes, Kepler iteration limits).
//! Checked against that paper's published verification output.
//!
//! Orbits with a period of 225 minutes or more get the deep-space terms of
//! SDP4 ([`crate::deep`]): lunar and solar perturbations and the 12- and
//! 24-hour resonances (geostationary, Molniya, high elliptical).
//!
//! Everything is `f64`. With `f32` (24-bit mantissa): a day count since
//! 1970 (about 20,000) would step in 2.4e-3 days, over three minutes; even
//! minutes since the epoch would step in about 0.04 s a few days out (0.3
//! km of ISS travel); a 7000 km position would step in about 0.4 m; and
//! the model's many differences of nearly equal terms lose more digits on
//! top. Doppler at 435 MHz needs range rate to a few m/s. The Cortex-A9's
//! VFPv3 does doubles in hardware, so `f64` costs little there.
//!
//! Output is in the TEME frame (true equator, mean equinox of date), km and
//! km/s, as the model defines.

use crate::deep::{Deep, Epoch, Mean};
use crate::time::gmst;
use crate::tle::Tle;
use core::f64::consts::{PI, TAU};

/// WGS-72 constants, as SGP4's element sets are fitted with.
pub const MU: f64 = 398_600.8; // km^3/s^2
pub const RE: f64 = 6378.135; // km
pub const J2: f64 = 0.001_082_616;
pub const J3: f64 = -0.000_002_538_81;
pub const J4: f64 = -0.000_001_655_97;
const J3OJ2: f64 = J3 / J2;
const X2O3: f64 = 2.0 / 3.0;
const DEG: f64 = PI / 180.0;
const MIN_PER_DAY: f64 = 1440.0;

/// sqrt(mu) in earth radii^1.5 per minute.
fn xke() -> f64 {
    60.0 / libm::sqrt(RE * RE * RE / MU)
}

/// Why propagation failed (the codes of Vallado et al. 2006).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    /// 1: mean eccentricity out of 0 <= e < 1.
    Eccentricity,
    /// 2: mean motion below zero.
    MeanMotion,
    /// 3: perturbed eccentricity out of range (deep space only).
    PerturbedEccentricity,
    /// 4: semi-latus rectum below zero.
    SemiLatusRectum,
    /// 6: radius below one earth radius: the satellite has decayed.
    Decayed,
}

/// Mean elements in model units.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Elements {
    /// Days since 1970-01-01 UTC.
    pub epoch: f64,
    /// B* drag term, 1/earth radii.
    pub bstar: f64,
    pub ecc: f64,
    /// Argument of perigee, inclination, mean anomaly and right ascension
    /// of the ascending node, radians.
    pub argp: f64,
    pub incl: f64,
    pub mean_anomaly: f64,
    pub raan: f64,
    /// Mean motion as the element set gives it (Kozai), radians/minute.
    pub no_kozai: f64,
}

impl Elements {
    /// The element set's values in model units.
    pub fn from_tle(tle: &Tle) -> Elements {
        Elements {
            epoch: tle.epoch_unix_days,
            bstar: tle.bstar,
            ecc: tle.ecc,
            argp: tle.argp_deg * DEG,
            incl: tle.incl_deg * DEG,
            mean_anomaly: tle.mean_anomaly_deg * DEG,
            no_kozai: tle.mean_motion * TAU / MIN_PER_DAY,
            raan: tle.raan_deg * DEG,
        }
    }
}

/// A satellite ready to propagate: the element set's values in model units
/// and the constants SGP4 works out once at the epoch.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Sgp4 {
    /// Epoch, days since 1970-01-01 UTC.
    pub epoch: f64,
    bstar: f64,
    inclo: f64,
    nodeo: f64,
    ecco: f64,
    argpo: f64,
    mo: f64,
    /// Un-Kozai'd mean motion, rad/min.
    no: f64,
    isimp: bool,
    aycof: f64,
    con41: f64,
    cc1: f64,
    cc4: f64,
    cc5: f64,
    d2: f64,
    d3: f64,
    d4: f64,
    delmo: f64,
    eta: f64,
    argpdot: f64,
    omgcof: f64,
    sinmao: f64,
    t2cof: f64,
    t3cof: f64,
    t4cof: f64,
    t5cof: f64,
    x1mth2: f64,
    x7thm1: f64,
    mdot: f64,
    nodedot: f64,
    xlcof: f64,
    xmcof: f64,
    nodecf: f64,
    /// Deep-space constants, for periods of 225 minutes or more.
    deep: Option<Deep>,
}

/// Position (km) and velocity (km/s) in TEME.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct State {
    pub r: [f64; 3],
    pub v: [f64; 3],
}

impl Sgp4 {
    /// Set up from an element set.
    pub fn new(tle: &Tle) -> Result<Sgp4, Error> {
        Self::init(&Elements::from_tle(tle))
    }

    /// Set up from mean elements.
    pub fn init(el: &Elements) -> Result<Sgp4, Error> {
        let Elements {
            epoch,
            bstar,
            ecc: ecco,
            argp: argpo,
            incl: inclo,
            mean_anomaly: mo,
            no_kozai,
            raan: nodeo,
        } = *el;
        let xke = xke();
        let ss = 78.0 / RE + 1.0;
        let qzms2t = libm::pow((120.0 - 78.0) / RE, 4.0);
        let temp4 = 1.5e-12;

        if !(0.0..1.0).contains(&ecco) {
            return Err(Error::Eccentricity);
        }
        if no_kozai <= 0.0 || !no_kozai.is_finite() {
            return Err(Error::MeanMotion);
        }

        // Recover the original mean motion and semi-major axis from the
        // element set's (Kozai) mean motion.
        let eccsq = ecco * ecco;
        let omeosq = 1.0 - eccsq;
        let rteosq = libm::sqrt(omeosq);
        let cosio = libm::cos(inclo);
        let cosio2 = cosio * cosio;
        let ak = libm::pow(xke / no_kozai, X2O3);
        let d1 = 0.75 * J2 * (3.0 * cosio2 - 1.0) / (rteosq * omeosq);
        let mut del = d1 / (ak * ak);
        let adel = ak * (1.0 - del * del - del * (1.0 / 3.0 + 134.0 * del * del / 81.0));
        del = d1 / (adel * adel);
        let no = no_kozai / (1.0 + del);
        let ao = libm::pow(xke / no, X2O3);
        let sinio = libm::sin(inclo);
        let po = ao * omeosq;
        let con42 = 1.0 - 5.0 * cosio2;
        let con41 = -con42 - cosio2 - cosio2;
        let posq = po * po;
        let rp = ao * (1.0 - ecco);

        // Perigee below 220 km: the simplified drag terms only (and always
        // for deep space).
        let deep_space = TAU / no >= 225.0;
        let isimp = rp < 220.0 / RE + 1.0 || deep_space;
        let mut sfour = ss;
        let mut qzms24 = qzms2t;
        let perige = (rp - 1.0) * RE;
        if perige < 156.0 {
            sfour = perige - 78.0;
            if perige < 98.0 {
                sfour = 20.0;
            }
            qzms24 = libm::pow((120.0 - sfour) / RE, 4.0);
            sfour = sfour / RE + 1.0;
        }
        let pinvsq = 1.0 / posq;
        let tsi = 1.0 / (ao - sfour);
        let eta = ao * ecco * tsi;
        let etasq = eta * eta;
        let eeta = ecco * eta;
        let psisq = libm::fabs(1.0 - etasq);
        let coef = qzms24 * libm::pow(tsi, 4.0);
        let coef1 = coef / libm::pow(psisq, 3.5);
        let cc2 = coef1
            * no
            * (ao * (1.0 + 1.5 * etasq + eeta * (4.0 + etasq))
                + 0.375 * J2 * tsi / psisq * con41 * (8.0 + 3.0 * etasq * (8.0 + etasq)));
        let cc1 = bstar * cc2;
        let cc3 = if ecco > 1.0e-4 {
            -2.0 * coef * tsi * J3OJ2 * no * sinio / ecco
        } else {
            0.0
        };
        let x1mth2 = 1.0 - cosio2;
        let cc4 = 2.0
            * no
            * coef1
            * ao
            * omeosq
            * (eta * (2.0 + 0.5 * etasq) + ecco * (0.5 + 2.0 * etasq)
                - J2 * tsi / (ao * psisq)
                    * (-3.0 * con41 * (1.0 - 2.0 * eeta + etasq * (1.5 - 0.5 * eeta))
                        + 0.75
                            * x1mth2
                            * (2.0 * etasq - eeta * (1.0 + etasq))
                            * libm::cos(2.0 * argpo)));
        let cc5 = 2.0 * coef1 * ao * omeosq * (1.0 + 2.75 * (etasq + eeta) + eeta * etasq);
        let cosio4 = cosio2 * cosio2;
        let temp1 = 1.5 * J2 * pinvsq * no;
        let temp2 = 0.5 * temp1 * J2 * pinvsq;
        let temp3 = -0.46875 * J4 * pinvsq * pinvsq * no;
        let mdot = no
            + 0.5 * temp1 * rteosq * con41
            + 0.0625 * temp2 * rteosq * (13.0 - 78.0 * cosio2 + 137.0 * cosio4);
        let argpdot = -0.5 * temp1 * con42
            + 0.0625 * temp2 * (7.0 - 114.0 * cosio2 + 395.0 * cosio4)
            + temp3 * (3.0 - 36.0 * cosio2 + 49.0 * cosio4);
        let xhdot1 = -temp1 * cosio;
        let nodedot = xhdot1
            + (0.5 * temp2 * (4.0 - 19.0 * cosio2) + 2.0 * temp3 * (3.0 - 7.0 * cosio2)) * cosio;
        let omgcof = bstar * cc3 * libm::cos(argpo);
        let xmcof = if ecco > 1.0e-4 {
            -X2O3 * coef * bstar / eeta
        } else {
            0.0
        };
        let nodecf = 3.5 * omeosq * xhdot1 * cc1;
        let t2cof = 1.5 * cc1;
        // Avoid a divide by zero at 180 degrees inclination.
        let xlcof = if libm::fabs(cosio + 1.0) > 1.5e-12 {
            -0.25 * J3OJ2 * sinio * (3.0 + 5.0 * cosio) / (1.0 + cosio)
        } else {
            -0.25 * J3OJ2 * sinio * (3.0 + 5.0 * cosio) / temp4
        };
        let aycof = -0.5 * J3OJ2 * sinio;
        let delmo = libm::pow(1.0 + eta * libm::cos(mo), 3.0);
        let sinmao = libm::sin(mo);
        let x7thm1 = 7.0 * cosio2 - 1.0;

        let deep = if deep_space {
            Some(Deep::init(
                &Epoch {
                    // Julian date - 2433281.5 = days since 1970 + 7306.
                    epoch_1950: epoch + 7306.0,
                    ecco,
                    argpo,
                    inclo,
                    nodeo,
                    mo,
                    no,
                    mdot,
                    argpdot,
                    nodedot,
                    gsto: gmst(epoch),
                },
                xke,
            ))
        } else {
            None
        };

        let (mut d2, mut d3, mut d4, mut t3cof, mut t4cof, mut t5cof) =
            (0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
        if !isimp {
            let cc1sq = cc1 * cc1;
            d2 = 4.0 * ao * tsi * cc1sq;
            let temp = d2 * tsi * cc1 / 3.0;
            d3 = (17.0 * ao + sfour) * temp;
            d4 = 0.5 * temp * ao * tsi * (221.0 * ao + 31.0 * sfour) * cc1;
            t3cof = d2 + 2.0 * cc1sq;
            t4cof = 0.25 * (3.0 * d3 + cc1 * (12.0 * d2 + 10.0 * cc1sq));
            t5cof = 0.2
                * (3.0 * d4 + 12.0 * cc1 * d3 + 6.0 * d2 * d2 + 15.0 * cc1sq * (2.0 * d2 + cc1sq));
        }

        let s = Sgp4 {
            epoch,
            bstar,
            inclo,
            nodeo,
            ecco,
            argpo,
            mo,
            no,
            isimp,
            aycof,
            con41,
            cc1,
            cc4,
            cc5,
            d2,
            d3,
            d4,
            delmo,
            eta,
            argpdot,
            omgcof,
            sinmao,
            t2cof,
            t3cof,
            t4cof,
            t5cof,
            x1mth2,
            x7thm1,
            mdot,
            nodedot,
            xlcof,
            xmcof,
            nodecf,
            deep,
        };
        // As the published code does: a set that cannot be propagated at
        // its own epoch is refused now.
        s.propagate(0.0)?;
        Ok(s)
    }

    /// Orbit period at the epoch, minutes.
    pub fn period_min(&self) -> f64 {
        TAU / self.no
    }

    /// Mean motion at the epoch (un-Kozai'd), radians per minute.
    pub fn mean_motion(&self) -> f64 {
        self.no
    }

    /// Position and velocity `tsince` minutes after the epoch (negative for
    /// before).
    pub fn propagate(&self, tsince: f64) -> Result<State, Error> {
        let xke = xke();
        let vkmpersec = RE * xke / 60.0;
        let t = tsince;

        // Secular gravity and atmospheric drag.
        let xmdf = self.mo + self.mdot * t;
        let argpdf = self.argpo + self.argpdot * t;
        let nodedf = self.nodeo + self.nodedot * t;
        let mut argpm = argpdf;
        let mut mm = xmdf;
        let t2 = t * t;
        let mut nodem = nodedf + self.nodecf * t2;
        let mut tempa = 1.0 - self.cc1 * t;
        let mut tempe = self.bstar * self.cc4 * t;
        let mut templ = self.t2cof * t2;
        if !self.isimp {
            let delomg = self.omgcof * t;
            let delmtemp = 1.0 + self.eta * libm::cos(xmdf);
            let delm = self.xmcof * (delmtemp * delmtemp * delmtemp - self.delmo);
            let temp = delomg + delm;
            mm = xmdf + temp;
            argpm = argpdf - temp;
            let t3 = t2 * t;
            let t4 = t3 * t;
            tempa = tempa - self.d2 * t2 - self.d3 * t3 - self.d4 * t4;
            tempe += self.bstar * self.cc5 * (libm::sin(mm) - self.sinmao);
            templ = templ + self.t3cof * t3 + t4 * (self.t4cof + t * self.t5cof);
        }
        let mut nm = self.no;
        let mut em = self.ecco;
        let mut inclm = self.inclo;
        if let Some(d) = &self.deep {
            let mut m = Mean {
                em,
                argpm,
                inclm,
                mm,
                nodem,
                nm,
            };
            d.secular(t, &mut m, self.no, self.argpo, self.argpdot);
            (em, argpm, inclm, mm, nodem, nm) = (m.em, m.argpm, m.inclm, m.mm, m.nodem, m.nm);
        }
        if nm <= 0.0 {
            return Err(Error::MeanMotion);
        }
        let am = libm::pow(xke / nm, X2O3) * tempa * tempa;
        nm = xke / libm::pow(am, 1.5);
        em -= tempe;
        if !(-0.001..1.0).contains(&em) || !am.is_finite() {
            return Err(Error::Eccentricity);
        }
        if em < 1.0e-6 {
            em = 1.0e-6;
        }
        mm += self.no * templ;
        let mut xlm = mm + argpm + nodem;
        nodem = libm::fmod(nodem, TAU);
        argpm = libm::fmod(argpm, TAU);
        xlm = libm::fmod(xlm, TAU);
        mm = libm::fmod(xlm - argpm - nodem, TAU);

        let mut ep = em;
        let mut xincp = inclm;
        let mut argpp = argpm;
        let mut nodep = nodem;
        let mut mp = mm;
        let (mut aycof, mut xlcof) = (self.aycof, self.xlcof);
        let (mut con41, mut x1mth2, mut x7thm1) = (self.con41, self.x1mth2, self.x7thm1);
        if let Some(d) = &self.deep {
            d.periodics(t, &mut ep, &mut xincp, &mut nodep, &mut argpp, &mut mp);
            if xincp < 0.0 {
                xincp = -xincp;
                nodep += PI;
                argpp -= PI;
            }
            if !(0.0..=1.0).contains(&ep) {
                return Err(Error::PerturbedEccentricity);
            }
        }
        let sinip = libm::sin(xincp);
        let cosip = libm::cos(xincp);
        if self.deep.is_some() {
            // The periodics moved the inclination: the terms that hang on
            // it are worked out again.
            aycof = -0.5 * J3OJ2 * sinip;
            let den = if libm::fabs(cosip + 1.0) > 1.5e-12 {
                1.0 + cosip
            } else {
                1.5e-12
            };
            xlcof = -0.25 * J3OJ2 * sinip * (3.0 + 5.0 * cosip) / den;
            let cosisq = cosip * cosip;
            con41 = 3.0 * cosisq - 1.0;
            x1mth2 = 1.0 - cosisq;
            x7thm1 = 7.0 * cosisq - 1.0;
        }

        // Long-period periodics.
        let axnl = ep * libm::cos(argpp);
        let temp = 1.0 / (am * (1.0 - ep * ep));
        let aynl = ep * libm::sin(argpp) + temp * aycof;
        let xl = mp + argpp + nodep + temp * xlcof * axnl;

        // Kepler's equation in the (axnl, aynl) form.
        let u = libm::fmod(xl - nodep, TAU);
        let mut eo1 = u;
        let mut tem5: f64 = 9999.9;
        let mut ktr = 1;
        let (mut sineo1, mut coseo1) = (0.0, 0.0);
        while libm::fabs(tem5) >= 1.0e-12 && ktr <= 10 {
            sineo1 = libm::sin(eo1);
            coseo1 = libm::cos(eo1);
            tem5 = 1.0 - coseo1 * axnl - sineo1 * aynl;
            tem5 = (u - aynl * coseo1 + axnl * sineo1 - eo1) / tem5;
            if libm::fabs(tem5) >= 0.95 {
                tem5 = if tem5 > 0.0 { 0.95 } else { -0.95 };
            }
            eo1 += tem5;
            ktr += 1;
        }

        // Short-period preliminary quantities.
        let ecose = axnl * coseo1 + aynl * sineo1;
        let esine = axnl * sineo1 - aynl * coseo1;
        let el2 = axnl * axnl + aynl * aynl;
        let pl = am * (1.0 - el2);
        if pl < 0.0 {
            return Err(Error::SemiLatusRectum);
        }
        let rl = am * (1.0 - ecose);
        let rdotl = libm::sqrt(am) * esine / rl;
        let rvdotl = libm::sqrt(pl) / rl;
        let betal = libm::sqrt(1.0 - el2);
        let temp = esine / (1.0 + betal);
        let sinu = am / rl * (sineo1 - aynl - axnl * temp);
        let cosu = am / rl * (coseo1 - axnl + aynl * temp);
        let mut su = libm::atan2(sinu, cosu);
        let sin2u = (cosu + cosu) * sinu;
        let cos2u = 1.0 - 2.0 * sinu * sinu;
        let temp = 1.0 / pl;
        let temp1 = 0.5 * J2 * temp;
        let temp2 = temp1 * temp;

        // Short-period periodics.
        let mrt = rl * (1.0 - 1.5 * temp2 * betal * con41) + 0.5 * temp1 * x1mth2 * cos2u;
        su -= 0.25 * temp2 * x7thm1 * sin2u;
        let xnode = nodep + 1.5 * temp2 * cosip * sin2u;
        let xinc = xincp + 1.5 * temp2 * cosip * sinip * cos2u;
        let mvt = rdotl - nm * temp1 * x1mth2 * sin2u / xke;
        let rvdot = rvdotl + nm * temp1 * (x1mth2 * cos2u + 1.5 * con41) / xke;

        // Orientation vectors.
        let sinsu = libm::sin(su);
        let cossu = libm::cos(su);
        let snod = libm::sin(xnode);
        let cnod = libm::cos(xnode);
        let sini = libm::sin(xinc);
        let cosi = libm::cos(xinc);
        let xmx = -snod * cosi;
        let xmy = cnod * cosi;
        let ux = xmx * sinsu + cnod * cossu;
        let uy = xmy * sinsu + snod * cossu;
        let uz = sini * sinsu;
        let vx = xmx * cossu - cnod * sinsu;
        let vy = xmy * cossu - snod * sinsu;
        let vz = sini * cossu;

        if mrt < 1.0 {
            return Err(Error::Decayed);
        }
        Ok(State {
            r: [mrt * ux * RE, mrt * uy * RE, mrt * uz * RE],
            v: [
                (mvt * ux + rvdot * vx) * vkmpersec,
                (mvt * uy + rvdot * vy) * vkmpersec,
                (mvt * uz + rvdot * vz) * vkmpersec,
            ],
        })
    }

    /// Propagate to a time given as days since 1970-01-01 UTC.
    pub fn at_days(&self, days: f64) -> Result<State, Error> {
        self.propagate((days - self.epoch) * MIN_PER_DAY)
    }
}
