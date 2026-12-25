//! Random and damaged-input fuzzing of the new beta.4 app libraries that
//! read files, text or numbers from outside the radio:
//!
//! - `route`: the GPX reader, the plain `lat,lon` waypoint reader, and the
//!   repeater-directory collector that places a CSV against a route;
//! - `dxcluster`: the DX-cluster telnet line parser, the callsign-prefix
//!   lookup, and the spot store (dedup and age-out);
//! - `propagation`: the Maidenhead locator reader and the whole MUF/LUF
//!   path estimate chain, with any space-weather and time inputs;
//! - `battery`: the time-left estimator fed any stream of readings.
//!
//! Every one takes bytes from a card or a socket, or numbers from the
//! sub-CPU, so none of it may panic, hang or read out of bounds on junk.
#![allow(clippy::unwrap_used, clippy::needless_range_loop, dead_code)]

use std::hint::black_box;

fn lines(b: &[u8]) -> impl Iterator<Item = &[u8]> {
    b.split(|&c| c == b'\n')
        .map(|l| l.strip_suffix(b"\r").unwrap_or(l))
}

/// Read 8 bytes at a time as two little-endian `i32`s: arbitrary
/// coordinates, deliberately including values far off the globe, so the
/// geometry is hammered with inputs the GPX/CSV readers would reject.
fn points_from_bytes(b: &[u8], max: usize) -> Vec<route::Point> {
    let mut v = Vec::new();
    for c in b.chunks(8) {
        if v.len() >= max {
            break;
        }
        let mut w = [0u8; 8];
        w[..c.len()].copy_from_slice(c);
        let lat = i32::from_le_bytes([w[0], w[1], w[2], w[3]]);
        let lon = i32::from_le_bytes([w[4], w[5], w[6], w[7]]);
        v.push(route::Point::new(lat, lon));
    }
    v
}

// ---------------------------------------------------------------- route ----

#[test]
fn route_gpx_reader() {
    let seed: &[u8] = br#"<?xml version="1.0"?>
<gpx version="1.1" creator="x" xmlns="http://www.topografix.com/GPX/1/1">
  <trk><name>Drive</name><trkseg>
    <trkpt lat="42.3601" lon="-71.0589"><ele>5</ele></trkpt>
    <trkpt lat='41.8240' lon='-71.4128'/>
    <trkpt lat="40.7128" lon="-74.0060"></trkpt>
  </trkseg></trk>
  <rte><rtept lat="39.9526" lon="-75.1652"/></rte>
  <wpt lat="38.9072" lon="-77.0369"><name>DC</name></wpt>
</gpx>"#;
    let seed2: &[u8] = b"<trkpt lat=\"90\" lon=\"180\"/><wpt lat=\"-90.0000001\" lon=\"1e9\"/>";
    fuzzkit::bytes("route_gpx", 200_000, &[seed, seed2], 8000, |b| {
        let mut out = [route::Point::new(0, 0); 64];
        let (written, skipped) = route::gpx::parse(b, &mut out);
        assert!(written <= out.len());
        assert!(written + skipped >= written);
        let route = &out[..written];
        for p in route {
            assert!(p.valid(), "gpx wrote an off-globe point");
        }
        let _ = black_box(route::length_m(route));
        // nearest approach for a handful of probe points, valid and not
        for &(la, lo) in &[
            (0i32, 0i32),
            (i32::MAX, i32::MIN),
            (420_000_000, -710_000_000),
        ] {
            let _ = black_box(route::nearest_approach(route, la, lo));
        }
    });
}

#[test]
fn route_waypoints_and_latlon() {
    let seed: &[u8] = b"# a route\n42.3601,-71.0589\n41.824, -71.4128\n\n40.7128,-74.0060\nbad line\n,\n90,180\n-91,0\n";
    fuzzkit::bytes("route_waypoints", 200_000, &[seed], 4000, |b| {
        let mut out = [route::Point::new(0, 0); 48];
        let (written, _skipped) = route::waypoints(b, &mut out);
        assert!(written <= out.len());
        for p in &out[..written] {
            assert!(p.valid(), "waypoints wrote an off-globe point");
        }
        for l in lines(b) {
            if let Some(p) = route::parse_latlon(l) {
                assert!(p.valid(), "parse_latlon returned an off-globe point");
            }
        }
    });
}

