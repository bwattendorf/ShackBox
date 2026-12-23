//! Route-vs-repeater tests. Every position is made up (no real stations or
//! places): a short leg on the equator, an L-shaped route, and one across
//! the date line.
#![allow(clippy::unwrap_used, clippy::expect_used)]

use route::{gpx, length_m, nearest_approach, waypoints, Collector, Hit, Point};

fn e7(deg: f64) -> i32 {
    (deg * 1e7).round() as i32
}

fn p(lat: f64, lon: f64) -> Point {
    Point::new(e7(lat), e7(lon))
}

/// Build a repeater CSV from (freq MHz, call, lat, lon) rows.
fn csv(rows: &[(f64, &str, f64, f64)]) -> String {
    let mut s = String::from("Frequency,Mode,Call,Lat,Lon\n");
    for (f, call, lat, lon) in rows {
        s.push_str(&format!("{f},FM,{call},{lat},{lon}\n"));
    }
    s
}

/// Feed a CSV through a collector over the given route.
fn collect(
    route: &[Point],
    max_m: u32,
    rows: &[(f64, &str, f64, f64)],
    out: &mut [Option<Hit>],
) -> Vec<(String, u32, u64)> {
    let text = csv(rows);
    let mut c = Collector::new(route, max_m, out).expect("route valid");
    for line in text.split('\n') {
        c.line(line.as_bytes());
    }
    c.hits()
        .map(|h| {
            let n = h
                .rpt
                .call
                .iter()
                .position(|b| *b == 0)
                .unwrap_or(h.rpt.call.len());
            (
                String::from_utf8_lossy(&h.rpt.call[..n]).into_owned(),
                h.dist_m,
                h.along_m,
            )
        })
        .collect()
}

// A one-degree leg on the equator is about this many metres.
const DEG_M: f64 = 111_195.0;

#[test]
fn distance_is_to_the_leg_not_only_a_waypoint() {
    // Leg A(0,0) -> B(0,0.2). The point sits off the middle of the leg, far
    // from either end, so the leg distance must be used, not the waypoints.
    let leg = [p(0.0, 0.0), p(0.0, 0.2)];
    let ap = nearest_approach(&leg, e7(0.02), e7(0.10)).unwrap();
    // cross-track ~ 0.02 deg of latitude
    let expect = 0.02 * DEG_M;
    assert!(
        (ap.dist_m as f64 - expect).abs() < 150.0,
        "dist {} m, expected ~{expect}",
        ap.dist_m
    );
    // nearest approach is the middle of the leg, ~0.10 deg along
    let expect_along = 0.10 * DEG_M;
    assert!(
        (ap.along_m as f64 - expect_along).abs() < 200.0,
        "along {} m",
        ap.along_m
    );
    // the distance to the nearest *waypoint* is far larger (~11 km)
    let to_wp = nearest_approach(&[p(0.0, 0.0)], e7(0.02), e7(0.10)).unwrap();
    assert!(to_wp.dist_m > 10_000, "to-waypoint {} m", to_wp.dist_m);
}

#[test]
fn just_inside_vs_just_outside_a_leg() {
    let leg = [p(0.0, 0.0), p(0.0, 0.2)];
    // P_in ~2.22 km off the leg, P_out ~5.56 km off it; both far from ends.
    let rows = [(146.94, "INNER", 0.02, 0.10), (145.67, "OUTER", 0.05, 0.10)];
    let mut buf = [None; 8];
    let kept = collect(&leg, 3000, &rows, &mut buf);
    let names: Vec<&str> = kept.iter().map(|(c, _, _)| c.as_str()).collect();
    assert_eq!(
        names,
        ["INNER"],
        "only the inner repeater is within 3 km of the leg"
    );
}

#[test]
fn travel_order_even_when_fed_out_of_order() {
    let leg = [p(0.0, 0.0), p(0.0, 0.3)];
    // Fed far-to-near; expect near-to-far along the leg.
    let rows = [
        (146.0, "LAST", 0.01, 0.25),
        (146.1, "FIRST", 0.01, 0.05),
        (146.2, "MID", 0.01, 0.15),
    ];
    let mut buf = [None; 8];
    let kept = collect(&leg, 0, &rows, &mut buf);
    let names: Vec<&str> = kept.iter().map(|(c, _, _)| c.as_str()).collect();
    assert_eq!(names, ["FIRST", "MID", "LAST"]);
    // along positions strictly increasing
    for w in kept.windows(2) {
        assert!(w[0].2 < w[1].2, "along not increasing: {kept:?}");
    }
}

