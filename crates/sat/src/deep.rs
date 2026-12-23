//! SDP4: the deep-space part of the model, for orbits of 225 minutes or
//! more (geostationary, Molniya, high elliptical).
//!
//! Lunar and solar perturbations (secular and long-period) and the
//! resonance terms for 12-hour and 24-hour orbits, from Hujsak,
//! "A Restricted Four Body Solution for Resonating Satellites without
//! Drag", Spacetrack Report #1 (1979), as packaged in Spacetrack Report #3
//! and revised in Vallado, Crawford, Hujsak and Kelso 2006 (the
//! "improved" operation mode: no wrapping of the node into 0..2π in the
//! Lyddane branch). The numbered constants are the published model's.

use core::f64::consts::{PI, TAU};

const ZES: f64 = 0.01675;
const ZEL: f64 = 0.05490;
const C1SS: f64 = 2.986_479_7e-6;
const C1L: f64 = 4.796_806_5e-7;
const ZSINIS: f64 = 0.397_854_16;
const ZCOSIS: f64 = 0.917_448_67;
const ZCOSGS: f64 = 0.194_590_5;
const ZSINGS: f64 = -0.980_884_58;
const ZNS: f64 = 1.194_59e-5;
const ZNL: f64 = 1.583_521_8e-4;
/// Earth rotation, radians per minute.
const RPTIM: f64 = 4.375_269_088_011_3e-3;

/// What `dscom` works out at the epoch: lunar and solar coefficients.
#[derive(Debug, Clone, Copy, Default)]
struct Com {
    snodm: f64,
    cnodm: f64,
    sinim: f64,
    cosim: f64,
    sinomm: f64,
    cosomm: f64,
    emsq: f64,
    // Lunar (s*, z*) and solar (ss*, sz*) intermediates.
    s1: f64,
    s2: f64,
    s3: f64,
    s4: f64,
    s5: f64,
    ss1: f64,
    ss2: f64,
    ss3: f64,
    ss4: f64,
    ss5: f64,
    z1: f64,
    z3: f64,
    z11: f64,
    z13: f64,
    z21: f64,
    z23: f64,
    z31: f64,
    z33: f64,
    sz1: f64,
    sz3: f64,
    sz11: f64,
    sz13: f64,
    sz21: f64,
    sz23: f64,
    sz31: f64,
    sz33: f64,
}

/// Long-period periodic coefficients (used by [`Deep::periodics`]).
#[derive(Debug, Clone, Copy, PartialEq, Default)]
struct Per {
    e3: f64,
    ee2: f64,
    se2: f64,
    se3: f64,
    sgh2: f64,
    sgh3: f64,
    sgh4: f64,
    sh2: f64,
    sh3: f64,
    si2: f64,
    si3: f64,
    sl2: f64,
    sl3: f64,
    sl4: f64,
    xgh2: f64,
    xgh3: f64,
    xgh4: f64,
    xh2: f64,
    xh3: f64,
    xi2: f64,
    xi3: f64,
    xl2: f64,
    xl3: f64,
    xl4: f64,
    zmol: f64,
    zmos: f64,
}

/// The deep-space constants of one satellite.
#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct Deep {
    per: Per,
    /// 0 none, 1 one-day (synchronous), 2 half-day resonance.
    irez: u8,
    d2201: f64,
    d2211: f64,
    d3210: f64,
    d3222: f64,
    d4410: f64,
    d4422: f64,
    d5220: f64,
    d5232: f64,
    d5421: f64,
    d5433: f64,
    del1: f64,
    del2: f64,
    del3: f64,
    dedt: f64,
    didt: f64,
    dmdt: f64,
    dnodt: f64,
    domdt: f64,
    xfact: f64,
    xlamo: f64,
    gsto: f64,
}

