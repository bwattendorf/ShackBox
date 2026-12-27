use eq::*;

const ZERO: [i16; 5] = [0; 5];

fn db(c: &Curve, f: f64) -> f64 {
    c.response_db(f)
}

#[test]
fn k9eid_cuts_lows_and_lifts_presence_at_every_rate() {
    for rate in RATES {
        let c = design(Preset::K9eid, rate, &ZERO).unwrap();
        assert!(db(&c, 100.0) < -15.0, "{rate}: 100 Hz {}", db(&c, 100.0));
        assert!(
            (-4.0..=-2.0).contains(&db(&c, 300.0)),
            "{rate}: 300 Hz {}",
            db(&c, 300.0)
        );
        assert!(
            (-1.0..=2.5).contains(&db(&c, 1000.0)),
            "{rate}: 1 kHz {}",
            db(&c, 1000.0)
        );
        assert!(
            (2.5..=5.0).contains(&db(&c, 1500.0)),
            "{rate}: 1.5 kHz {}",
            db(&c, 1500.0)
        );
        assert!(
            (5.0..=7.0).contains(&db(&c, 2000.0)),
            "{rate}: 2 kHz {}",
            db(&c, 2000.0)
        );
        assert!(
            (2.0..=5.0).contains(&db(&c, 2500.0)),
            "{rate}: 2.5 kHz {}",
            db(&c, 2500.0)
        );
        // presence well above the low mids
        assert!(db(&c, 2000.0) - db(&c, 500.0) > 5.0);
    }
}

#[test]
fn ragchew_is_fuller_in_the_lows() {
    for rate in RATES {
        let c = design(Preset::Ragchew, rate, &ZERO).unwrap();
        assert!(
            (2.0..=4.0).contains(&db(&c, 200.0)),
            "{rate}: 200 Hz {}",
            db(&c, 200.0)
        );
        assert!(
            (-0.5..=0.5).contains(&db(&c, 1000.0)),
            "{rate}: 1 kHz {}",
            db(&c, 1000.0)
        );
        assert!(db(&c, 200.0) - db(&c, 1000.0) >= 2.0);
        assert!(db(&c, 40.0) < 0.0, "rumble is not lifted");
        // and no presence lift: nowhere in the voice range above +0.5 dB past 600 Hz
        for f in (600..2800).step_by(50) {
            assert!(db(&c, f64::from(f)) < 0.5, "{rate}: {f} Hz");
        }
    }
}

#[test]
fn flat_is_flat() {
    for rate in RATES {
        let c = design(Preset::Flat, rate, &ZERO).unwrap();
        assert_eq!(c.n, 0);
        for f in (20..rate / 2).step_by(97) {
            assert_eq!(db(&c, f64::from(f)), 0.0);
        }
        let mut fl = Filter::new(c);
        for x in [i16::MIN, -1, 0, 1, 1234, i16::MAX] {
            assert_eq!(fl.sample(x), x);
        }
    }
}

#[test]
fn user_bands_land_where_asked() {
    for rate in RATES {
        let base = design(Preset::User, rate, &ZERO).unwrap();
        // all zero: close to flat through the voice range
        for f in (300..=2400).step_by(100) {
            let d = db(&base, f64::from(f));
            assert!((-1.5..=0.2).contains(&d), "{rate}: {f} Hz {d}");
        }
        for (i, f) in USER_BANDS.iter().enumerate() {
            for g in [-120i16, -60, 60, 120] {
                let mut gains = ZERO;
                gains[i] = g;
                let c = design(Preset::User, rate, &gains).unwrap();
                let lift = db(&c, f64::from(*f)) - db(&base, f64::from(*f));
                let want = f64::from(g) / 10.0;
                // the curve may be lowered as a whole to keep the 3 kHz rule
                let tilt = db(&c, 300.0) - db(&base, 300.0);
                let tol = if *f >= 2000 { 0.6 + tilt.abs() } else { 0.3 };
                assert!(
                    (lift - want).abs() <= tol,
                    "{rate} band {f} gain {want}: {lift}"
                );
            }
        }
    }
}

