//! Pass prediction checked by brute force: elevation every second.

use sat::look::Observer;
use sat::pass::{find_passes, sky_xy, track, Pass, TrackPoint};
use sat::sgp4::Sgp4;
use sat::tle::{CardFile, Entry, Tle};

const ISS1: &str = "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927";
const ISS2: &str = "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537";
const SEC: f64 = 1.0 / 86_400.0;

fn iss() -> Sgp4 {
    Sgp4::new(&Tle::parse(ISS1, ISS2).unwrap()).unwrap()
}

/// The made-up polar orbiter of `data/look_skyfield.csv`.
fn polar() -> Sgp4 {
    let text = include_str!("data/look_skyfield.csv");
    let lines: Vec<&str> = text
        .lines()
        .filter_map(|l| l.strip_prefix("#TLE polar "))
        .collect();
    let card = format!("POLAR\n{}\n{}\n", lines[0], lines[1]);
    match CardFile::new(&card).next() {
        Some(Entry::Ok(t)) => Sgp4::new(&t).unwrap(),
        e => panic!("{e:?}"),
    }
}

/// (aos, los, max elevation) found by stepping one second at a time.
fn brute(sat: &Sgp4, obs: &Observer, start: f64, end: f64, min_el: f64) -> Vec<(f64, f64, f64)> {
    let mut v = Vec::new();
    let mut cur: Option<(f64, f64)> = None;
    let n = ((end - start) / SEC) as i64;
    for k in 0..=n {
        let t = start + k as f64 * SEC;
        let el = obs.look(sat, t).unwrap().el_deg;
        match (&mut cur, el >= min_el) {
            (None, true) => cur = Some((t, el)),
            (Some((_, m)), true) => *m = m.max(el),
            (Some((a, m)), false) => {
                v.push((*a, t, *m));
                cur = None;
            }
            (None, false) => {}
        }
    }
    if let Some((a, m)) = cur {
        v.push((a, end, m));
    }
    v
}

fn compare(name: &str, sat: &Sgp4, obs: &Observer, start: f64, days: f64, min_el: f64) -> usize {
    let end = start + days;
    let mut out = [Pass::default(); 64];
    let s = find_passes(sat, obs, start, end, min_el, &mut out);
    assert_eq!(s.stopped, None);
    let b = brute(sat, obs, start, end, min_el);
    let found = &out[..s.found];
    assert_eq!(
        found.len(),
        b.len(),
        "{name}: {} passes, brute force {}",
        found.len(),
        b.len()
    );
    for (p, (a, l, m)) in found.iter().zip(b.iter()) {
        // Brute force lands on the first whole second above (AOS) and the
        // first below (LOS): the crossing is in the second before it. The
        // search bisects to 0.05 s, so allow that much either side.
        let tol = 0.05 * SEC;
        assert!(
            p.up_at_start || (p.aos <= *a + tol && *a - p.aos < SEC + tol),
            "{name}: aos {} vs {}",
            p.aos,
            a
        );
        assert!(
            p.up_at_end || (p.los <= *l + tol && *l - p.los < SEC + tol),
            "{name}: los {} vs {}",
            p.los,
            l
        );
        // The true peak is at least the best sampled second, and not much more.
        assert!(
            p.max_el_deg >= m - 1e-6 && p.max_el_deg - m < 0.02,
            "{name}: max {} vs {}",
            p.max_el_deg,
            m
        );
        assert!(p.aos <= p.tca && p.tca <= p.los);
        let at_tca = obs.look(sat, p.tca).unwrap();
        assert!((at_tca.el_deg - p.max_el_deg).abs() < 1e-9);
        assert!((at_tca.az_deg - p.tca_az_deg).abs() < 1e-9);
        assert!(p.max_el_deg >= min_el);
    }
    // In time order, not overlapping.
    for w in found.windows(2) {
        assert!(w[0].los < w[1].aos);
    }
    println!(
        "{name}: {} passes over {days} days above {min_el} deg, all within 1 s of brute force",
        found.len()
    );
    found.len()
}

#[test]
fn iss_from_boston_two_days() {
    let sat = iss();
    let obs = Observer::new(42.36, -71.06, 20.0).unwrap();
    assert!(compare("ISS Boston 0", &sat, &obs, sat.epoch, 2.0, 0.0) >= 6);
    compare("ISS Boston 10", &sat, &obs, sat.epoch, 2.0, 10.0);
}

#[test]
fn across_the_date_line() {
    let sat = iss();
    for lon in [179.99, -179.99, 180.0] {
        let obs = Observer::new(-17.8, lon, 5.0).unwrap();
        assert!(compare("ISS Fiji", &sat, &obs, sat.epoch + 0.3, 2.0, 0.0) >= 4);
    }
}