/// Mean elements at the epoch and the near-earth rates `init` needs.
pub struct Epoch {
    /// Days since 1950 January 0.0 (Julian date - 2433281.5).
    pub epoch_1950: f64,
    pub ecco: f64,
    pub argpo: f64,
    pub inclo: f64,
    pub nodeo: f64,
    pub mo: f64,
    /// Un-Kozai'd mean motion, rad/min.
    pub no: f64,
    pub mdot: f64,
    pub argpdot: f64,
    pub nodedot: f64,
    /// Greenwich sidereal angle at the epoch.
    pub gsto: f64,
}

/// Mean elements being propagated (in and out of [`Deep::secular`]).
#[derive(Debug, Clone, Copy)]
pub struct Mean {
    pub em: f64,
    pub argpm: f64,
    pub inclm: f64,
    pub mm: f64,
    pub nodem: f64,
    pub nm: f64,
}

fn dscom(
    epoch_1950: f64,
    ep: f64,
    argpp: f64,
    tc: f64,
    inclp: f64,
    nodep: f64,
    np: f64,
) -> (Com, Per) {
    let mut c = Com::default();
    let nm = np;
    let em = ep;
    c.snodm = libm::sin(nodep);
    c.cnodm = libm::cos(nodep);
    c.sinomm = libm::sin(argpp);
    c.cosomm = libm::cos(argpp);
    c.sinim = libm::sin(inclp);
    c.cosim = libm::cos(inclp);
    c.emsq = em * em;
    let emsq = c.emsq;
    let betasq = 1.0 - emsq;
    let rtemsq = libm::sqrt(betasq);

    // Days since 1900 January 0.5.
    let day = epoch_1950 + 18_261.5 + tc / 1440.0;
    let xnodce = libm::fmod(4.523_602_0 - 9.242_202_9e-4 * day, TAU);
    let stem = libm::sin(xnodce);
    let ctem = libm::cos(xnodce);
    let zcosil = 0.913_751_64 - 0.035_680_96 * ctem;
    let zsinil = libm::sqrt(1.0 - zcosil * zcosil);
    let zsinhl = 0.089_683_511 * stem / zsinil;
    let zcoshl = libm::sqrt(1.0 - zsinhl * zsinhl);
    let gam = 5.835_151_4 + 0.001_944_368_0 * day;
    let zx = 0.397_854_16 * stem / zsinil;
    let zy = zcoshl * ctem + 0.917_448_67 * zsinhl * stem;
    let zx = gam + libm::atan2(zx, zy) - xnodce;
    let zcosgl = libm::cos(zx);
    let zsingl = libm::sin(zx);

    // First the sun, then the moon.
    let (mut zcosg, mut zsing, mut zcosi, mut zsini) = (ZCOSGS, ZSINGS, ZCOSIS, ZSINIS);
    let (mut zcosh, mut zsinh) = (c.cnodm, c.snodm);
    let mut cc = C1SS;
    let xnoi = 1.0 / nm;
    let (cosim, sinim, cosomm, sinomm) = (c.cosim, c.sinim, c.cosomm, c.sinomm);
    let mut out = [[0.0f64; 7]; 2]; // s1..s7
    let mut zs = [[0.0f64; 18]; 2]; // z1 z2 z3 z11 z12 z13 z21 z22 z23 z31 z32 z33
    for (lsflg, (o, zo)) in out.iter_mut().zip(zs.iter_mut()).enumerate() {
        let a1 = zcosg * zcosh + zsing * zcosi * zsinh;
        let a3 = -zsing * zcosh + zcosg * zcosi * zsinh;
        let a7 = -zcosg * zsinh + zsing * zcosi * zcosh;
        let a8 = zsing * zsini;
        let a9 = zsing * zsinh + zcosg * zcosi * zcosh;
        let a10 = zcosg * zsini;
        let a2 = cosim * a7 + sinim * a8;
        let a4 = cosim * a9 + sinim * a10;
        let a5 = -sinim * a7 + cosim * a8;
        let a6 = -sinim * a9 + cosim * a10;

        let x1 = a1 * cosomm + a2 * sinomm;
        let x2 = a3 * cosomm + a4 * sinomm;
        let x3 = -a1 * sinomm + a2 * cosomm;
        let x4 = -a3 * sinomm + a4 * cosomm;
        let x5 = a5 * sinomm;
        let x6 = a6 * sinomm;
        let x7 = a5 * cosomm;
        let x8 = a6 * cosomm;

        let z31 = 12.0 * x1 * x1 - 3.0 * x3 * x3;
        let z32 = 24.0 * x1 * x2 - 6.0 * x3 * x4;
        let z33 = 12.0 * x2 * x2 - 3.0 * x4 * x4;
        let mut z1 = 3.0 * (a1 * a1 + a2 * a2) + z31 * emsq;
        let mut z2 = 6.0 * (a1 * a3 + a2 * a4) + z32 * emsq;
        let mut z3 = 3.0 * (a3 * a3 + a4 * a4) + z33 * emsq;
        let z11 = -6.0 * a1 * a5 + emsq * (-24.0 * x1 * x7 - 6.0 * x3 * x5);
        let z12 = -6.0 * (a1 * a6 + a3 * a5)
            + emsq * (-24.0 * (x2 * x7 + x1 * x8) - 6.0 * (x3 * x6 + x4 * x5));
        let z13 = -6.0 * a3 * a6 + emsq * (-24.0 * x2 * x8 - 6.0 * x4 * x6);
        let z21 = 6.0 * a2 * a5 + emsq * (24.0 * x1 * x5 - 6.0 * x3 * x7);
        let z22 = 6.0 * (a4 * a5 + a2 * a6)
            + emsq * (24.0 * (x2 * x5 + x1 * x6) - 6.0 * (x4 * x7 + x3 * x8));
        let z23 = 6.0 * a4 * a6 + emsq * (24.0 * x2 * x6 - 6.0 * x4 * x8);
        z1 = z1 + z1 + betasq * z31;
        z2 = z2 + z2 + betasq * z32;
        z3 = z3 + z3 + betasq * z33;
        let s3 = cc * xnoi;
        let s2 = -0.5 * s3 / rtemsq;
        let s4 = s3 * rtemsq;
        let s1 = -15.0 * em * s4;
        let s5 = x1 * x3 + x2 * x4;
        let s6 = x2 * x3 + x1 * x4;
        let s7 = x2 * x4 - x1 * x3;
        *o = [s1, s2, s3, s4, s5, s6, s7];
        *zo = [
            z1, z2, z3, z11, z12, z13, z21, z22, z23, z31, z32, z33, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
        ];

        if lsflg == 0 {
            // Switch to the moon.
            zcosg = zcosgl;
            zsing = zsingl;
            zcosi = zcosil;
            zsini = zsinil;
            zcosh = zcoshl * c.cnodm + zsinhl * c.snodm;
            zsinh = c.snodm * zcoshl - c.cnodm * zsinhl;
            cc = C1L;
        }
    }
    let [ss1, ss2, ss3, ss4, ss5, ss6, ss7] = out[0];
    let [s1, s2, s3, s4, s5, s6, s7] = out[1];
    let sz = zs[0];
    let z = zs[1];
    let (sz1, sz2, sz3, sz11, sz12, sz13, sz21, sz22, sz23, sz31, sz32, sz33) = (
        sz[0], sz[1], sz[2], sz[3], sz[4], sz[5], sz[6], sz[7], sz[8], sz[9], sz[10], sz[11],
    );
    let (z1, z2, z3, z11, z12, z13, z21, z22, z23, z31, z32, z33) = (
        z[0], z[1], z[2], z[3], z[4], z[5], z[6], z[7], z[8], z[9], z[10], z[11],
    );

    let zmol = libm::fmod(4.719_967_2 + 0.229_971_50 * day - gam, TAU);
    let zmos = libm::fmod(6.256_583_7 + 0.017_201_977 * day, TAU);

    let p = Per {
        // Solar.
        se2: 2.0 * ss1 * ss6,
        se3: 2.0 * ss1 * ss7,
        si2: 2.0 * ss2 * sz12,
        si3: 2.0 * ss2 * (sz13 - sz11),
        sl2: -2.0 * ss3 * sz2,
        sl3: -2.0 * ss3 * (sz3 - sz1),
        sl4: -2.0 * ss3 * (-21.0 - 9.0 * emsq) * ZES,
        sgh2: 2.0 * ss4 * sz32,
        sgh3: 2.0 * ss4 * (sz33 - sz31),
        sgh4: -18.0 * ss4 * ZES,
        sh2: -2.0 * ss2 * sz22,
        sh3: -2.0 * ss2 * (sz23 - sz21),
        // Lunar.
        ee2: 2.0 * s1 * s6,
        e3: 2.0 * s1 * s7,
        xi2: 2.0 * s2 * z12,
        xi3: 2.0 * s2 * (z13 - z11),
        xl2: -2.0 * s3 * z2,
        xl3: -2.0 * s3 * (z3 - z1),
        xl4: -2.0 * s3 * (-21.0 - 9.0 * emsq) * ZEL,
        xgh2: 2.0 * s4 * z32,
        xgh3: 2.0 * s4 * (z33 - z31),
        xgh4: -18.0 * s4 * ZEL,
        xh2: -2.0 * s2 * z22,
        xh3: -2.0 * s2 * (z23 - z21),
        zmol,
        zmos,
    };
    c.s1 = s1;
    c.s2 = s2;
    c.s3 = s3;
    c.s4 = s4;
    c.s5 = s5;
    c.ss1 = ss1;
    c.ss2 = ss2;
    c.ss3 = ss3;
    c.ss4 = ss4;
    c.ss5 = ss5;
    c.z1 = z1;
    c.z3 = z3;
    c.z11 = z11;
    c.z13 = z13;
    c.z21 = z21;
    c.z23 = z23;
    c.z31 = z31;
    c.z33 = z33;
    c.sz1 = sz1;
    c.sz3 = sz3;
    c.sz11 = sz11;
    c.sz13 = sz13;
    c.sz21 = sz21;
    c.sz23 = sz23;
    c.sz31 = sz31;
    c.sz33 = sz33;
    (c, p)
}