#[test]
fn a_repeater_near_two_legs_is_listed_once() {
    // L route: A(0,0) -> B(0,0.2) -> C(0.2,0.2). The repeater sits by the
    // corner, close to the end of leg 1 and the start of leg 2.
    let l = [p(0.0, 0.0), p(0.0, 0.2), p(0.2, 0.2)];
    let rows = [(146.94, "CORNER", 0.03, 0.21)];
    let mut buf = [None; 8];
    let kept = collect(&l, 0, &rows, &mut buf);
    assert_eq!(kept.len(), 1, "listed once, got {kept:?}");
    assert_eq!(kept[0].0, "CORNER");
    // its nearest approach is to leg 2 (~0.01 deg off), about 1.1 km
    assert!(kept[0].1 < 2000, "dist {} m", kept[0].1);
}

#[test]
fn duplicate_rows_fold_to_the_nearer() {
    let leg = [p(0.0, 0.0), p(0.0, 0.2)];
    // Same station (freq+call+mode) twice, the second nearer the leg.
    let rows = [(146.94, "DUP", 0.05, 0.10), (146.94, "DUP", 0.02, 0.10)];
    let mut buf = [None; 8];
    let kept = collect(&leg, 0, &rows, &mut buf);
    assert_eq!(kept.len(), 1, "duplicate folded, got {kept:?}");
    let expect = 0.02 * DEG_M;
    assert!(
        (kept[0].1 as f64 - expect).abs() < 150.0,
        "kept the nearer copy, dist {} m",
        kept[0].1
    );
}

#[test]
fn across_the_date_line() {
    // Equator leg straddling the antimeridian the short way (0.2 deg).
    let leg = [p(0.0, 179.9), p(0.0, -179.9)];
    let len = length_m(&leg) as f64;
    assert!(
        (len - 0.2 * DEG_M).abs() < 500.0,
        "date-line leg length {len} m"
    );
    // A point just north of the leg, past 180.
    let ap = nearest_approach(&leg, e7(0.02), e7(-179.95)).unwrap();
    assert!(
        ap.dist_m < 4000,
        "cross-date-line distance {} m (naive lon maths would be huge)",
        ap.dist_m
    );
    assert!(
        ap.along_m > 0 && ap.along_m < len as u64,
        "along {} within {len}",
        ap.along_m
    );
}

#[test]
fn over_the_pole() {
    // A leg up to near the North Pole; a point on the other meridian is
    // reached across the pole, a short cross-track, not half the globe.
    let leg = [p(89.0, 0.0), p(89.0, 180.0)];
    let ap = nearest_approach(&leg, e7(89.5), e7(90.0)).unwrap();
    assert!(ap.dist_m < 120_000, "near-pole distance {} m", ap.dist_m);
}

#[test]
fn empty_route_and_empty_directory() {
    let mut buf = [None; 8];
    // Empty route: no collector, no approach.
    assert!(Collector::new(&[], 0, &mut buf).is_none());
    assert!(nearest_approach(&[], 0, 0).is_none());
    // Valid route, no repeaters fed: nothing kept.
    let leg = [p(0.0, 0.0), p(0.0, 0.2)];
    let kept = collect(&leg, 0, &[], &mut buf);
    assert!(kept.is_empty());
}

#[test]
fn a_point_off_the_globe_is_refused() {
    let leg = [p(0.0, 0.0), p(0.0, 0.2)];
    assert!(nearest_approach(&leg, e7(95.0), 0).is_none());
    // a route with a bad point gives no collector
    let bad = [p(0.0, 0.0), Point::new(1_000_000_000, 0)];
    let mut buf = [None; 4];
    assert!(Collector::new(&bad, 0, &mut buf).is_none());
}

#[test]
fn full_buffer_keeps_the_earliest_in_travel_order() {
    let leg = [p(0.0, 0.0), p(0.0, 0.5)];
    let rows = [
        (146.0, "A", 0.01, 0.05),
        (146.1, "B", 0.01, 0.15),
        (146.2, "C", 0.01, 0.25),
        (146.3, "D", 0.01, 0.35),
    ];
    let mut buf = [None; 2]; // room for 2
    let kept = collect(&leg, 0, &rows, &mut buf);
    let names: Vec<&str> = kept.iter().map(|(c, _, _)| c.as_str()).collect();
    assert_eq!(names, ["A", "B"], "the two earliest in travel order");
}

// ---- GPX and waypoint readers ----

#[test]
fn gpx_track_points_in_order() {
    let g = br#"<?xml version="1.0"?>
<gpx><trk><trkseg>
<trkpt lat="0.0" lon="0.0"><ele>1</ele></trkpt>
<trkpt lat="0.0" lon="0.1"></trkpt>
<trkpt lat='0.0' lon='0.2'/>
</trkseg></trk></gpx>"#;
    let mut pts = [Point::new(0, 0); 16];
    let (n, skip) = gpx::parse(g, &mut pts);
    assert_eq!((n, skip), (3, 0));
    assert_eq!(pts[0], p(0.0, 0.0));
    assert_eq!(pts[2], p(0.0, 0.2));
}