#[test]
fn near_the_poles() {
    let sat = polar();
    let north = Observer::new(89.9, 0.0, 0.0).unwrap();
    // A 98.7 degree orbit is seen on nearly every revolution near a pole.
    assert!(compare("polar 89.9N", &sat, &north, sat.epoch, 1.0, 0.0) >= 12);
    let south = Observer::new(-89.5, 77.0, 2800.0).unwrap();
    assert!(compare("polar 89.5S", &sat, &south, sat.epoch, 1.0, 5.0) >= 12);
    // The ISS (51.6 degrees) never rises at 89.9 N.
    let iss = iss();
    let mut out = [Pass::default(); 4];
    assert_eq!(
        find_passes(&iss, &north, iss.epoch, iss.epoch + 2.0, 0.0, &mut out).found,
        0
    );
}

#[test]
fn a_pass_too_short_for_the_coarse_step_is_still_found() {
    // Put the minimum just under a pass's peak, so the satellite is above
    // it for only some seconds: shorter than the 30 s coarse step.
    let sat = iss();
    let obs = Observer::new(42.36, -71.06, 20.0).unwrap();
    let mut out = [Pass::default(); 16];
    let s = find_passes(&sat, &obs, sat.epoch, sat.epoch + 1.0, 0.0, &mut out);
    let p = out[..s.found]
        .iter()
        .max_by(|a, b| a.max_el_deg.total_cmp(&b.max_el_deg))
        .unwrap();
    let min_el = p.max_el_deg - 0.01;
    let mut short = [Pass::default(); 4];
    let r = find_passes(&sat, &obs, p.aos - 0.01, p.los + 0.01, min_el, &mut short);
    assert_eq!(r.found, 1);
    let len_s = (short[0].los - short[0].aos) * 86_400.0;
    assert!(len_s < 30.0, "{len_s}");
    assert!((short[0].tca - p.tca).abs() < 1.0 * SEC);
    println!("short pass found: {len_s:.1} s above {min_el:.2} deg");
}

#[test]
fn window_edges() {
    let sat = iss();
    let obs = Observer::new(42.36, -71.06, 20.0).unwrap();
    let mut out = [Pass::default(); 16];
    let s = find_passes(&sat, &obs, sat.epoch, sat.epoch + 1.0, 0.0, &mut out);
    let p = out[0];
    let mid = 0.5 * (p.aos + p.los);
    // Window starting in the middle of the pass.
    let mut w = [Pass::default(); 4];
    let r = find_passes(&sat, &obs, mid, p.los + 0.01, 0.0, &mut w);
    assert_eq!(r.found, 1);
    assert!(w[0].up_at_start && !w[0].up_at_end && w[0].aos == mid);
    assert!((w[0].los - p.los).abs() < 0.1 * SEC);
    // Window ending in the middle.
    let r = find_passes(&sat, &obs, p.aos - 0.01, mid, 0.0, &mut w);
    assert_eq!(r.found, 1);
    assert!(!w[0].up_at_start && w[0].up_at_end && w[0].los == mid);
    // Ending while still rising: the highest point is the window's end.
    let cut = p.aos + 60.0 * SEC;
    let r = find_passes(&sat, &obs, p.aos - 0.01, cut, 0.0, &mut w);
    assert_eq!(r.found, 1);
    assert_eq!(w[0].tca, cut);
    assert_eq!(w[0].max_el_deg, obs.look(&sat, cut).unwrap().el_deg);
    // Room for fewer than there are.
    let mut one = [Pass::default(); 1];
    let r = find_passes(&sat, &obs, sat.epoch, sat.epoch + 1.0, 0.0, &mut one);
    assert_eq!(r.found, 1);
    assert_eq!(one[0], out[0]);
    // Empty and backwards windows.
    assert_eq!(
        find_passes(&sat, &obs, sat.epoch, sat.epoch, 0.0, &mut w).found,
        0
    );
    assert_eq!(
        find_passes(&sat, &obs, sat.epoch + 1.0, sat.epoch, 0.0, &mut w).found,
        0
    );
    assert!(s.found >= 3);
}

#[test]
fn a_decaying_satellite_stops_the_search_with_the_error() {
    // Case 28872 of the verification set decays about 50 minutes after
    // its epoch (see tests/verify.rs).
    let l1 = "1 28872U 05037B   05333.02012661  .25992681  00000-0  24476-3 0  1534";
    let l2 = "2 28872  96.4736 157.9986 0303955 244.0492 110.6523 16.46015938 10708";
    let sat = Sgp4::new(&Tle::parse_opts(None, l1, l2, false).unwrap()).unwrap();
    let obs = Observer::new(0.0, 0.0, 0.0).unwrap();
    let mut out = [Pass::default(); 4];
    let s = find_passes(&sat, &obs, sat.epoch, sat.epoch + 1.0, 0.0, &mut out);
    assert_eq!(s.stopped, Some(sat::Error::Decayed));
}