impl Deep {
    /// Work out the deep-space constants at the epoch.
    pub fn init(e: &Epoch, xke: f64) -> Deep {
        let x2o3 = 2.0 / 3.0;
        let (c, per) = dscom(e.epoch_1950, e.ecco, e.argpo, 0.0, e.inclo, e.nodeo, e.no);
        let mut d = Deep {
            per,
            gsto: e.gsto,
            ..Deep::default()
        };

        let q22 = 1.789_167_9e-6;
        let q31 = 2.146_074_8e-6;
        let q33 = 2.212_301_5e-7;
        let root22 = 1.789_167_9e-6;
        let root44 = 7.363_695_3e-9;
        let root54 = 2.176_580_3e-9;
        let root32 = 3.739_379_2e-7;
        let root52 = 1.142_863_9e-7;

        let nm = e.no;
        let em = e.ecco;
        let emsq = c.emsq;
        let inclm = e.inclo;
        let (sinim, cosim) = (c.sinim, c.cosim);

        if nm < 0.005_235_987_7 && nm > 0.003_490_658_5 {
            d.irez = 1;
        }
        if (8.26e-3..=9.24e-3).contains(&nm) && em >= 0.5 {
            d.irez = 2;
        }

        // Solar secular terms.
        let ses = c.ss1 * ZNS * c.ss5;
        let sis = c.ss2 * ZNS * (c.sz11 + c.sz13);
        let sls = -ZNS * c.ss3 * (c.sz1 + c.sz3 - 14.0 - 6.0 * emsq);
        let sghs = c.ss4 * ZNS * (c.sz31 + c.sz33 - 6.0);
        let mut shs = -ZNS * c.ss2 * (c.sz21 + c.sz23);
        if !(5.235_987_7e-2..=PI - 5.235_987_7e-2).contains(&inclm) {
            shs = 0.0;
        }
        if sinim != 0.0 {
            shs /= sinim;
        }
        let sgs = sghs - cosim * shs;

        // Lunar secular terms.
        d.dedt = ses + c.s1 * ZNL * c.s5;
        d.didt = sis + c.s2 * ZNL * (c.z11 + c.z13);
        d.dmdt = sls - ZNL * c.s3 * (c.z1 + c.z3 - 14.0 - 6.0 * emsq);
        let sghl = c.s4 * ZNL * (c.z31 + c.z33 - 6.0);
        let mut shll = -ZNL * c.s2 * (c.z21 + c.z23);
        if !(5.235_987_7e-2..=PI - 5.235_987_7e-2).contains(&inclm) {
            shll = 0.0;
        }
        d.domdt = sgs + sghl;
        d.dnodt = shs;
        if sinim != 0.0 {
            d.domdt -= cosim / sinim * shll;
            d.dnodt += shll / sinim;
        }

        // Resonance.
        let theta = libm::fmod(e.gsto, TAU);
        if d.irez != 0 {
            let aonv = libm::pow(nm / xke, x2o3);
            if d.irez == 2 {
                // Half-day orbits: geopotential resonance, with the
                // epoch eccentricity.
                let cosisq = cosim * cosim;
                let em = e.ecco;
                let emsq = em * em;
                let eoc = em * emsq;
                let g201 = -0.306 - (em - 0.64) * 0.440;
                let (g211, g310, g322, g410, g422, g520);
                if em <= 0.65 {
                    g211 = 3.616 - 13.2470 * em + 16.2900 * emsq;
                    g310 = -19.302 + 117.3900 * em - 228.4190 * emsq + 156.5910 * eoc;
                    g322 = -18.9068 + 109.7927 * em - 214.6334 * emsq + 146.5816 * eoc;
                    g410 = -41.122 + 242.6940 * em - 471.0940 * emsq + 313.9530 * eoc;
                    g422 = -146.407 + 841.8800 * em - 1629.014 * emsq + 1083.4350 * eoc;
                    g520 = -532.114 + 3017.977 * em - 5740.032 * emsq + 3708.2760 * eoc;
                } else {
                    g211 = -72.099 + 331.819 * em - 508.738 * emsq + 266.724 * eoc;
                    g310 = -346.844 + 1582.851 * em - 2415.925 * emsq + 1246.113 * eoc;
                    g322 = -342.585 + 1554.908 * em - 2366.899 * emsq + 1215.972 * eoc;
                    g410 = -1052.797 + 4758.686 * em - 7193.992 * emsq + 3651.957 * eoc;
                    g422 = -3581.690 + 16178.110 * em - 24462.770 * emsq + 12422.520 * eoc;
                    g520 = if em > 0.715 {
                        -5149.66 + 29936.92 * em - 54087.36 * emsq + 31324.56 * eoc
                    } else {
                        1464.74 - 4664.75 * em + 3763.64 * emsq
                    };
                }
                let (g533, g521, g532) = if em < 0.7 {
                    (
                        -919.22770 + 4988.6100 * em - 9064.7700 * emsq + 5542.21 * eoc,
                        -822.71072 + 4568.6173 * em - 8491.4146 * emsq + 5337.524 * eoc,
                        -853.66600 + 4690.2500 * em - 8624.7700 * emsq + 5341.4 * eoc,
                    )
                } else {
                    (
                        -37995.780 + 161616.52 * em - 229838.20 * emsq + 109377.94 * eoc,
                        -51752.104 + 218913.95 * em - 309468.16 * emsq + 146349.42 * eoc,
                        -40023.880 + 170470.89 * em - 242699.48 * emsq + 115605.82 * eoc,
                    )
                };
                let sini2 = sinim * sinim;
                let f220 = 0.75 * (1.0 + 2.0 * cosim + cosisq);
                let f221 = 1.5 * sini2;
                let f321 = 1.875 * sinim * (1.0 - 2.0 * cosim - 3.0 * cosisq);
                let f322 = -1.875 * sinim * (1.0 + 2.0 * cosim - 3.0 * cosisq);
                let f441 = 35.0 * sini2 * f220;
                let f442 = 39.3750 * sini2 * sini2;
                let f522 = 9.84375
                    * sinim
                    * (sini2 * (1.0 - 2.0 * cosim - 5.0 * cosisq)
                        + 0.33333333 * (-2.0 + 4.0 * cosim + 6.0 * cosisq));
                let f523 = sinim
                    * (4.92187512 * sini2 * (-2.0 - 4.0 * cosim + 10.0 * cosisq)
                        + 6.56250012 * (1.0 + 2.0 * cosim - 3.0 * cosisq));
                let f542 = 29.53125
                    * sinim
                    * (2.0 - 8.0 * cosim + cosisq * (-12.0 + 8.0 * cosim + 10.0 * cosisq));
                let f543 = 29.53125
                    * sinim
                    * (-2.0 - 8.0 * cosim + cosisq * (12.0 + 8.0 * cosim - 10.0 * cosisq));
                let xno2 = nm * nm;
                let ainv2 = aonv * aonv;
                let mut temp1 = 3.0 * xno2 * ainv2;
                let mut temp = temp1 * root22;
                d.d2201 = temp * f220 * g201;
                d.d2211 = temp * f221 * g211;
                temp1 *= aonv;
                temp = temp1 * root32;
                d.d3210 = temp * f321 * g310;
                d.d3222 = temp * f322 * g322;
                temp1 *= aonv;
                temp = 2.0 * temp1 * root44;
                d.d4410 = temp * f441 * g410;
                d.d4422 = temp * f442 * g422;
                temp1 *= aonv;
                temp = temp1 * root52;
                d.d5220 = temp * f522 * g520;
                d.d5232 = temp * f523 * g532;
                temp = 2.0 * temp1 * root54;
                d.d5421 = temp * f542 * g521;
                d.d5433 = temp * f543 * g533;
                d.xlamo = libm::fmod(e.mo + e.nodeo + e.nodeo - theta - theta, TAU);
                d.xfact = e.mdot + d.dmdt + 2.0 * (e.nodedot + d.dnodt - RPTIM) - e.no;
            }
            if d.irez == 1 {
                // One-day orbits: synchronous resonance.
                let g200 = 1.0 + emsq * (-2.5 + 0.8125 * emsq);
                let g310 = 1.0 + 2.0 * emsq;
                let g300 = 1.0 + emsq * (-6.0 + 6.60937 * emsq);
                let f220 = 0.75 * (1.0 + cosim) * (1.0 + cosim);
                let f311 = 0.9375 * sinim * sinim * (1.0 + 3.0 * cosim) - 0.75 * (1.0 + cosim);
                let f330 = 1.0 + cosim;
                let f330 = 1.875 * f330 * f330 * f330;
                let del1 = 3.0 * nm * nm * aonv * aonv;
                d.del2 = 2.0 * del1 * f220 * g200 * q22;
                d.del3 = 3.0 * del1 * f330 * g300 * q33 * aonv;
                d.del1 = del1 * f311 * g310 * q31 * aonv;
                d.xlamo = libm::fmod(e.mo + e.nodeo + e.argpo - theta, TAU);
                let xpidot = e.argpdot + e.nodedot;
                d.xfact = e.mdot + xpidot - RPTIM + d.dmdt + d.domdt + d.dnodt - e.no;
            }
        }
        d
    }

