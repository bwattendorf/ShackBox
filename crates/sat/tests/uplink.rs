//! The uplink/downlink planner: against Skyfield through whole passes, a
//! plainly written range-rate check, and the relations a plan must keep.

use sat::birds::{by_name, by_norad, Kind, Status, BIRDS, TABLE_DATE};
use sat::look::{Observer, C_KM_S};
use sat::pass::{find_passes, Pass};
use sat::sgp4::Sgp4;
use sat::time::{gmst, unix_ms_to_days};
use sat::tle::Tle;
use sat::uplink::{in_sat_band, round_to_step, Leg, PlanError, Planner, Transponder};

const REF: &str = include_str!("data/uplink_skyfield.csv");
const LAT: f64 = 42.36;
const LON: f64 = -71.06;
const H_M: f64 = 20.0;

fn sat(name: &str) -> Sgp4 {
    let l: Vec<&str> = REF
        .lines()
        .filter_map(|l| l.strip_prefix("#TLE "))
        .filter_map(|l| l.strip_prefix(name))
        .map(str::trim)
        .collect();
    Sgp4::new(&Tle::parse(l[0], l[1]).unwrap()).unwrap()
}

fn planner_for(name: &str) -> Planner {
    match name {
        "iss" => by_name("ISS").unwrap().planner(1).unwrap(),
        "so50" => by_name("SO-50").unwrap().planner(1).unwrap(),
        "rs44" => by_name("RS-44").unwrap().planner(1).unwrap(),
        _ => unreachable!(),
    }
}

struct RefPass {
    sat: String,
    n: u32,
    aos: i64,
    tca: i64,
    los: i64,
    max_el: f64,
}

fn ref_passes() -> Vec<RefPass> {
    REF.lines()
        .filter_map(|l| l.strip_prefix("#PASS "))
        .map(|l| {
            let f: Vec<&str> = l.split_whitespace().collect();
            RefPass {
                sat: f[0].into(),
                n: f[1].parse().unwrap(),
                aos: f[2].parse().unwrap(),
                tca: f[3].parse().unwrap(),
                los: f[4].parse().unwrap(),
                max_el: f[5].parse().unwrap(),
            }
        })
        .collect()
}

/// Every 10 s through six passes (ISS FM, SO-50 FM, RS-44 linear at the
/// middle of its passband) from Boston, against frequencies worked out
/// from Skyfield's range rate with the Doppler formula. Skyfield and our
/// look code differ by under about 1 m/s of range rate (tests/look.rs);
/// we allow the frequency that 2 m/s makes plus 1 Hz of rounding, and
/// print the largest differences found.
#[test]
fn matches_skyfield_through_passes() {
    let obs = Observer::new(LAT, LON, H_M).unwrap();
    let mut worst_rr = 0.0f64;
    let mut worst_up = 0.0f64;
    let mut worst_dn = 0.0f64;
    let mut rows = 0;
    for name in ["iss", "so50", "rs44"] {
        let s = sat(name);
        let p = planner_for(name);
        let (up_sat, dn_sat) = p.sat_frame();
        for l in REF
            .lines()
            .filter(|l| l.starts_with(name) && !l.starts_with('#'))
        {
            let f: Vec<&str> = l.split(',').collect();
            let ms: i64 = f[2].parse().unwrap();
            let rr_ref: f64 = f[4].parse().unwrap();
            let t = unix_ms_to_days(ms);
            let got = p.at(&s, &obs, t).unwrap();
            let k = 1.0 - rr_ref / C_KM_S;
            let up_ref = up_sat / k;
            let dn_ref = dn_sat * k;
            let d_up = (got.up_hz as f64 - up_ref).abs();
            let d_dn = (got.dn_hz as f64 - dn_ref).abs();
            let tol_up = up_sat * 0.002 / C_KM_S + 1.0;
            let tol_dn = dn_sat * 0.002 / C_KM_S + 1.0;
            assert!(
                d_up <= tol_up,
                "{name} {ms}: up {} vs {up_ref:.1}",
                got.up_hz
            );
            assert!(
                d_dn <= tol_dn,
                "{name} {ms}: dn {} vs {dn_ref:.1}",
                got.dn_hz
            );
            worst_rr = worst_rr.max((got.range_rate_km_s - rr_ref).abs());
            worst_up = worst_up.max(d_up);
            worst_dn = worst_dn.max(d_dn);
            rows += 1;
        }
    }
    assert!(rows > 500, "{rows}");
    println!("{rows} points: largest range-rate difference {:.3} m/s, uplink {worst_up:.2} Hz, downlink {worst_dn:.2} Hz", worst_rr * 1000.0);
}