#[test]
fn user_gains_out_of_range_are_refused() {
    for bad in [USER_MIN_DB10 - 1, USER_MAX_DB10 + 1, i16::MIN, i16::MAX] {
        for i in 0..5 {
            let mut g = ZERO;
            g[i] = bad;
            assert_eq!(
                design(Preset::User, 12_000, &g),
                Err(EqError::GainOutOfRange)
            );
        }
    }
    assert!(design(Preset::User, 12_000, &[USER_MIN_DB10; 5]).is_ok());
    assert!(design(Preset::User, 12_000, &[USER_MAX_DB10; 5]).is_ok());
}

#[test]
fn bad_rates_are_refused() {
    for rate in [0, 9_600, 16_000, 44_100, 96_000] {
        assert_eq!(design(Preset::K9eid, rate, &ZERO), Err(EqError::BadRate));
    }
}

fn every_curve() -> Vec<Curve> {
    let mut v = Vec::new();
    for rate in RATES {
        for p in [Preset::Flat, Preset::K9eid, Preset::Ragchew] {
            v.push(design(p, rate, &ZERO).unwrap());
        }
        // every user curve with each band at -12, 0, +12 dB, plus some between
        let steps = [USER_MIN_DB10, 0, USER_MAX_DB10];
        for k in 0..3usize.pow(5) {
            let mut g = ZERO;
            let mut r = k;
            for x in g.iter_mut() {
                *x = steps[r % 3];
                r /= 3;
            }
            v.push(design(Preset::User, rate, &g).unwrap());
        }
        for k in 0..200i32 {
            let g = core::array::from_fn(|i| ((k * 37 + i as i32 * 53) % 241 - 120) as i16);
            v.push(design(Preset::User, rate, &g).unwrap());
        }
    }
    v
}

#[test]
fn no_curve_adds_gain_above_3_khz() {
    for c in every_curve() {
        // 1 Hz grid, finer than the design's own check
        let mut f = 3000.0;
        while f < f64::from(c.rate) / 2.0 {
            let d = c.response_db(f);
            assert!(
                d <= 0.0,
                "rate {} {} sections: {d} dB at {f} Hz",
                c.rate,
                c.n
            );
            f += 1.0;
        }
    }
}

fn every_mic_curve() -> Vec<Curve> {
    let mut v = Vec::new();
    for rate in RATES {
        for p in [Preset::Flat, Preset::K9eid, Preset::Ragchew] {
            v.push(design_mic(p, rate, &ZERO).unwrap());
        }
        let steps = [USER_MIN_DB10, 0, USER_MAX_DB10];
        for k in 0..3usize.pow(5) {
            let mut g = ZERO;
            let mut r = k;
            for x in g.iter_mut() {
                *x = steps[r % 3];
                r /= 3;
            }
            v.push(design_mic(Preset::User, rate, &g).unwrap());
        }
        for k in 0..200i32 {
            let g = core::array::from_fn(|i| ((k * 37 + i as i32 * 53) % 241 - 120) as i16);
            v.push(design_mic(Preset::User, rate, &g).unwrap());
        }
    }
    v
}

#[test]
fn a_mic_curve_never_raises_the_level_at_any_frequency() {
    // The microphone rule: the loudest point is at most what went in, so
    // no frequency from 20 Hz to Nyquist is above 0 dB. A 1 Hz grid,
    // finer than the design's own check. (The presets lift a band, so
    // this fails for the plain `design`; `design_mic` lowers the whole
    // curve until it holds.)
    for c in every_mic_curve() {
        let mut f = f64::from(MIC_CAP_FROM_HZ);
        while f < f64::from(c.rate) / 2.0 {
            let d = c.response_db(f);
            assert!(
                d <= 0.0,
                "rate {} {} sections: {d} dB at {f} Hz",
                c.rate,
                c.n
            );
            f += 1.0;
        }
    }
}

#[test]
fn the_plain_presets_do_rise_above_0db_so_the_mic_rule_is_real() {
    // Guards that design_mic is doing something: the un-capped presets
    // really do lift a band above 0 dB, and design_mic takes it out.
    let up = design(Preset::K9eid, 12_000, &ZERO).unwrap();
    assert!(up.response_db(2000.0) > 0.5, "the plain preset does lift");
    let mic = design_mic(Preset::K9eid, 12_000, &ZERO).unwrap();
    assert!(mic.response_db(2000.0) <= 0.0, "the mic curve does not");
    // the shape is kept: presence still well above the cut lows
    assert!(mic.response_db(2000.0) - mic.response_db(150.0) > 5.0);
}