    /// Lunar-solar secular rates and the resonance integration, `t`
    /// minutes after the epoch. `m` holds the near-earth secular values on
    /// entry. `no`, `argpo` and `argpdot` are the epoch values.
    pub fn secular(&self, t: f64, m: &mut Mean, no: f64, argpo: f64, argpdot: f64) {
        const FASX2: f64 = 0.131_309_08;
        const FASX4: f64 = 2.884_319_8;
        const FASX6: f64 = 0.374_480_87;
        const G22: f64 = 5.768_639_6;
        const G32: f64 = 0.952_408_98;
        const G44: f64 = 1.801_499_8;
        const G52: f64 = 1.050_833_0;
        const G54: f64 = 4.410_889_8;
        const STEPP: f64 = 720.0;
        const STEP2: f64 = 259_200.0;

        let theta = libm::fmod(self.gsto + t * RPTIM, TAU);
        m.em += self.dedt * t;
        m.inclm += self.didt * t;
        m.argpm += self.domdt * t;
        m.nodem += self.dnodt * t;
        m.mm += self.dmdt * t;

        if self.irez == 0 {
            return;
        }
        // Euler-Maclaurin integration from the epoch in 720-minute steps.
        // (The published code keeps the last step to start from next time;
        // starting from the epoch every time gives the same numbers.)
        let mut atime = 0.0;
        let mut xni = no;
        let mut xli = self.xlamo;
        let delt = if t > 0.0 { STEPP } else { -STEPP };
        let (mut xndt, mut xldot, mut xnddt);
        let ft;
        loop {
            if self.irez != 2 {
                xndt = self.del1 * libm::sin(xli - FASX2)
                    + self.del2 * libm::sin(2.0 * (xli - FASX4))
                    + self.del3 * libm::sin(3.0 * (xli - FASX6));
                xldot = xni + self.xfact;
                xnddt = self.del1 * libm::cos(xli - FASX2)
                    + 2.0 * self.del2 * libm::cos(2.0 * (xli - FASX4))
                    + 3.0 * self.del3 * libm::cos(3.0 * (xli - FASX6));
                xnddt *= xldot;
            } else {
                let xomi = argpo + argpdot * atime;
                let x2omi = xomi + xomi;
                let x2li = xli + xli;
                xndt = self.d2201 * libm::sin(x2omi + xli - G22)
                    + self.d2211 * libm::sin(xli - G22)
                    + self.d3210 * libm::sin(xomi + xli - G32)
                    + self.d3222 * libm::sin(-xomi + xli - G32)
                    + self.d4410 * libm::sin(x2omi + x2li - G44)
                    + self.d4422 * libm::sin(x2li - G44)
                    + self.d5220 * libm::sin(xomi + xli - G52)
                    + self.d5232 * libm::sin(-xomi + xli - G52)
                    + self.d5421 * libm::sin(xomi + x2li - G54)
                    + self.d5433 * libm::sin(-xomi + x2li - G54);
                xldot = xni + self.xfact;
                xnddt = self.d2201 * libm::cos(x2omi + xli - G22)
                    + self.d2211 * libm::cos(xli - G22)
                    + self.d3210 * libm::cos(xomi + xli - G32)
                    + self.d3222 * libm::cos(-xomi + xli - G32)
                    + self.d5220 * libm::cos(xomi + xli - G52)
                    + self.d5232 * libm::cos(-xomi + xli - G52)
                    + 2.0
                        * (self.d4410 * libm::cos(x2omi + x2li - G44)
                            + self.d4422 * libm::cos(x2li - G44)
                            + self.d5421 * libm::cos(xomi + x2li - G54)
                            + self.d5433 * libm::cos(-xomi + x2li - G54));
                xnddt *= xldot;
            }
            if libm::fabs(t - atime) >= STEPP {
                xli = xli + xldot * delt + xndt * STEP2;
                xni = xni + xndt * delt + xnddt * STEP2;
                atime += delt;
            } else {
                ft = t - atime;
                break;
            }
        }
        let nm = xni + xndt * ft + xnddt * ft * ft * 0.5;
        let xl = xli + xldot * ft + xndt * ft * ft * 0.5;
        if self.irez != 1 {
            m.mm = xl - 2.0 * m.nodem + 2.0 * theta;
        } else {
            m.mm = xl - m.nodem - m.argpm + theta;
        }
        let dndt = nm - no;
        m.nm = no + dndt;
    }

