//! SGP4 against the published verification cases of Vallado, Crawford,
//! Hujsak and Kelso, "Revisiting Spacetrack Report #3" (AIAA 2006-6753):
//! the element sets in `data/SGP4-VER.TLE` (each line 2 carries the start,
//! stop and step in minutes) and the reference output `data/tcppver.out`
//! (minutes since epoch, then TEME position in km and velocity in km/s).
//! See docs/PROVENANCE.md.

use sat::sgp4::{Elements, Sgp4};
use sat::time::days_from_civil;
use sat::tle::Tle;

const TLES: &str = include_str!("data/SGP4-VER.TLE");
const OUT: &str = include_str!("data/tcppver.out");

/// Position tolerance, km (20 µm) and velocity tolerance, km/s (2 µm/s).
/// The reference is printed to 1e-8 km and 1e-9 km/s.
const POS_TOL: f64 = 2e-8;
const VEL_TOL: f64 = 2e-9;
/// Plus this much per day of propagation (km/day). One case (20413, the
/// second time it is listed) is run 1281 days from its epoch through the
/// resonance integrator, two Euler-Maclaurin steps a day; there it drifts
/// 0.12 mm from the reference, the size of last-bit differences between
/// this crate's maths library (libm) and the C library the reference was
/// built with, added up over about 2,500 steps. Everything propagated
/// less than about 100 days stays inside POS_TOL alone.
const DRIFT_PER_DAY: f64 = 1e-10;

/// The epoch as the reference driver computes it: a Julian date for the
/// day plus the fraction, then `(jd + frac) - 2433281.5`. Done near 2.4
/// million, that sum rounds to about 2e-10 days (20 µs). The library keeps
/// days since 1970 instead (about 2e-12 days), which is better, but the
/// deep-space lunar and solar terms depend on absolute time, so the very
/// high orbits (23333: 4 mm; 20413: 0.2 mm) only match the published
/// numbers to their printed rounding when the epoch is rounded the same
/// way. Returned as days since 1970.
fn reference_epoch(t: &Tle) -> f64 {
    let day0 = t.epoch_day.floor();
    let jd = 2_440_587.5 + f64::from(days_from_civil(i32::from(t.epoch_year), 1, 1)) + day0 - 1.0;
    let frac = t.epoch_day - day0;
    ((jd + frac) - 2_433_281.5) - 7306.0
}

struct Case {
    tle: Tle,
    stop: f64,
    step: f64,
}

fn cases() -> Vec<Case> {
    let lines: Vec<&str> = TLES
        .lines()
        .filter(|l| !l.starts_with('#') && !l.trim().is_empty())
        .collect();
    let mut v = Vec::new();
    for pair in lines.chunks(2) {
        let (l1, l2) = (pair[0], pair[1]);
        assert!(l1.starts_with("1 ") && l2.starts_with("2 "), "{l1} / {l2}");
        let extra: Vec<f64> = l2[69..]
            .split_whitespace()
            .map(|s| s.parse().unwrap())
            .collect();
        // Some of these hand-edited test sets do not carry valid
        // checksums (see `checksums_of_verification_sets`).
        let tle = Tle::parse_opts(None, &l1[..69.min(l1.len())], &l2[..69], false)
            .unwrap_or_else(|e| panic!("{e:?}: {l1}"));
        v.push(Case {
            tle,
            stop: extra[1],
            step: extra[2],
        });
    }
    v
}

/// One reference line: minutes since epoch, r (km), v (km/s).
type Point = (f64, [f64; 3], [f64; 3]);

/// (catalog, points) blocks of the reference output, in order.
fn reference() -> Vec<(u32, Vec<Point>)> {
    let mut blocks: Vec<(u32, Vec<Point>)> = Vec::new();
    for l in OUT.lines() {
        let f: Vec<&str> = l.split_whitespace().collect();
        if f.len() == 2 && f[1] == "xx" {
            blocks.push((f[0].parse().unwrap(), Vec::new()));
        } else if f.len() >= 7 {
            let n: Vec<f64> = f[..7].iter().map(|s| s.parse().unwrap()).collect();
            blocks
                .last_mut()
                .unwrap()
                .1
                .push((n[0], [n[1], n[2], n[3]], [n[4], n[5], n[6]]));
        }
    }
    blocks
}