#[test]
fn route_geometry_arbitrary_points() {
    // Drive the spherical cross-track maths with wholly arbitrary (often
    // off-globe) coordinate words: it must never panic or produce a NaN.
    fuzzkit::bytes("route_geometry", 300_000, &[], 2000, |b| {
        let route = points_from_bytes(b, 128);
        let _ = black_box(route::length_m(&route));
        // probe with the first point's words as the query, plus extremes
        let (qlat, qlon) = route
            .first()
            .map(|p| (p.lat_e7, p.lon_e7))
            .unwrap_or((0, 0));
        for &(la, lo) in &[
            (qlat, qlon),
            (0, 0),
            (900_000_000, 1_800_000_000),
            (-900_000_000, -1_800_000_000),
            (i32::MAX, i32::MAX),
        ] {
            if let Some(a) = route::nearest_approach(&route, la, lo) {
                assert!(a.along_m <= 20_040_000, "along past half the globe");
            }
        }
    });
}

#[test]
fn route_collector_csv() {
    // A fixed route; feed it fuzzed repeater-directory CSV lines.
    let seed: &[u8] = b"Frequency,Offset,Tone,Mode,Call,Name,Lat,Lon\n\
146.940,-0.600,100.0,FM,TEST1,Hilltop,42.3601,-71.0589\n\
145.670,,,DSTAR,TEST2,\"Town, Main St\",41.8,-71.4\n\
442.100,+5.000,88.5,DMR,K1ABC,\"Quoted \"\"name\"\"\",40.7,-74.0\n";
    fuzzkit::bytes("route_collector", 150_000, &[seed], 4000, |b| {
        let route = [
            route::Point::new(423_601_000, -710_589_000),
            route::Point::new(407_128_000, -740_060_000),
        ];
        let mut hits = [None; 16];
        let Some(mut col) = route::Collector::new(&route, 50_000, &mut hits) else {
            return;
        };
        for l in lines(b).take(10_000) {
            col.line(l);
        }
        let n = col.count();
        assert!(n <= 16);
        let _ = black_box(col.get(n));
        let mut prev = 0u64;
        for h in col.hits() {
            assert!(h.along_m >= prev, "hits not in travel order");
            prev = h.along_m;
        }
        let refs: Vec<&route::Hit> = col.hits().collect();
        let mut list = Box::new(presets::List::<16>::new());
        let added = route::to_presets(&refs, &mut list);
        assert!(added <= refs.len());
    });
}

// ------------------------------------------------------------ dxcluster ----

#[test]
fn dxcluster_line_parser() {
    let seeds: &[&[u8]] = &[
        b"DX de W1ABC:     14074.0  K1ABC        FT8  -12 dB            1830Z\r\n",
        b"DX de EA5HVK-#:  7004.1   JA1XYZ       CW 599 TNX            0012Z FN41\r\n",
        b"WWV de AA0A <18Z> : SFI=140, A=7, K=2, No Storms -> No Storms\r\n",
        b"WCY de DK0WCY-1 <12> : K=3 expK=2 A=15 R=90 SFI=142 SA=qui GMF=qui Au=no\r\n",
        b"To ALL de K9ABC: anyone on 6m?\r\n",
        b"login: \r\nPlease enter your call:\r\n",
    ];
    fuzzkit::bytes("dxc_line", 400_000, seeds, 2000, |b| {
        for l in lines(b) {
            let parsed = dxcluster::line::parse_line(l);
            match parsed {
                dxcluster::line::Line::Spot(s) => {
                    let _ = black_box(s.freq_hz);
                    let _ = black_box(s.dx.as_bytes().len());
                    let _ = black_box(s.spotter.as_bytes().len());
                    let _ = black_box(s.comment.as_bytes().len());
                }
                dxcluster::line::Line::Wwv(_) | dxcluster::line::Line::Wcy(_) => {}
                dxcluster::line::Line::Announce(a) => {
                    let _ = black_box(a.text.as_bytes().len());
                }
                dxcluster::line::Line::Ignore => {}
            }
        }
    });
}

#[test]
fn dxcluster_prefix_lookup() {
    let seeds: &[&[u8]] = &[
        b"W1ABC",
        b"K1ABC/P",
        b"EA5HVK",
        b"VP2E/K1ABC",
        b"JA1XYZ/4",
        b"9A1AA",
        b"3DA0ABC",
        b"VK9/W1ABC",
        b"ZZ9ZZ",
        b"/",
        b"//",
        b"-",
        b"K1ABC-7",
    ];
    fuzzkit::bytes("dxc_prefix", 400_000, seeds, 40, |b| {
        let _ = black_box(dxcluster::prefix::lookup(b));
        let mut out = [0u8; dxcluster::prefix::MAX_CALL];
        if let Ok(n) = dxcluster::prefix::location_prefix(b, &mut out) {
            assert!(n <= dxcluster::prefix::MAX_CALL);
        }
        let _ = black_box(dxcluster::mode::ModeClass::from_word(b));
        let _ = black_box(dxcluster::mode::ModeClass::from_comment(b));
    });
}

