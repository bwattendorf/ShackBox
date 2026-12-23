//! SmartBeaconing: the rate follows the speed and corners beacon at once.
use aprs::smartbeacon::{Params, SmartBeacon};

/// Beacon times over `secs` seconds of steady travel (one fix a second).
fn times(p: Params, speed: f32, secs: u32) -> Vec<u32> {
    let mut sb = SmartBeacon::new(p);
    (0..secs).filter(|&t| sb.update(t, speed, 90.0)).collect()
}

#[test]
fn faster_means_more_often_and_parked_means_rarely() {
    let p = Params::CAR;
    let gaps = |speed: f32| {
        let t = times(p, speed, 7200);
        t.windows(2).map(|w| w[1] - w[0]).collect::<Vec<_>>()
    };
    let (parked, slow, mid, fast) = (gaps(0.0), gaps(20.0), gaps(50.0), gaps(120.0));
    let first = |v: &Vec<u32>| v[0];
    assert!(
        first(&parked) > first(&slow) && first(&slow) > first(&mid) && first(&mid) > first(&fast)
    );
    // Beyond the fast speed it does not get any quicker, and parked it is
    // the slow rate.
    assert_eq!(first(&fast), p.fast_rate as u32);
    assert_eq!(first(&parked), p.slow_rate as u32);
    // The first fix always beacons.
    assert_eq!(times(p, 50.0, 10)[0], 0);
}

#[test]
fn a_corner_beacons_at_once_if_sharp_enough_and_not_too_soon() {
    let p = Params::CAR;
    let corner = |speed: f32, turn: f32, after: u32| {
        let mut sb = SmartBeacon::new(p);
        assert!(sb.update(0, speed, 90.0));
        // Straight on for `after` seconds without a beacon, then the turn.
        for t in 1..after {
            assert!(!sb.update(t, speed, 90.0), "unexpected beacon at {t}");
        }
        sb.update(after, speed, 90.0 + turn)
    };
    // A sharp turn on the road triggers; a gentle bend does not.
    assert!(corner(50.0, 90.0, 30));
    assert!(!corner(50.0, 10.0, 30));
    // Not within the minimum turn time of the last beacon.
    assert!(!corner(50.0, 90.0, p.min_turn_time as u32 - 5));
    // The same angle counts at speed but not when crawling: a 40 degree turn
    // is a corner at 80 km/h and wobble at 10 km/h.
    assert!(corner(80.0, 40.0, 30));
    assert!(!corner(10.0, 40.0, 30));
}

#[test]
fn the_turn_test_goes_the_short_way_round() {
    let p = Params::CAR;
    let (mut a, mut b) = (SmartBeacon::new(p), SmartBeacon::new(p));
    a.update(0, 60.0, 350.0);
    b.update(0, 60.0, 350.0);
    // 30 degrees through north is under the limit at 60 km/h (28 + 4.25 = 32),
    // 60 degrees through north is over it.
    assert!(!a.update(30, 60.0, 20.0));
    assert!(b.update(30, 60.0, 50.0));
}

#[test]
fn reset_beacons_at_the_next_fix() {
    let mut sb = SmartBeacon::new(Params::CAR);
    assert!(sb.update(0, 0.0, 0.0));
    assert!(!sb.update(5, 0.0, 0.0));
    sb.reset();
    assert!(sb.update(6, 0.0, 0.0));
}
