//! Look angles, the point under the satellite, range rate and Doppler.

use sat::look::{doppler_rx, ecef_to_geodetic, geodetic_to_ecef, Observer, C_KM_S, OMEGA_E};
use sat::sgp4::{Sgp4, State};
use sat::time::gmst;
use sat::tle::Tle;

const ISS1: &str = "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927";
const ISS2: &str = "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537";
const REF: &str = include_str!("data/look_skyfield.csv");

fn ang_diff(a: f64, b: f64) -> f64 {
    let d = (a - b).rem_euclid(360.0);
    d.min(360.0 - d)
}

/// Against Skyfield 1.55 (MIT), run as a black box by
/// `data/gen_look_skyfield.py`: four satellites (the ISS example set, a
/// made-up polar orbiter, and two deep-space sets from the verification
/// file: a Molniya and a geostationary one), five observers (Boston, both
/// sides of the date line at Fiji, and for the polar orbiter 85 N and
/// 89.5 S at 2800 m), every 7 minutes for a day.
///
/// Skyfield turns TEME into the Earth frame with apparent sidereal time
/// and its own UT1; we use mean sidereal time with UT1 = UTC (see the
/// `look` module), so small differences are expected: we allow 0.05
/// degrees (about 0.4 km sideways at 500 km) and 2 m/s of range rate
/// above the horizon, and report the largest. The largest range
/// difference above the horizon (0.12 km with the ISS closing at 5.4
/// km/s) amounts to about 23 ms in how the two count time from the epoch.
#[test]
fn matches_skyfield() {
    // "#TLE <name> <line>" pairs at the end of the file.
    let mut lines: Vec<(&str, &str)> = Vec::new();
    for l in REF.lines().filter_map(|l| l.strip_prefix("#TLE ")) {
        let (name, line) = l.split_once(' ').unwrap();
        lines.push((name, line));
    }
    let sats: Vec<(&str, Sgp4)> = lines
        .chunks(2)
        .map(|p| {
            (
                p[0].0,
                Sgp4::new(&Tle::parse(p[0].1, p[1].1).unwrap()).unwrap(),
            )
        })
        .collect();
    assert_eq!(sats.len(), 4);
    assert!(sats.iter().filter(|s| s.1.period_min() >= 225.0).count() == 2);
    assert_eq!(
        Sgp4::new(&Tle::parse(ISS1, ISS2).unwrap()).unwrap(),
        sats[0].1
    );
    let (mut n, mut up) = (0, 0);
    let (mut d_az, mut d_el, mut d_r, mut d_rr, mut d_ll, mut d_alt) =
        (0.0f64, 0.0f64, 0.0f64, 0.0f64, 0.0f64, 0.0f64);
    for l in REF.lines().filter(|l| !l.starts_with('#')) {
        let f: Vec<&str> = l.split(',').collect();
        let v: Vec<f64> = f[2..].iter().map(|s| s.parse().unwrap()).collect();
        let sat = &sats.iter().find(|s| s.0 == f[0]).unwrap().1;
        let obs = Observer::new(v[0], v[1], v[2]).unwrap();
        let t = sat.epoch + v[3] / 1440.0;
        let lk = obs.look(sat, t).unwrap();
        let (az, el, range, rr, slat, slon, salt) = (v[4], v[5], v[6], v[7], v[8], v[9], v[10]);
        // Ranges up to the far side of the Earth: compare angles as
        // sideways distance so far-away points are not over-weighted.
        d_el = d_el.max((lk.el_deg - el).abs());
        if el.abs() < 89.0 {
            d_az = d_az.max(ang_diff(lk.az_deg, az) * el.to_radians().cos());
        }
        d_r = d_r.max((lk.range_km - range).abs() / range);
        d_ll = d_ll
            .max((lk.sat_lat_deg - slat).abs())
            .max(ang_diff(lk.sat_lon_deg, slon) * slat.to_radians().cos());
        d_alt = d_alt.max((lk.sat_alt_km - salt).abs());
        if el > 0.0 {
            up += 1;
            d_rr = d_rr.max((lk.range_rate_km_s - rr).abs());
            assert!((lk.el_deg - el).abs() < 0.05, "{l}: el {}", lk.el_deg);
            assert!(
                ang_diff(lk.az_deg, az) * el.to_radians().cos() < 0.05,
                "{l}: az {}",
                lk.az_deg
            );
            assert!(
                (lk.range_km - range).abs() < 1.0,
                "{l}: range {}",
                lk.range_km
            );
            assert!(
                (lk.range_rate_km_s - rr).abs() < 0.002,
                "{l}: range rate {}",
                lk.range_rate_km_s
            );
        }
        assert!(
            (lk.sat_alt_km - salt).abs() < 0.1,
            "{l}: alt {}",
            lk.sat_alt_km
        );
        assert!(
            (lk.sat_lat_deg - slat).abs() < 0.05,
            "{l}: lat {}",
            lk.sat_lat_deg
        );
        assert!(
            ang_diff(lk.sat_lon_deg, slon) < 0.05,
            "{l}: lon {}",
            lk.sat_lon_deg
        );
        n += 1;
    }
    println!(
        "skyfield: {n} points ({up} above the horizon); max d_el {d_el:.4} deg, d_az*cos(el) {d_az:.4} deg, range {:.2e} relative, range rate (up) {:.2} m/s, sub-point {d_ll:.4} deg, alt {:.1} m",
        d_r,
        d_rr * 1000.0,
        d_alt * 1000.0
    );
    assert!(n > 1500 && up > 50);
}