/// Our pass search finds the same passes as Skyfield's, and the Doppler
/// turns over at closest approach: downlink heard high and uplink sent
/// low before it, the other way after, and the downlink at TCA within a
/// few hertz of nominal.
#[test]
fn doppler_flips_at_closest_approach() {
    let obs = Observer::new(LAT, LON, H_M).unwrap();
    for rp in ref_passes() {
        let s = sat(&rp.sat);
        let p = planner_for(&rp.sat);
        let (up_sat, dn_sat) = p.sat_frame();
        let mut out = [Pass::default(); 4];
        let from = unix_ms_to_days(rp.aos - 600_000);
        let to = unix_ms_to_days(rp.los + 60_000);
        let n = find_passes(&s, &obs, from, to, 0.0, &mut out).found;
        assert_eq!(n, 1, "{} {}", rp.sat, rp.n);
        let ps = out[0];
        let sec = |d: f64| d * 86_400.0;
        assert!(
            (sec(ps.aos) - sec(unix_ms_to_days(rp.aos))).abs() < 1.5,
            "aos {} {}",
            rp.sat,
            rp.n
        );
        assert!(
            (sec(ps.los) - sec(unix_ms_to_days(rp.los))).abs() < 1.5,
            "los {} {}",
            rp.sat,
            rp.n
        );
        assert!(
            (sec(ps.tca) - sec(unix_ms_to_days(rp.tca))).abs() < 2.0,
            "tca {} {}",
            rp.sat,
            rp.n
        );
        assert!((ps.max_el_deg - rp.max_el).abs() < 0.05);

        let before = p.at(&s, &obs, ps.tca - 60.0 / 86_400.0).unwrap();
        let at = p.at(&s, &obs, ps.tca).unwrap();
        let after = p.at(&s, &obs, ps.tca + 60.0 / 86_400.0).unwrap();
        assert!(before.range_rate_km_s < 0.0 && after.range_rate_km_s > 0.0);
        assert!(before.dn_hz as f64 > dn_sat && (before.up_hz as f64) < up_sat);
        assert!((after.dn_hz as f64) < dn_sat && after.up_hz as f64 > up_sat);
        // At the top the range rate is near zero (the observer turns with
        // the Earth, so not exactly at the highest elevation).
        assert!(
            (at.dn_hz as f64 - dn_sat).abs() < dn_sat * 0.15 / C_KM_S + 1.0,
            "{} {}: {}",
            rp.sat,
            rp.n,
            at.range_rate_km_s
        );
        // AOS and LOS: the largest corrections, opposite in sign.
        let a = p.at(&s, &obs, ps.aos).unwrap();
        let l = p.at(&s, &obs, ps.los).unwrap();
        assert!(a.dn_hz > before.dn_hz && l.dn_hz < after.dn_hz);
    }
}

fn norm(a: [f64; 3]) -> f64 {
    (a[0] * a[0] + a[1] * a[1] + a[2] * a[2]).sqrt()
}