    /// Lunar-solar long-period periodics at `t` minutes, applied to the
    /// osculating-to-be elements (eccentricity, inclination, node,
    /// argument of perigee, mean anomaly).
    pub fn periodics(
        &self,
        t: f64,
        ep: &mut f64,
        inclp: &mut f64,
        nodep: &mut f64,
        argpp: &mut f64,
        mp: &mut f64,
    ) {
        let p = &self.per;
        // Sun.
        let zm = p.zmos + ZNS * t;
        let zf = zm + 2.0 * ZES * libm::sin(zm);
        let sinzf = libm::sin(zf);
        let f2 = 0.5 * sinzf * sinzf - 0.25;
        let f3 = -0.5 * sinzf * libm::cos(zf);
        let ses = p.se2 * f2 + p.se3 * f3;
        let sis = p.si2 * f2 + p.si3 * f3;
        let sls = p.sl2 * f2 + p.sl3 * f3 + p.sl4 * sinzf;
        let sghs = p.sgh2 * f2 + p.sgh3 * f3 + p.sgh4 * sinzf;
        let shs = p.sh2 * f2 + p.sh3 * f3;
        // Moon.
        let zm = p.zmol + ZNL * t;
        let zf = zm + 2.0 * ZEL * libm::sin(zm);
        let sinzf = libm::sin(zf);
        let f2 = 0.5 * sinzf * sinzf - 0.25;
        let f3 = -0.5 * sinzf * libm::cos(zf);
        let sel = p.ee2 * f2 + p.e3 * f3;
        let sil = p.xi2 * f2 + p.xi3 * f3;
        let sll = p.xl2 * f2 + p.xl3 * f3 + p.xl4 * sinzf;
        let sghl = p.xgh2 * f2 + p.xgh3 * f3 + p.xgh4 * sinzf;
        let shll = p.xh2 * f2 + p.xh3 * f3;

        // (The values at the epoch, which the published code subtracts,
        // are kept at zero there too.)
        let pe = ses + sel;
        let pinc = sis + sil;
        let pl = sls + sll;
        let mut pgh = sghs + sghl;
        let mut ph = shs + shll;

        *inclp += pinc;
        *ep += pe;
        let sinip = libm::sin(*inclp);
        let cosip = libm::cos(*inclp);
        if *inclp >= 0.2 {
            ph /= sinip;
            pgh -= cosip * ph;
            *argpp += pgh;
            *nodep += ph;
            *mp += pl;
        } else {
            // Low inclination: Lyddane's form, avoiding the 1/sin(i).
            let sinop = libm::sin(*nodep);
            let cosop = libm::cos(*nodep);
            let mut alfdp = sinip * sinop;
            let mut betdp = sinip * cosop;
            let dalf = ph * cosop + pinc * cosip * sinop;
            let dbet = -ph * sinop + pinc * cosip * cosop;
            alfdp += dalf;
            betdp += dbet;
            *nodep = libm::fmod(*nodep, TAU);
            let mut xls = *mp + *argpp + cosip * *nodep;
            let dls = pl + pgh - pinc * *nodep * sinip;
            xls += dls;
            let xnoh = *nodep;
            *nodep = libm::atan2(alfdp, betdp);
            if libm::fabs(xnoh - *nodep) > PI {
                if *nodep < xnoh {
                    *nodep += TAU;
                } else {
                    *nodep -= TAU;
                }
            }
            *mp += pl;
            *argpp = xls - *mp - cosip * *nodep;
        }
    }
}