#[test]
fn geodetic_round_trip_everywhere() {
    for lat in [-90.0, -89.999, -60.0, -1.0, 0.0, 0.5, 45.0, 89.9, 90.0f64] {
        for lon in [-180.0, -179.99, -90.0, 0.0, 33.3, 179.99, 180.0f64] {
            for h in [-0.4, 0.0, 2.8, 400.0, 35786.0f64] {
                let e = geodetic_to_ecef(lat.to_radians(), lon.to_radians(), h);
                let (la, lo, hh) = ecef_to_geodetic(e);
                assert!(
                    (la.to_degrees() - lat).abs() < 1e-9,
                    "{lat} {lon} {h}: lat {}",
                    la.to_degrees()
                );
                assert!((hh - h).abs() < 1e-6, "{lat} {lon} {h}: h {hh}");
                if lat.abs() < 90.0 {
                    assert!(
                        ang_diff(lo.to_degrees(), lon) < 1e-9,
                        "{lat} {lon}: lon {}",
                        lo.to_degrees()
                    );
                }
            }
        }
    }
}

/// A TEME state that sits at a given Earth-fixed position, still in the
/// Earth frame (velocity = Earth's turning only).
fn fixed_point(ecef: [f64; 3], t: f64) -> State {
    let g = gmst(t);
    let (s, c) = (g.sin(), g.cos());
    let r = [
        c * ecef[0] - s * ecef[1],
        s * ecef[0] + c * ecef[1],
        ecef[2],
    ];
    State {
        r,
        v: [-OMEGA_E * r[1], OMEGA_E * r[0], 0.0],
    }
}

fn offset(obs: &Observer, north: f64, east: f64, up: f64) -> [f64; 3] {
    let (sl, cl) = (obs.lat_rad.sin(), obs.lat_rad.cos());
    let (so, co) = (obs.lon_rad.sin(), obs.lon_rad.cos());
    let o = obs.ecef();
    let n = [-sl * co, -sl * so, cl];
    let e = [-so, co, 0.0];
    let u = [cl * co, cl * so, sl];
    [0, 1, 2].map(|k| o[k] + north * n[k] + east * e[k] + up * u[k])
}

#[test]
fn geometry_of_points_placed_around_the_observer() {
    let t = 20_000.25;
    for (lat, lon) in [
        (42.36, -71.06),
        (-17.8, 179.99),
        (-17.8, -179.99),
        (89.9, 0.0),
        (-89.9, 120.0),
        (0.0, 0.0),
    ] {
        let obs = Observer::new(lat, lon, 50.0).unwrap();
        let cases = [
            (0.0, 0.0, 500.0, None, 90.0),
            (500.0, 0.0, 500.0, Some(0.0), 45.0),
            (0.0, 500.0, 500.0, Some(90.0), 45.0),
            (-500.0, 0.0, 0.0, Some(180.0), 0.0),
            (0.0, -500.0, -500.0, Some(270.0), -45.0),
        ];
        for (n, e, u, az, el) in cases {
            let st = fixed_point(offset(&obs, n, e, u), t);
            let lk = obs.look_at(&st, t);
            assert!(
                (lk.el_deg - el).abs() < 1e-6,
                "{lat},{lon} {n},{e},{u}: el {}",
                lk.el_deg
            );
            if let Some(az) = az {
                assert!(
                    ang_diff(lk.az_deg, az) < 1e-6,
                    "{lat},{lon}: az {}",
                    lk.az_deg
                );
            }
            let range = (n * n + e * e + u * u).sqrt();
            assert!((lk.range_km - range).abs() < 1e-6);
            // Fixed in the Earth frame: no range rate.
            assert!(lk.range_rate_km_s.abs() < 1e-9, "{}", lk.range_rate_km_s);
            assert!((0.0..360.0).contains(&lk.az_deg));
        }
    }
}

