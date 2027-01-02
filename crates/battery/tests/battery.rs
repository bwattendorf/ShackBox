//! Synthetic-only tests for the battery time-left estimator. No real pack
//! log was available, so every reading here is generated from the same
//! generic Li-ion curve the crate documents (inverted to turn a state of
//! charge back into a pack voltage, with an ohmic sag added under load).
//! That makes the "should track within tolerance" tests meaningful: the
//! generator and the estimator share only the curve, not the arithmetic.

use battery::{Confidence, Estimator, Reject, Status, BP272_MIN_MAH, DEFAULT_CUTOFF_MV};

/// The documented curve, receiving mV -> per-mille state of charge, ascending.
const CURVE: &[(i32, i32)] = &[
    (6_600, 0),
    (6_900, 40),
    (7_080, 150),
    (7_160, 250),
    (7_270, 350),
    (7_320, 450),
    (7_380, 550),
    (7_480, 650),
    (7_610, 750),
    (7_740, 850),
    (7_900, 950),
    (8_200, 1_000),
];

/// Inverse of the curve: receiving pack mV for a per-mille state of charge.
fn mv_for_soc(soc: i32) -> i32 {
    let first = CURVE[0];
    if soc <= first.1 {
        return first.0;
    }
    for w in CURVE.windows(2) {
        let (v0, s0) = w[0];
        let (v1, s1) = w[1];
        if soc <= s1 {
            return v0 + (v1 - v0) * (soc - s0) / (s1 - s0);
        }
    }
    CURVE[CURVE.len() - 1].0
}

/// Measured terminal voltage for a state of charge: the curve's at
/// `RX_MA`, less the ohmic sag of `r_mohm` for what is drawn above it.
fn measured_mv(soc: i32, load_ma: i32, r_mohm: i32) -> i32 {
    mv_for_soc(soc) - (load_ma - RX_MA) * r_mohm / 1_000
}

const CAP: i32 = BP272_MIN_MAH as i32;
const R: i32 = 150;
/// What the radio draws receiving, where the curve was read.
const RX_MA: i32 = 300;

#[test]
fn steady_receive_tracks_true_runtime() {
    // Constant 300 mA receive from full. Check the estimate's implied
    // runtime against the truth (remaining charge / draw) at three depths.
    let load = 300;
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mut consumed = 0.0_f64; // mAh
    let mut checks = vec![800, 500, 200];
    let mut t: u32 = 0;
    // 1 Hz for up to the pack's life.
    for _ in 0..(6 * 3600) {
        let remaining = CAP as f64 - consumed;
        if remaining <= 0.0 {
            break;
        }
        let soc = (remaining / CAP as f64 * 1_000.0).round() as i32;
        let mv = measured_mv(soc, load, R);
        est.push(t, mv, load, false).unwrap();

        if let Some(&next) = checks.first() {
            if soc <= next && t >= 20_000 {
                checks.remove(0);
                let true_min = remaining / load as f64 * 60.0;
                // Accuracy is a property of the fresh estimate; the slewed
                // `minutes` is the display guard, tested separately.
                match est.estimate() {
                    Status::Ok(m) => {
                        let got = m as f64;
                        let err = (got - true_min).abs() / true_min;
                        assert!(
                            err < 0.15,
                            "at soc {soc}: got {got} min, true {true_min:.0} min, err {err:.2}"
                        );
                    }
                    s => panic!("at soc {soc}: refused {s:?}"),
                }
            }
        }
        consumed += load as f64 / 3_600.0;
        t += 1_000;
    }
    assert!(checks.is_empty(), "never reached depths {checks:?}");
}