/// A second, plainly written range: the observer on the WGS-84 ellipsoid
/// by the textbook formula and the satellite turned out of TEME by the
/// sidereal angle, nothing taken from the look module. Its numerical
/// derivative (±0.05 s) must match the range rate the planner used, to
/// 20 cm/s (0.3 Hz at 435 MHz). The gap is SGP4's own: its velocity is
/// not exactly the derivative of its position (measured here up to
/// 14 cm/s for RS-44, eccentricity 0.022, and 8 cm/s for SO-50).
#[test]
fn range_rate_by_differencing() {
    let a = 6378.137;
    let f = 1.0 / 298.257_223_563;
    let e2 = f * (2.0 - f);
    let (la, lo) = (LAT.to_radians(), LON.to_radians());
    let nn = a / (1.0 - e2 * la.sin().powi(2)).sqrt();
    let h = H_M / 1000.0;
    let o = [
        (nn + h) * la.cos() * lo.cos(),
        (nn + h) * la.cos() * lo.sin(),
        (nn * (1.0 - e2) + h) * la.sin(),
    ];
    let obs = Observer::new(LAT, LON, H_M).unwrap();
    let mut worst = 0.0f64;
    for rp in ref_passes() {
        let s = sat(&rp.sat);
        let p = planner_for(&rp.sat);
        let range = |t: f64| {
            let st = s.at_days(t).unwrap();
            let g = gmst(t);
            let x = g.cos() * st.r[0] + g.sin() * st.r[1];
            let y = -g.sin() * st.r[0] + g.cos() * st.r[1];
            norm([x - o[0], y - o[1], st.r[2] - o[2]])
        };
        let mut ms = rp.aos;
        while ms <= rp.los {
            let t = unix_ms_to_days(ms);
            let half = 0.05 / 86_400.0;
            let rr = (range(t + half) - range(t - half)) / 0.1;
            let got = p.at(&s, &obs, t).unwrap();
            let d = (got.range_rate_km_s - rr).abs();
            assert!(d < 2e-4, "{} {ms}: {} vs {rr}", rp.sat, got.range_rate_km_s);
            worst = worst.max(d);
            ms += 30_000;
        }
    }
    println!(
        "largest difference from the derivative of range: {:.1} cm/s",
        worst * 1e5
    );
}

/// FM: the uplink is moved the opposite way to the downlink, by the
/// same fraction, and the satellite hears its nominal uplink.
#[test]
fn fm_correction_relations() {
    let p = Planner::fm(145_850_000, 436_795_000, 670, 1).unwrap();
    for rr in [-7.2, -3.0, -0.4, 0.0, 0.4, 3.0, 7.2] {
        let f = p.at_range_rate(rr).unwrap();
        let du = f.up_hz as f64 - 145_850_000.0;
        let dd = f.dn_hz as f64 - 436_795_000.0;
        if rr != 0.0 {
            assert!(du * dd < 0.0, "{rr}: {du} {dd}");
            assert!((du / 145_850_000.0 + dd / 436_795_000.0).abs() < 1e-8);
        } else {
            assert_eq!((f.up_hz, f.dn_hz), (145_850_000, 436_795_000));
        }
        assert!((f.up_sat_hz - 145_850_000.0).abs() <= 0.51);
        assert_eq!(f.ctcss_dhz, 670);
    }
    // 7 km/s approaching: about 3.4 kHz low on 2 m, 10.2 kHz high on 70 cm.
    let f = p.at_range_rate(-7.0).unwrap();
    assert!((145_850_000 - f.up_hz) > 3350 && (145_850_000 - f.up_hz) < 3420);
    assert!((f.dn_hz - 436_795_000) > 10_150 && (f.dn_hz - 436_795_000) < 10_230);
}