#[test]
fn every_curve_is_stable_in_fixed_point() {
    for c in every_curve() {
        assert!(c.is_stable());
        for q in c.sections() {
            // poles inside the unit circle with a margin: |a2| = r^2 < 1
            assert!(i64::from(q.a2).abs() < 1i64 << COEF_BITS);
        }
        // the impulse response dies away
        let mut fl = Filter::new(c);
        let mut tail = 0i64;
        for i in 0..c.rate * 2 {
            let y = fl.sample(if i == 0 { 20_000 } else { 0 });
            if i > c.rate {
                tail += i64::from(y).abs();
            }
        }
        assert_eq!(tail, 0, "rate {}: still ringing after a second", c.rate);
    }
}

#[test]
fn quantised_stability_check_rejects_poles_on_or_outside_the_circle() {
    let one = 1 << COEF_BITS;
    let ok = Biquad {
        b0: one,
        b1: 0,
        b2: 0,
        a1: -one,
        a2: one / 2,
    };
    assert!(ok.is_stable());
    assert!(!Biquad { a2: one, ..ok }.is_stable());
    assert!(!Biquad { a2: -one, ..ok }.is_stable());
    assert!(!Biquad {
        a1: -(one + one / 2),
        ..ok
    }
    .is_stable());
}

fn tone_gain_db(c: Curve, f: f64, amp: f64) -> f64 {
    let mut fl = Filter::new(c);
    let rate = f64::from(c.rate);
    let n = c.rate as usize; // one second
    let (mut si, mut so) = (0.0, 0.0);
    for i in 0..n {
        let x = (amp * (2.0 * std::f64::consts::PI * f * i as f64 / rate).sin()).round() as i16;
        let y = fl.sample(x);
        if i > n / 2 {
            si += f64::from(x) * f64::from(x);
            so += f64::from(y) * f64::from(y);
        }
    }
    10.0 * (so / si).log10()
}

#[test]
fn the_fixed_point_filter_matches_the_curve() {
    for rate in RATES {
        for p in [Preset::K9eid, Preset::Ragchew] {
            let c = design(p, rate, &ZERO).unwrap();
            for f in [200.0, 500.0, 1000.0, 2000.0, 2700.0, 3500.0] {
                if f >= f64::from(rate) / 2.0 {
                    continue;
                }
                let want = c.response_db(f);
                let got = tone_gain_db(c, f, 4000.0);
                let tol = if want < -30.0 { 2.0 } else { 0.2 };
                assert!(
                    (got - want).abs() < tol,
                    "{rate} {:?} {f} Hz: {got} vs {want}",
                    p
                );
            }
        }
    }
}

#[test]
fn silence_stays_silent_and_loud_input_saturates_cleanly() {
    for rate in RATES {
        let c = design(Preset::K9eid, rate, &ZERO).unwrap();
        let mut fl = Filter::new(c);
        assert!((0..rate).all(|_| fl.sample(0) == 0));
        // a full-scale 2 kHz tone (+6 dB curve) clips at the rails, no wrap
        let mut fl = Filter::new(c);
        let mut max = 0i16;
        let mut min = 0i16;
        for i in 0..rate {
            let x = (32767.0
                * (2.0 * std::f64::consts::PI * 2000.0 * f64::from(i) / f64::from(rate)).sin())
                as i16;
            let y = fl.sample(x);
            max = max.max(y);
            min = min.min(y);
        }
        assert_eq!((max, min), (i16::MAX, i16::MIN));
        let mut buf = [0i16; 64];
        fl.reset();
        fl.run(&mut buf);
        assert!(buf.iter().all(|s| *s == 0));
    }
}

#[test]
fn names() {
    assert_eq!(Preset::K9eid.name(), "K9EID");
    for p in PRESETS {
        assert!(!p.name().to_ascii_lowercase().contains("heil"));
        assert_eq!(Preset::from_code(p as u8), Some(p));
    }
    assert_eq!(Preset::from_code(4), None);
}