#[test]
fn heavy_transmit_duty_stays_sane() {
    // 70% receive at 300 mA, 30% transmit at 2000 mA. The transmit bursts
    // must not wreck the estimate; the blended draw is what sets runtime.
    let rx = 300;
    let tx = 2_000;
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mut consumed = 0.0_f64;
    let mut t: u32 = 0;
    let mut last_min: Option<i32> = None;
    for step in 0..(3 * 3600) {
        let remaining = CAP as f64 - consumed;
        if remaining <= 0.0 {
            break;
        }
        let soc = (remaining / CAP as f64 * 1_000.0).round() as i32;
        // 3 s of transmit out of every 10 s.
        let keyed = (step % 10) >= 7;
        let load = if keyed { tx } else { rx };
        let mv = measured_mv(soc, load, R);
        est.push(t, mv, load, keyed).unwrap();
        consumed += load as f64 / 3_600.0;
        t += 1_000;

        // Drive the slew each second (as the firmware would).
        let shown = est.minutes(t);
        if t >= 60_000 {
            if let Status::Ok(m) = est.estimate() {
                // The blended draw is 0.7*300 + 0.3*2000 = 810 mA.
                let blended = 0.7 * rx as f64 + 0.3 * tx as f64;
                let true_min = remaining / blended * 60.0;
                if true_min >= 15.0 {
                    let err = (m as f64 - true_min).abs() / true_min;
                    assert!(
                        err < 0.25,
                        "got {m} min vs true {true_min:.0}, err {err:.2}"
                    );
                }
                assert!(matches!(shown, Status::Ok(_)));
                last_min = Some(m);
            }
        }
    }
    assert!(last_min.is_some(), "never produced an estimate");
}

#[test]
fn nearly_empty_reads_near_zero() {
    // Start just above the empty voltage; the estimate should be small and
    // fall to zero, never negative, never a panic.
    let load = 500;
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mut soc = 30; // ~3%
    let mut t: u32 = 0;
    let mut saw_small = false;
    for _ in 0..200 {
        let mv = measured_mv(soc, load, R);
        est.push(t, mv, load, false).unwrap();
        if t >= 20_000 {
            if let Status::Ok(m) = est.minutes(t) {
                assert!((0..=60).contains(&m), "nearly empty but {m} min");
                saw_small = true;
            }
        }
        if soc > 0 {
            soc -= 1;
        }
        t += 1_000;
    }
    assert!(saw_small);
    // After it has been sitting at the floor voltage, zero.
    assert!(matches!(est.minutes(t), Status::Ok(0)));
}

#[test]
fn noisy_sensor_is_called_unsettled() {
    // Large alternating voltage noise should be reported as unsettled, not
    // turned into a confident number.
    let load = 300;
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let base = mv_for_soc(600);
    let mut t: u32 = 0;
    let mut saw_unsettled = false;
    for step in 0..120 {
        let noise = if step % 2 == 0 { 400 } else { -400 };
        let mv = base - load * R / 1_000 + noise;
        est.push(t, mv.clamp(5_600, 8_900), load, false).unwrap();
        if t >= 20_000 && est.minutes(t) == Status::Unsettled {
            saw_unsettled = true;
        }
        t += 1_000;
    }
    assert!(saw_unsettled, "wild swings were not flagged");
}

#[test]
fn refuses_until_enough_data() {
    let load = 300;
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let base = mv_for_soc(700);
    let mv = base - load * R / 1_000;
    // Two readings, 2 s: too sparse.
    est.push(0, mv, load, false).unwrap();
    est.push(1_000, mv, load, false).unwrap();
    assert_eq!(est.minutes(1_000), Status::Sparse);
    // Fill to the span and count.
    let mut t = 2_000;
    while t <= 25_000 {
        est.push(t, mv, load, false).unwrap();
        t += 1_000;
    }
    assert!(matches!(est.minutes(t), Status::Ok(_)));
}

#[test]
fn rejects_implausible_voltage() {
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    assert_eq!(est.push(0, 3_000, 300, false), Err(Reject::Voltage));
    assert_eq!(est.push(0, 10_000, 300, false), Err(Reject::Voltage));
    assert_eq!(est.push(0, 5_499, 300, false), Err(Reject::Voltage));
    // A plausible one is kept.
    assert_eq!(est.push(0, 7_600, 300, false), Ok(()));
}