/// "One true frequency": through a whole pass, rounded to several tuning
/// steps, the satellite hears the same uplink and the receiver sits on
/// the same downlink point, each within half a step.
#[test]
fn one_true_frequency_holds_through_a_pass() {
    let obs = Observer::new(LAT, LON, H_M).unwrap();
    let s = sat("rs44");
    let rp = ref_passes().into_iter().find(|p| p.sat == "rs44").unwrap();
    for step in [1u32, 10, 50, 100, 500] {
        let mut p = by_name("RS-44").unwrap().planner(step).unwrap();
        p.set_point(435_630_000).unwrap();
        let (up_sat, dn_sat) = p.sat_frame();
        // Inverting: 435.630 down is 145.975 up (top of the uplink less 20 kHz).
        assert_eq!((up_sat, dn_sat), (145_975_000.0, 435_630_000.0));
        let mut out = vec![Default::default(); 2000];
        let n = p
            .plan(
                &s,
                &obs,
                unix_ms_to_days(rp.aos),
                unix_ms_to_days(rp.los),
                1.0,
                &mut out,
            )
            .unwrap();
        assert!(n > 1000, "{n}");
        let half = f64::from(step) / 2.0;
        for f in &out[..n] {
            assert!(
                (f.up_sat_hz - up_sat).abs() <= half * 1.0001 + 1e-6,
                "step {step}: {}",
                f.up_sat_hz
            );
            assert!(
                (f.dn_sat_hz - dn_sat).abs() <= half * 1.0001 + 1e-6,
                "step {step}: {}",
                f.dn_sat_hz
            );
            assert_eq!(f.up_hz % u64::from(step), 0);
            assert_eq!(f.dn_hz % u64::from(step), 0);
        }
        let (first, last) = (out[0], out[n - 1]);
        // Both legs move the whole pass, the uplink up and the downlink down.
        assert!(last.up_hz > first.up_hz + 5_000 && first.dn_hz > last.dn_hz + 15_000);
    }
}

/// Inverting and non-inverting mapping of the chosen point.
#[test]
fn linear_mapping() {
    // Inverting: up + down is constant across the passband.
    let mut p = Planner::linear(
        145_935_000,
        145_995_000,
        435_610_000,
        435_670_000,
        true,
        435_610_000,
        1,
    )
    .unwrap();
    assert_eq!(p.sat_frame(), (145_995_000.0, 435_610_000.0));
    let sum = 145_995_000.0 + 435_610_000.0;
    for d in [435_610_000u64, 435_620_123, 435_640_000, 435_670_000] {
        p.set_point(d).unwrap();
        let (u, dd) = p.sat_frame();
        assert_eq!(u + dd, sum);
    }
    assert_eq!(p.set_point(435_609_999), Err(PlanError::OutsidePassband));
    assert_eq!(p.set_point(435_670_001), Err(PlanError::OutsidePassband));
    assert_eq!(
        p.sat_frame(),
        (145_935_000.0, 435_670_000.0),
        "unchanged after a refusal"
    );
    // Non-inverting: the difference is constant (AO-7 mode A, 2 m up, 10 m down).
    let mut q = Planner::linear(
        145_850_000,
        145_950_000,
        29_400_000,
        29_500_000,
        false,
        29_400_000,
        1,
    )
    .unwrap();
    for d in [29_400_000u64, 29_433_333, 29_500_000] {
        q.set_point(d).unwrap();
        let (u, dd) = q.sat_frame();
        assert_eq!(u - dd, 145_850_000.0 - 29_400_000.0);
    }
    // FM birds have no movable point.
    let mut f = Planner::fm(145_850_000, 436_795_000, 0, 1).unwrap();
    assert_eq!(f.set_point(436_795_000), Err(PlanError::OutsidePassband));
    assert!(matches!(f.transponder(), Transponder::Fm { .. }));
}

/// Tuning by ear: what the operator heard, turned back to the satellite
/// frame, is the point to keep.
#[test]
fn point_from_heard_round_trip() {
    let mut p = by_name("FO-29").unwrap().planner(1).unwrap();
    for rr in [-6.5, -1.0, 0.0, 2.0, 6.5] {
        p.set_point(435_850_000).unwrap();
        let f = p.at_range_rate(rr).unwrap();
        let back = Planner::point_from_heard(f.dn_hz, rr).unwrap();
        assert!(back.abs_diff(435_850_000) <= 1, "{rr}: {back}");
        p.set_point(back).unwrap();
    }
    assert_eq!(Planner::point_from_heard(435_850_000, f64::NAN), None);
    assert_eq!(Planner::point_from_heard(435_850_000, 30.0), None);
}