#[test]
fn gpx_bad_row_skipped() {
    let g = br#"<gpx>
<trkpt lat="0.0" lon="0.0"/>
<trkpt lat="0.0"/>
<trkpt lat="abc" lon="0.1"/>
<wpt lat="0.0" lon="0.3"/>
</gpx>"#;
    let mut pts = [Point::new(0, 0); 16];
    let (n, skip) = gpx::parse(g, &mut pts);
    assert_eq!(n, 2, "two good points");
    assert_eq!(skip, 2, "one missing lon, one bad number");
    assert_eq!(pts[0], p(0.0, 0.0));
    assert_eq!(pts[1], p(0.0, 0.3));
}

#[test]
fn gpx_namespaced_and_rtept() {
    let g = br#"<gpx:rte><gpx:rtept lon="0.2" lat="0.1"/></gpx:rte>"#;
    let mut pts = [Point::new(0, 0); 4];
    let (n, _) = gpx::parse(g, &mut pts);
    assert_eq!(n, 1);
    assert_eq!(pts[0], p(0.1, 0.2));
}

#[test]
fn waypoint_list() {
    let t = b"# a route\n0.0,0.0\n 0.0 , 0.1 \nnot a point\n0.0,0.2\n";
    let mut pts = [Point::new(0, 0); 16];
    let (n, skip) = waypoints(t, &mut pts);
    assert_eq!((n, skip), (3, 1));
    assert_eq!(pts[1], p(0.0, 0.1));
}

#[test]
fn gpx_feeds_the_collector() {
    let g = br#"<gpx><trkpt lat="0.0" lon="0.0"/><trkpt lat="0.0" lon="0.2"/></gpx>"#;
    let mut pts = [Point::new(0, 0); 16];
    let (n, _) = gpx::parse(g, &mut pts);
    let kept = collect(
        &pts[..n],
        3000,
        &[(146.94, "ONE", 0.02, 0.10)],
        &mut [None; 4],
    );
    assert_eq!(kept.len(), 1);
    assert_eq!(kept[0].0, "ONE");
}

// ---- fuzz: the readers never panic or loop ----

fn xorshift(s: &mut u64) -> u64 {
    let mut x = *s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *s = x;
    x
}

#[test]
fn fuzz_readers_no_panic_no_hang() {
    let seeds: [&[u8]; 3] = [
        br#"<gpx><trkpt lat="42.36" lon="-71.06"/><trkpt lat="42.40" lon="-71.10"/></gpx>"#,
        b"# r\n42.36,-71.06\n42.40,-71.10\n",
        b"Frequency,Mode,Call,Lat,Lon\n146.94,FM,N0CALL,42.36,-71.06\n",
    ];
    let mut s: u64 = 0x1234_5678_9abc_def1;
    let route = [p(42.36, -71.06), p(42.40, -71.10), p(42.44, -71.00)];
    for _ in 0..40_000 {
        let base = seeds[(xorshift(&mut s) as usize) % seeds.len()];
        let mut b = base.to_vec();
        // Apply a handful of random mutations.
        let muts = (xorshift(&mut s) % 20) as usize;
        for _ in 0..muts {
            if b.is_empty() {
                b.push((xorshift(&mut s) & 0xff) as u8);
                continue;
            }
            match xorshift(&mut s) % 4 {
                0 => {
                    let i = (xorshift(&mut s) as usize) % b.len();
                    b[i] = (xorshift(&mut s) & 0xff) as u8;
                }
                1 => {
                    let i = (xorshift(&mut s) as usize) % b.len();
                    b.remove(i);
                }
                2 => {
                    let i = (xorshift(&mut s) as usize) % (b.len() + 1);
                    b.insert(i, (xorshift(&mut s) & 0xff) as u8);
                }
                _ => {
                    let i = (xorshift(&mut s) as usize) % b.len();
                    b[i] = b"<>=\"'/,.\n "
                        .get((xorshift(&mut s) as usize) % 10)
                        .copied()
                        .unwrap_or(b' ');
                }
            }
        }
        // GPX reader
        let mut pts = [Point::new(0, 0); 64];
        let (n, _) = gpx::parse(&b, &mut pts);
        assert!(n <= pts.len());
        // waypoint reader
        let mut wpts = [Point::new(0, 0); 64];
        let (wn, _) = waypoints(&b, &mut wpts);
        assert!(wn <= wpts.len());
        // CSV collector
        let mut buf = [None; 16];
        if let Some(mut c) = Collector::new(&route, 50_000, &mut buf) {
            for line in b.split(|x| *x == b'\n') {
                c.line(line);
            }
            assert!(c.count() <= buf.len());
        }
    }
}