#[test]
fn range_rate_is_the_derivative_of_range() {
    let iss = Sgp4::new(&Tle::parse(ISS1, ISS2).unwrap()).unwrap();
    let obs = Observer::new(42.36, -71.06, 20.0).unwrap();
    let h = 0.5 / 86_400.0;
    let mut worst = 0.0f64;
    let (mut approaching, mut receding) = (0, 0);
    for k in 0..2000 {
        let t = iss.epoch + f64::from(k) * 43.0 / 86_400.0;
        let lk = obs.look(&iss, t).unwrap();
        // Five-point central difference (error of order h^4), h = 0.5 s.
        let r = |k: f64| obs.look(&iss, t + k * h).unwrap().range_km;
        let numeric = (-r(2.0) + 8.0 * r(1.0) - 8.0 * r(-1.0) + r(-2.0)) / (12.0 * 0.5);
        worst = worst.max((numeric - lk.range_rate_km_s).abs());
        if lk.range_rate_km_s < 0.0 {
            approaching += 1;
        } else {
            receding += 1;
        }
    }
    println!(
        "range rate vs numeric derivative: worst {:.3} mm/s",
        worst * 1e6
    );
    // SGP4's velocity is its own analytic formula, not exactly the time
    // derivative of its position: for this set they differ by up to about
    // 2 cm/s in TEME (measured with the same five-point difference). So
    // 5 cm/s, which is 0.07 Hz of Doppler at 435 MHz.
    assert!(worst < 5e-5, "{worst}");
    assert!(approaching > 500 && receding > 500);
}

#[test]
fn doppler_sign_and_size() {
    // Approaching: heard higher. Receding: lower. Size f v / c.
    let f = 145_800_000.0;
    assert!(doppler_rx(f, -7.0) > f);
    assert!(doppler_rx(f, 7.0) < f);
    assert_eq!(doppler_rx(f, 0.0), f);
    let shift = doppler_rx(f, -7.0) - f;
    assert!((shift - f * 7.0 / C_KM_S).abs() < 1e-6);
    assert!((shift - 3404.4).abs() < 0.1, "{shift}");

    // Over a day of ISS passes the shift at 437.8 MHz stays within the
    // largest possible (orbital speed plus the Earth's turning, ~8.1 km/s)
    // and follows the range rate.
    let iss = Sgp4::new(&Tle::parse(ISS1, ISS2).unwrap()).unwrap();
    let obs = Observer::new(42.36, -71.06, 20.0).unwrap();
    let f = 437_800_000.0;
    let (mut lo, mut hi) = (f, f);
    for k in 0..1440 {
        let lk = obs.look(&iss, iss.epoch + f64::from(k) / 1440.0).unwrap();
        if lk.el_deg > 0.0 {
            let rx = lk.rx_freq_hz(f);
            lo = lo.min(rx);
            hi = hi.max(rx);
            assert_eq!(rx > f, lk.range_rate_km_s < 0.0);
        }
    }
    let limit = f * 8.1 / C_KM_S;
    println!(
        "ISS at 437.8 MHz: {:+.0} .. {:+.0} Hz (limit {limit:.0})",
        lo - f,
        hi - f
    );
    assert!(hi - f < limit && f - lo < limit);
    assert!(
        hi - f > 5000.0 && f - lo > 5000.0,
        "passes should show several kHz"
    );
}

#[test]
fn observer_limits() {
    assert!(Observer::new(90.1, 0.0, 0.0).is_none());
    assert!(Observer::new(-90.1, 0.0, 0.0).is_none());
    assert!(Observer::new(0.0, 360.1, 0.0).is_none());
    assert!(Observer::new(0.0, -180.1, 0.0).is_none());
    assert!(Observer::new(0.0, 0.0, -2000.0).is_none());
    assert!(Observer::new(f64::NAN, 0.0, 0.0).is_none());
    assert!(Observer::new(90.0, 180.0, 8848.0).is_some());
}