/// Refused, never clamped.
#[test]
fn refusals() {
    // Outside the amateur-satellite bands.
    assert_eq!(
        Planner::fm(146_520_000, 436_795_000, 0, 1),
        Err(PlanError::OutsideSatBand(Leg::Up))
    );
    assert_eq!(
        Planner::fm(145_850_000, 446_000_000, 0, 1),
        Err(PlanError::OutsideSatBand(Leg::Down))
    );
    // One-way allocations: 1260-1270 MHz is Earth to space only.
    assert!(in_sat_band(1_265_000_000, Leg::Up) && !in_sat_band(1_265_000_000, Leg::Down));
    assert!(!in_sat_band(5_840_000_000, Leg::Up) && in_sat_band(5_840_000_000, Leg::Down));
    // Edges included, one hertz outside refused.
    assert!(in_sat_band(144_000_000, Leg::Up) && in_sat_band(146_000_000, Leg::Up));
    assert!(!in_sat_band(143_999_999, Leg::Up) && !in_sat_band(146_000_001, Leg::Up));
    assert!(in_sat_band(435_000_000, Leg::Down) && !in_sat_band(434_999_999, Leg::Down));
    // AO-7 mode B's uplink (432 MHz) is outside 435-438: refused.
    assert_eq!(
        by_name("AO-7 B").unwrap().planner(1),
        Err(PlanError::OutsideSatBand(Leg::Up))
    );
    // A nominal uplink on the band edge is refused once Doppler pushes it out.
    let p = Planner::fm(146_000_000, 436_000_000, 0, 1).unwrap();
    assert!(p.at_range_rate(-5.0).is_ok());
    assert_eq!(
        p.at_range_rate(5.0),
        Err(PlanError::OutsideSatBand(Leg::Up))
    );
    // Bad tone, step, passband, range rate.
    assert_eq!(
        Planner::fm(145_850_000, 436_795_000, 671, 1),
        Err(PlanError::BadTone)
    );
    assert_eq!(
        Planner::fm(145_850_000, 436_795_000, 670, 100_001),
        Err(PlanError::BadStep)
    );
    assert_eq!(
        Planner::linear(
            145_900_000,
            146_000_000,
            435_800_000,
            435_850_000,
            true,
            435_800_000,
            1
        ),
        Err(PlanError::BadPassband)
    );
    assert_eq!(
        Planner::linear(
            146_000_000,
            145_900_000,
            435_900_000,
            435_800_000,
            true,
            435_800_000,
            1
        ),
        Err(PlanError::BadPassband)
    );
    assert_eq!(
        Planner::linear(
            145_900_000,
            146_000_000,
            435_800_000,
            435_900_000,
            true,
            435_950_000,
            1
        ),
        Err(PlanError::OutsidePassband)
    );
    let q = Planner::fm(145_850_000, 436_795_000, 0, 1).unwrap();
    for rr in [f64::NAN, f64::INFINITY, -21.0, 21.0] {
        assert_eq!(q.at_range_rate(rr), Err(PlanError::BadRangeRate));
    }
    // A plan with a bad step or reversed window writes nothing.
    let obs = Observer::new(LAT, LON, H_M).unwrap();
    let s = sat("iss");
    let mut out = [Default::default(); 4];
    assert_eq!(q.plan(&s, &obs, 20_000.0, 20_000.1, 0.0, &mut out), Ok(0));
    assert_eq!(q.plan(&s, &obs, 20_000.1, 20_000.0, 1.0, &mut out), Ok(0));
    assert_eq!(
        q.plan(&s, &obs, 20_000.0, 20_000.1, f64::NAN, &mut out),
        Ok(0)
    );
}