#[test]
fn track_and_sky_plot() {
    let sat = iss();
    let obs = Observer::new(42.36, -71.06, 20.0).unwrap();
    let mut out = [Pass::default(); 8];
    let s = find_passes(&sat, &obs, sat.epoch, sat.epoch + 1.0, 0.0, &mut out);
    assert!(s.found > 0);
    let p = out[0];
    let mut pts = [TrackPoint::default(); 200];
    let n = track(&sat, &obs, p.aos, p.los, 10.0, &mut pts).unwrap();
    assert!((2..200).contains(&n));
    assert_eq!(pts[0].t, p.aos);
    assert_eq!(pts[n - 1].t, p.los);
    assert!(pts[0].el_deg.abs() < 0.01 && pts[n - 1].el_deg.abs() < 0.01);
    assert!((pts[0].az_deg - p.aos_az_deg).abs() < 1e-6);
    for w in pts[..n].windows(2) {
        let dt = (w[1].t - w[0].t) * 86_400.0;
        assert!(dt > 0.0 && dt <= 10.0 + 1e-6);
    }
    // Capped by the room given.
    let mut few = [TrackPoint::default(); 3];
    assert_eq!(track(&sat, &obs, p.aos, p.los, 10.0, &mut few).unwrap(), 3);
    assert_eq!(track(&sat, &obs, p.los, p.aos, 10.0, &mut few).unwrap(), 0);
    assert_eq!(track(&sat, &obs, p.aos, p.los, 0.0, &mut few).unwrap(), 0);

    // Sky plot: zenith in the middle, north up, east right, horizon on the rim.
    let r = 100.0;
    let close = |a: (f64, f64), b: (f64, f64)| (a.0 - b.0).abs() < 1e-9 && (a.1 - b.1).abs() < 1e-9;
    assert!(close(sky_xy(123.0, 90.0, r), (0.0, 0.0)));
    assert!(close(sky_xy(0.0, 0.0, r), (0.0, -100.0)));
    assert!(close(sky_xy(90.0, 0.0, r), (100.0, 0.0)));
    assert!(close(sky_xy(180.0, 45.0, r), (0.0, 50.0)));
    assert!(close(sky_xy(270.0, -10.0, r), (-100.0, 0.0)));
}

#[test]
fn deep_space_passes() {
    // A geostationary satellite (verification set 26900): seen from near
    // the point under it, it stays up all day, so one pass cut by both
    // ends of the window.
    let l1 = "1 26900U 01039A   06106.74503247  .00000045  00000-0  10000-3 0  8290";
    let l2 = "2 26900   0.0164 266.5378 0003319  86.1794 182.2590  1.00273847 16981";
    let geo = Sgp4::new(&Tle::parse(l1, l2).unwrap()).unwrap();
    assert!(geo.period_min() > 1400.0);
    let sub = Observer::new(0.0, 0.0, 0.0)
        .unwrap()
        .look(&geo, geo.epoch)
        .unwrap();
    let under = Observer::new(1.0, sub.sat_lon_deg + 5.0, 0.0).unwrap();
    let mut out = [Pass::default(); 4];
    let s = find_passes(&geo, &under, geo.epoch, geo.epoch + 1.0, 0.0, &mut out);
    assert_eq!(s.found, 1);
    assert!(out[0].up_at_start && out[0].up_at_end);
    assert!(out[0].max_el_deg > 70.0, "{}", out[0].max_el_deg);
    // From the other side of the Earth it never rises.
    let far = Observer::new(0.0, sub.sat_lon_deg + 180.0, 0.0).unwrap();
    assert_eq!(
        find_passes(&geo, &far, geo.epoch, geo.epoch + 1.0, 0.0, &mut out).found,
        0
    );

    // A Molniya (12 h, eccentricity 0.69) against brute force from Boston.
    let m1 = "1 08195U 75081A   06176.33215444  .00000099  00000-0  11873-3 0   813";
    let m2 = "2 08195  64.1586 279.0717 6877146 264.7651  20.2257  2.00491383225656";
    let mol = Sgp4::new(&Tle::parse(m1, m2).unwrap()).unwrap();
    let boston = Observer::new(42.36, -71.06, 20.0).unwrap();
    assert!(compare("Molniya Boston", &mol, &boston, mol.epoch, 2.0, 0.0) >= 2);
}