#[test]
fn dxcluster_store_and_filter() {
    // Parse fuzzed lines into spots and drive the store, filter and
    // worked-marker with arbitrary clocks.
    let seeds: &[&[u8]] = &[b"DX de W1ABC: 14074.0 K1ABC FT8 -12 dB 1830Z\n\
DX de W2DEF: 7004.1 JA1XYZ CW 1831Z\n\
DX de W1ABC: 14074.0 K1ABC FT8 -10 dB 1832Z\n\
DX de W3GHI: 50313.0 G0ABC FT8 1833Z\n"];
    fuzzkit::bytes("dxc_store", 150_000, seeds, 4000, |b| {
        let mut store = Box::new(dxcluster::store::SpotStore::<32>::new(600, 3600));
        store.set_freq_tol(200);
        let mut filter = dxcluster::filter::Filter::default();
        filter
            .allow_band(0)
            .allow_mode(dxcluster::mode::ModeClass::Ft8)
            .allow_continent(dxcluster::prefix::Continent::Na);
        let mut worked = Box::new(dxcluster::worked::WorkedSet::<16>::new());
        worked.insert(291, 0, dxcluster::mode::ModeClass::Ft8);
        let mut now: i64 = 0;
        for (i, l) in lines(b).take(5_000).enumerate() {
            if let dxcluster::line::Line::Spot(s) = dxcluster::line::parse_line(l) {
                // march and sometimes jump the clock, including backwards
                now = now.wrapping_add((i as i64 % 7) * 60 - 30);
                let _ = black_box(store.add(s, now));
                let _ = black_box(filter.passes(&s));
                let _ = black_box(dxcluster::worked::needed(&s, worked.as_ref()));
            }
        }
        store.prune(now);
        assert!(store.len() <= 32);
        let mut seen = 0;
        while let Some(e) = store.get_newest(seen) {
            let _ = black_box(e.spot.freq_hz);
            seen += 1;
            if seen > 32 {
                break;
            }
        }
    });
}

// ----------------------------------------------------------- propagation ----

/// Build a propagation Point from two little-endian i32 words as 1e-6
/// degrees (the crate's own unit), clamped is not applied on purpose.
fn prop_point(words: &[u8]) -> propagation::Point {
    let mut w = [0u8; 8];
    let n = words.len().min(8);
    w[..n].copy_from_slice(&words[..n]);
    propagation::Point {
        lat_e6: i32::from_le_bytes([w[0], w[1], w[2], w[3]]),
        lon_e6: i32::from_le_bytes([w[4], w[5], w[6], w[7]]),
    }
}

#[test]
fn propagation_locator_reader() {
    let seeds: &[&[u8]] = &[
        b"FN41",
        b"FN42ap",
        b"AA00",
        b"RR99xx",
        b"JJ00AA00",
        b"fn41",
        b"",
        b"F",
        b"FN",
        b"FN4",
        b"FN411",
        b"ZZ99zz99",
        b"!!",
    ];
    fuzzkit::bytes("prop_grid", 400_000, seeds, 40, |b| {
        if let Some(p) = propagation::grid::to_point(b) {
            // in-range Maidenhead must map on the globe
            assert!(p.lat_e6.unsigned_abs() <= 90_500_000, "lat out of range");
            assert!(p.lon_e6.unsigned_abs() <= 180_500_000, "lon out of range");
        }
    });
}

#[test]
fn propagation_estimate_chain() {
    // Hammer the whole MUF/LUF/band chain with arbitrary points, space
    // weather and times. Every result must be finite integers.
    fuzzkit::bytes("prop_estimate", 300_000, &[], 64, |b| {
        let a = prop_point(b.get(0..8).unwrap_or(&[]));
        let bb = prop_point(b.get(8..16).unwrap_or(&[]));
        let sfi = u16::from_le_bytes([*b.get(16).unwrap_or(&0), *b.get(17).unwrap_or(&0)]);
        let kp = u16::from_le_bytes([*b.get(18).unwrap_or(&0), *b.get(19).unwrap_or(&0)]);
        let secs = u32::from_le_bytes([
            *b.get(20).unwrap_or(&0),
            *b.get(21).unwrap_or(&0),
            *b.get(22).unwrap_or(&0),
            *b.get(23).unwrap_or(&0),
        ]);
        let doy = u16::from_le_bytes([*b.get(24).unwrap_or(&0), *b.get(25).unwrap_or(&0)]);
        let s = propagation::Solar::new(sfi, kp);
        let est = propagation::estimate(a, bb, s, secs);
        let _ = black_box(est.muf_khz);
        let _ = black_box(propagation::estimate_long(a, bb, s, secs));
        for dial in [1_900u32, 14_074, 50_313, 0, u32::MAX] {
            let st = propagation::band_state(&est, dial);
            let _ = black_box(st.is_open());
        }
        let hours = propagation::band_hours(a, bb, s, doy);
        let _ = black_box(hours[0][0].name());
        let mask = propagation::band_open_mask(a, bb, s, doy);
        for m in mask {
            assert!(m <= 0x00FF_FFFF, "more than 24 hour bits set");
        }
    });
}