#[test]
fn rounding() {
    assert_eq!(round_to_step(145_849_996.4, 1), Some(145_849_996));
    assert_eq!(round_to_step(145_849_996.5, 1), Some(145_849_997));
    assert_eq!(round_to_step(145_849_996.5, 0), Some(145_849_997));
    assert_eq!(round_to_step(145_847_499.0, 5000), Some(145_845_000));
    assert_eq!(round_to_step(145_847_500.0, 5000), Some(145_850_000));
    assert_eq!(round_to_step(436_801_249.0, 2500), Some(436_800_000));
    assert_eq!(round_to_step(-1.0, 1), None);
    assert_eq!(round_to_step(f64::NAN, 1), None);
    assert_eq!(round_to_step(2e12, 1), None);
    // FM with a 5 kHz step (channel tuning): what the satellite hears is
    // off by at most 2.5 kHz.
    let p = Planner::fm(145_850_000, 436_795_000, 670, 5000).unwrap();
    for rr in [-7.0, -2.0, 0.5, 6.0] {
        let f = p.at_range_rate(rr).unwrap();
        assert_eq!(f.up_hz % 5000, 0);
        assert!((f.up_sat_hz - 145_850_000.0).abs() <= 2500.0 * 1.0001);
    }
}

/// The table: sources' date set, every tone standard and its encoder made
/// by tonesq, passbands sane, every bird but AO-7 mode B planned.
#[test]
fn bird_table() {
    assert_eq!(TABLE_DATE, (2026, 12, 20));
    let mut names: Vec<&str> = BIRDS.iter().map(|b| b.name).collect();
    names.sort_unstable();
    names.dedup();
    assert_eq!(names.len(), BIRDS.len(), "names unique");
    for b in &BIRDS {
        assert!(b.norad > 0);
        assert!(b.up_lo_hz <= b.up_hi_hz && b.dn_lo_hz <= b.dn_hi_hz);
        match b.kind {
            Kind::Fm => assert!(
                b.up_lo_hz == b.up_hi_hz && b.dn_lo_hz == b.dn_hi_hz,
                "{}",
                b.name
            ),
            Kind::Linear { .. } => {
                assert_eq!(
                    b.up_hi_hz - b.up_lo_hz,
                    b.dn_hi_hz - b.dn_lo_hz,
                    "{}",
                    b.name
                );
                assert_eq!(b.ctcss_dhz, 0);
            }
        }
        for t in [b.ctcss_dhz, b.arm_ctcss_dhz] {
            if t != 0 {
                assert!(tonesq::tables::ctcss_index(t).is_some(), "{} {t}", b.name);
                assert!(tonesq::encode::CtcssTx::new(48_000, t, 1000).is_some());
            }
        }
        let p = b.planner(1);
        if b.name == "AO-7 B" {
            assert!(p.is_err());
            continue;
        }
        let p = p.unwrap_or_else(|e| panic!("{}: {e:?}", b.name));
        assert_eq!(p.tone_encoder(48_000, 1000).is_some(), b.ctcss_dhz != 0);
        // Every bird plans at the fastest LEO range rate both ways.
        for rr in [-7.8, 7.8] {
            p.at_range_rate(rr)
                .unwrap_or_else(|e| panic!("{} {rr}: {e:?}", b.name));
        }
        // Everything listed is workable by the IC-705's ranges.
        assert!(b.ic705_ok(), "{}", b.name);
    }
    let so50 = by_name("so-50").unwrap();
    assert_eq!(
        (so50.ctcss_dhz, so50.arm_ctcss_dhz, so50.norad),
        (670, 744, 27_607)
    );
    assert_eq!(by_norad(25_544).unwrap().name, "ISS");
    assert_eq!(by_norad(7_530).unwrap().name, "AO-7 A");
    assert_eq!(by_name("MO-122").unwrap().status, Status::Inactive);
    assert!(by_name("QO-100").is_none());
}

/// The tone generator for a bird gives the tone it should: count zero
/// crossings over 10 s at 8 kHz (67.0 Hz: 670 cycles).
#[test]
fn tone_encoder_frequency() {
    let p = by_name("ISS").unwrap().planner(1).unwrap();
    let mut enc = p.tone_encoder(8000, 10_000).unwrap();
    let mut buf = vec![0i16; 80_000];
    enc.fill(&mut buf);
    let ups = buf.windows(2).filter(|w| w[0] < 0 && w[1] >= 0).count();
    assert!((669..=671).contains(&ups), "{ups}");
}