#[test]
fn matches_published_output() {
    let cases = cases();
    let refs = reference();
    assert_eq!(cases.len(), refs.len());
    let (mut n_sats, mut n_points) = (0, 0);
    let (mut max_dr, mut max_dv) = (0.0f64, 0.0f64);
    let (mut deep, mut refused) = (0, 0);
    let mut worst = Vec::new();
    let mut errors = Vec::new();
    let mut prev_last: Point = (0.0, [0.0; 3], [0.0; 3]);
    for (c, (cat, pts)) in cases.iter().zip(refs.iter()) {
        let last_of_prev = prev_last;
        if let Some(p) = pts.last() {
            prev_last = *p;
        }
        let prev_last = last_of_prev;
        assert_eq!(c.tle.catalog, *cat);
        let mut el = Elements::from_tle(&c.tle);
        el.epoch = reference_epoch(&c.tle);
        assert!((el.epoch - c.tle.epoch_unix_days).abs() < 1e-9);
        let sat = match Sgp4::init(&el) {
            Ok(s) => s,
            Err(e) => {
                // Case 33334 is published as failing at its epoch with
                // error 3 (perturbed eccentricity); the reference driver
                // then re-prints the previous satellite's last line, so
                // its one "point" is that line.
                println!("{cat}: refused at the epoch: {e:?}");
                assert_eq!((*cat, e), (33334, sat::Error::PerturbedEccentricity));
                assert_eq!(pts.len(), 1);
                assert_eq!(pts[0].1, prev_last.1);
                refused += 1;
                errors.push((*cat, Some(e)));
                continue;
            }
        };
        if sat.period_min() >= 225.0 {
            deep += 1;
        }
        n_sats += 1;
        let (mut sat_dr, mut sat_dv) = (0.0f64, 0.0f64);
        for (t, r, v) in pts {
            let st = sat
                .propagate(*t)
                .unwrap_or_else(|e| panic!("{cat} at {t}: {e:?}"));
            for k in 0..3 {
                let dr = (st.r[k] - r[k]).abs();
                let dv = (st.v[k] - v[k]).abs();
                max_dr = max_dr.max(dr);
                max_dv = max_dv.max(dv);
                sat_dr = sat_dr.max(dr - DRIFT_PER_DAY * t.abs() / 1440.0);
                sat_dv = sat_dv.max(dv);
            }
            n_points += 1;
        }
        println!("{cat}: period {:.0} min, {} points, max |dr| beyond drift allowance {sat_dr:.1e} km, |dv| {sat_dv:.1e} km/s", sat.period_min(), pts.len());
        worst.push((*cat, sat_dr, sat_dv));
        // Where the reference stops before the case's own stop time, the
        // model reported an error at the next step: so must we.
        let last = pts.last().map_or(0.0, |p| p.0);
        if last + c.step <= c.stop + 1e-9 {
            let r = sat.propagate(last + c.step);
            assert!(
                r.is_err(),
                "{cat}: expected an error after t={last}, got {r:?}"
            );
            println!("{cat}: error after t={last} as published: {:?}", r.err());
            errors.push((*cat, r.err()));
        }
    }
    println!("{n_sats} satellites ({deep} deep space), {n_points} points, max |dr| {max_dr:.3e} km, max |dv| {max_dv:.3e} km/s; refused at the epoch: {refused}");
    for (cat, dr, dv) in worst {
        assert!(
            dr < POS_TOL && dv < VEL_TOL,
            "{cat}: |dr| beyond the drift allowance {dr:e} km, |dv| {dv:e} km/s"
        );
    }
    assert!(n_sats >= 30 && deep >= 20);
    // The seven error cases of the published set, by the paper's codes:
    // 1, 1, 6, 6, 4, 3, 6.
    use sat::Error::*;
    let want = [
        (22312, Some(Eccentricity)),
        (28350, Some(Eccentricity)),
        (28872, Some(Decayed)),
        (29141, Some(Decayed)),
        (33333, Some(SemiLatusRectum)),
        (33334, Some(PerturbedEccentricity)),
        (20413, Some(Decayed)),
    ];
    assert_eq!(errors, want);
}

#[test]
fn checksums_of_verification_sets() {
    // Report which published test sets have valid column-69 checksums
    // (they were edited by hand for the paper); the checker must accept
    // the valid ones and reject only with Checksum.
    let lines: Vec<&str> = TLES
        .lines()
        .filter(|l| !l.starts_with('#') && !l.trim().is_empty())
        .collect();
    let (mut good, mut bad) = (0, 0);
    for pair in lines.chunks(2) {
        match Tle::parse(&pair[0][..69.min(pair[0].len())], &pair[1][..69]) {
            Ok(_) => good += 1,
            Err(sat::TleError::Checksum) => bad += 1,
            Err(e) => panic!("{e:?} for {}", pair[0]),
        }
    }
    println!("verification sets: {good} with valid checksums, {bad} without");
    assert!(good > 0);
}