#[test]
fn propagation_numeric_parts() {
    // The lower building blocks with arbitrary numbers.
    fuzzkit::bytes("prop_parts", 300_000, &[], 48, |b| {
        let g = |i: usize| -> u32 {
            u32::from_le_bytes([
                *b.get(i).unwrap_or(&0),
                *b.get(i + 1).unwrap_or(&0),
                *b.get(i + 2).unwrap_or(&0),
                *b.get(i + 3).unwrap_or(&0),
            ])
        };
        let sfi = g(0) as u16;
        let kp = g(4) as u16;
        let cosz = g(8) as i32;
        let sec = g(12);
        let dist = g(16);
        let fof2 = g(20);
        let _ = black_box(propagation::iono::ssn_from_sfi_x10(sfi));
        let _ = black_box(propagation::iono::fof2_khz(sfi, cosz, kp));
        let _ = black_box(propagation::iono::luf_khz(sfi, cosz, sec, kp));
        let _ = black_box(propagation::path::hops(dist));
        let _ = black_box(propagation::path::path(dist, fof2));
        let _ = black_box(propagation::geo::long_path_km(dist));
        let (hx10, _) = propagation::solar::from_unix(sec);
        let _ = black_box(hx10);
    });
}

// --------------------------------------------------------------- battery ----

#[test]
fn battery_estimator_stream() {
    // A stream of (time, voltage, current, tx) readings from bytes: six
    // bytes a reading. Arbitrary, out-of-order and jumpy timestamps, wild
    // voltages and currents. The estimate must never panic or overflow.
    fuzzkit::bytes("battery_stream", 300_000, &[], 6_000, |b| {
        let mut est = Box::new(battery::Estimator::bp272());
        let mut now: u32 = 0;
        for c in b.chunks(6) {
            if c.len() < 6 {
                break;
            }
            // timestep 0..65535 ms, voltage around the plausible range but
            // sometimes far outside, current signed.
            let dt = u16::from_le_bytes([c[0], c[1]]) as u32;
            now = now.wrapping_add(dt);
            let mv = 4_000 + i32::from(i16::from_le_bytes([c[2], c[3]]));
            let ma = i32::from(i16::from_le_bytes([c[4], c[5]]));
            let tx = (c[0] & 1) == 1;
            let _ = black_box(est.push(now, mv, ma, tx));
            let _ = black_box(est.minutes(now));
        }
        let _ = black_box(est.soc());
        let _ = black_box(est.estimate());
        let _ = black_box(est.confidence());
        let _ = black_box(est.resting_mv());
        let _ = black_box(est.average_ma());
        let _ = black_box(est.r_mohm());
    });
}

#[test]
fn battery_external_and_soc() {
    fuzzkit::bytes("battery_external", 300_000, &[], 6_000, |b| {
        let cap = u16::from_le_bytes([*b.first().unwrap_or(&0), *b.get(1).unwrap_or(&0)]);
        let cutoff = u16::from_le_bytes([*b.get(2).unwrap_or(&0), *b.get(3).unwrap_or(&0)]);
        let mut est = Box::new(battery::Estimator::new(cap, cutoff));
        let mut now: u32 = 0;
        for c in b.chunks(6) {
            if c.len() < 6 {
                break;
            }
            now = now.wrapping_add(u16::from_le_bytes([c[0], c[1]]) as u32);
            let mv = i32::from(i16::from_le_bytes([c[2], c[3]])) * 2;
            let ma = i32::from(i16::from_le_bytes([c[4], c[5]]));
            let _ = black_box(est.push_external(now, mv, ma));
            let _ = black_box(est.minutes(now));
        }
        for mv in [0i32, 6_000, 7_400, 8_400, i32::MIN, i32::MAX] {
            let s = battery::soc_permille(mv);
            assert!((0..=1000).contains(&s), "soc out of 0..1000: {s}");
        }
    });
}