#[test]
fn charging_is_refused() {
    // Negative current (into the pack) is charging.
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mut t = 0;
    while t <= 25_000 {
        est.push(t, 7_800, -200, false).unwrap();
        t += 1_000;
    }
    assert_eq!(est.minutes(t), Status::Charging);

    // A sustained rising voltage under a small positive draw is charging
    // too: it should be flagged at some point during the rise.
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mut mv = 7_000;
    let mut t = 0;
    let mut saw_charging = false;
    while t <= 300_000 {
        est.push(t, mv, 100, false).unwrap();
        if mv < 8_300 {
            mv += 3; // ~3 mV/s, held up across trend windows
        }
        if t >= 80_000 && est.minutes(t) == Status::Charging {
            saw_charging = true;
        }
        t += 1_000;
    }
    assert!(
        saw_charging,
        "a sustained voltage rise was not flagged as charging"
    );
}

#[test]
fn tiny_draw_is_no_load() {
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mv = mv_for_soc(700);
    let mut t = 0;
    while t <= 25_000 {
        est.push(t, mv, 5, false).unwrap(); // 5 mA: below the floor
        t += 1_000;
    }
    assert_eq!(est.minutes(t), Status::NoLoad);
}

#[test]
fn shown_estimate_never_jumps() {
    // Warm up at 300 mA, then suddenly report 100 mA (which would roughly
    // triple the raw estimate). The shown value must crawl, not leap.
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let soc = 700;
    let mut t: u32 = 0;
    for _ in 0..40 {
        let mv = measured_mv(soc, 300, R);
        est.push(t, mv, 300, false).unwrap();
        est.minutes(t);
        t += 1_000;
    }
    let mut prev = match est.minutes(t) {
        Status::Ok(m) => m,
        s => panic!("no warm-up estimate: {s:?}"),
    };
    // Now the lighter draw.
    for _ in 0..60 {
        let mv = measured_mv(soc, 100, R);
        est.push(t, mv, 100, false).unwrap();
        t += 1_000;
        if let Status::Ok(m) = est.minutes(t) {
            // 1 s per step, at most 2 min/s plus a rounding unit.
            assert!((m - prev).abs() <= 3, "jumped {prev} -> {m} in one second");
            prev = m;
        }
    }
}

#[test]
fn internal_resistance_is_learned() {
    // Receive then transmit with a known drop: the learned resistance is in
    // range and close to the model's 150 mohm.
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let soc = 700;
    let mut t = 0;
    for _ in 0..20 {
        est.push(t, measured_mv(soc, 300, R), 300, false).unwrap();
        t += 1_000;
    }
    for _ in 0..20 {
        est.push(t, measured_mv(soc, 2_000, R), 2_000, true)
            .unwrap();
        t += 1_000;
    }
    let r = est.r_mohm();
    assert!((100..=200).contains(&r), "learned R {r} mohm out of band");
}

#[test]
fn reset_clears_history() {
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mv = mv_for_soc(700);
    let mut t = 0;
    while t <= 25_000 {
        est.push(t, mv, 300, false).unwrap();
        t += 1_000;
    }
    assert!(matches!(est.minutes(t), Status::Ok(_)));
    est.reset();
    assert_eq!(est.minutes(t), Status::Sparse);
    assert_eq!(est.resting_mv(), None);
}

#[test]
fn a_clock_gap_does_not_count_as_load() {
    // A long gap (radio off) between two bursts must not be added to the
    // load time, which would otherwise dilute the average draw.
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mv = mv_for_soc(600);
    let mut t = 0;
    for _ in 0..30 {
        est.push(t, mv, 400, false).unwrap();
        t += 1_000;
    }
    let before = est.average_ma().unwrap();
    // Jump an hour, then resume.
    t += 3_600_000;
    for _ in 0..30 {
        est.push(t, mv, 400, false).unwrap();
        t += 1_000;
    }
    let after = est.average_ma().unwrap();
    assert!(
        (before - 400).abs() < 30 && (after - 400).abs() < 30,
        "{before} {after}"
    );
}

#[test]
fn external_dc_is_reported_not_a_pack_time() {
    // On external DC (the 13.8 V jack) there is no pack runtime: the
    // estimator says so instead of mapping 13.8 V onto the pack curve.
    let mut est = Estimator::bp272();
    let mut t = 0;
    while t <= 25_000 {
        est.push_external(t, 13_800, 1_500).unwrap();
        t += 1_000;
    }
    assert!(est.on_external());
    assert_eq!(est.estimate(), Status::External);
    assert_eq!(est.minutes(t), Status::External);
    assert_eq!(est.confidence(), None);
    // For C: the External code is -6.
    assert_eq!(Status::External.to_code(), -6);
}

#[test]
fn external_voltage_range_is_its_own() {
    let mut est = Estimator::bp272();
    // Below USB-C and above the DC jack's range are rejected.
    assert_eq!(est.push_external(0, 3_000, 500), Err(Reject::Voltage));
    assert_eq!(est.push_external(0, 20_000, 500), Err(Reject::Voltage));
    // USB-C power (~5 V) and the DC jack (13.8 V) are accepted.
    assert_eq!(est.push_external(0, 5_000, 500), Ok(()));
    assert_eq!(est.push_external(1_000, 13_800, 1_500), Ok(()));
}

#[test]
fn battery_to_external_and_back() {
    // A good pack estimate, then external DC (External), then the pack
    // again: the pack estimate resumes from the smoothing it kept.
    let load = 300;
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mv = measured_mv(700, load, R);
    let mut t = 0;
    while t <= 25_000 {
        est.push(t, mv, load, false).unwrap();
        t += 1_000;
    }
    assert!(matches!(est.estimate(), Status::Ok(_)));

    // Plug in external DC: now External, whatever the pack smoothing holds.
    est.push_external(t, 13_800, 1_200).unwrap();
    t += 1_000;
    assert_eq!(est.estimate(), Status::External);
    assert_eq!(est.confidence(), None);

    // Unplug: the very next pack reading resumes a number.
    est.push(t, mv, load, false).unwrap();
    assert!(matches!(est.estimate(), Status::Ok(_)));
    assert!(!est.on_external());
}

#[test]
fn confidence_is_high_near_the_ends_with_ample_steady_data() {
    // ~90% on the curve (steep, reliable), 300 mA receive, 50 readings over
    // 49 s, voltage dead steady: nothing to dock, so High.
    let load = 300;
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mv = measured_mv(900, load, R);
    let mut t = 0;
    for _ in 0..50 {
        est.push(t, mv, load, false).unwrap();
        t += 1_000;
    }
    assert!(matches!(est.estimate(), Status::Ok(_)));
    assert_eq!(est.confidence(), Some(Confidence::High));
    assert_eq!(Confidence::High.to_code(), 2);
}

#[test]
fn confidence_drops_in_the_flat_middle() {
    // ~50% on the curve is the flat middle: volts map to charge poorly, so
    // even with ample steady data the number is only Medium.
    let load = 300;
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mv = measured_mv(500, load, R);
    let mut t = 0;
    for _ in 0..50 {
        est.push(t, mv, load, false).unwrap();
        t += 1_000;
    }
    assert!(matches!(est.estimate(), Status::Ok(_)));
    assert_eq!(est.confidence(), Some(Confidence::Medium));
}

#[test]
fn confidence_is_low_with_several_weaknesses() {
    // Thin data (6 readings over 25 s), the flat middle, and a heavy receive
    // load on a never-measured resistance: three strikes, so Low.
    let load = 500;
    let mut est = Estimator::new(BP272_MIN_MAH, DEFAULT_CUTOFF_MV);
    let mv = measured_mv(500, load, R);
    let mut t = 0;
    for _ in 0..6 {
        est.push(t, mv, load, false).unwrap();
        t += 5_000;
    }
    assert!(matches!(est.estimate(), Status::Ok(_)));
    assert_eq!(est.confidence(), Some(Confidence::Low));
}

#[test]
fn confidence_is_none_when_refused() {
    // Sparse.
    let mut est = Estimator::bp272();
    est.push(0, 7_600, 300, false).unwrap();
    est.push(1_000, 7_600, 300, false).unwrap();
    assert_eq!(est.estimate(), Status::Sparse);
    assert_eq!(est.confidence(), None);
    // Charging.
    let mut est = Estimator::bp272();
    let mut t = 0;
    while t <= 25_000 {
        est.push(t, 7_800, -200, false).unwrap();
        t += 1_000;
    }
    assert_eq!(est.estimate(), Status::Charging);
    assert_eq!(est.confidence(), None);
}
