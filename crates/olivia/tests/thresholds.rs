//! Sync threshold and squelch: the defaults are the old constants, the
//! limits are checked, and the settings move what prints the way they say.
//! Numbers from a run when this was written (O8_500, seed 7, CER of the
//! 90-character text): at -13 dB sync 5.0/squelch 3.0 printed 29 blocks
//! (CER 0.06), the defaults 24 (0.21), sync 15.0 none; at -12 dB a squelch
//! of 9.0 printed 26 blocks against 30. 60 s of noise in 4/250 printed 10
//! blocks at sync 5.0 and none at the default.
mod common;
use common::*;
use olivia::rx::{
    acquire, threshold, thresholds_ok, track, Receiver, DEFAULT_SQUELCH_TENTHS, DEFAULT_SYNC_TENTHS,
};
use olivia::Mode;

#[test]
fn the_defaults_are_the_old_thresholds_and_the_limits_hold() {
    for bits in 1..=6 {
        assert_eq!(threshold(bits, DEFAULT_SYNC_TENTHS), acquire(bits));
        assert_eq!(threshold(bits, DEFAULT_SQUELCH_TENTHS), track(bits));
    }
    // The figures the receiver's documentation gives.
    assert!((acquire(1) - 0.723).abs() < 0.001 && (track(3) - 0.464).abs() < 0.001);
    let mut r = Box::new(Receiver::new());
    assert_eq!(r.thresholds(), (90, 54));
    for (sy, sq) in [(49, 30), (151, 54), (90, 29), (90, 91), (0, 0)] {
        assert!(!thresholds_ok(sy, sq));
        assert!(!r.set_thresholds(sy, sq), "{sy}/{sq}");
        assert_eq!(r.thresholds(), (90, 54));
    }
    assert!(r.set_thresholds(150, 150) && r.set_thresholds(50, 30));
    // Kept through a new mode.
    assert!(r.configure(Mode::O16_500, 1500));
    assert_eq!(r.thresholds(), (50, 30));
}

fn run(snr: f64, sync: u16, squelch: u16) -> (u32, f64) {
    let mode = Mode::O8_500;
    let sig = to_12k(&tx(mode, TEXT, 48_000, 1500, 8000), 48_000.0, 0.0);
    let ps = power(&sig);
    let mut a = framed(&sig, mode);
    add_noise(&mut a, ps, snr, 7);
    let mut rx = receiver(mode, 1500);
    assert!(rx.set_thresholds(sync, squelch));
    let got = decode(&mut rx, &to_i16(&a));
    (rx.stats().blocks, cer(TEXT, &got))
}

#[test]
fn a_lower_sync_threshold_prints_weaker_signals_and_a_higher_one_less() {
    let (lo_b, lo_c) = run(-13.0, 50, 30);
    let (def_b, def_c) = run(-13.0, DEFAULT_SYNC_TENTHS, DEFAULT_SQUELCH_TENTHS);
    let (hi_b, _) = run(-13.0, 150, 54);
    eprintln!("-13 dB: sync 5.0 {lo_b} blocks CER {lo_c:.3}; default {def_b} CER {def_c:.3}; sync 15.0 {hi_b}");
    assert!(lo_b > def_b && def_b > hi_b, "{lo_b} {def_b} {hi_b}");
    assert!(lo_c < def_c, "{lo_c} {def_c}");
    // A clean enough signal reads the same whatever the setting.
    assert_eq!(run(-8.0, 150, 150).1, 0.0);
}

#[test]
fn a_higher_squelch_drops_weak_blocks_once_locked() {
    let (def_b, _) = run(-12.0, 90, 54);
    let (sq_b, _) = run(-12.0, 90, 90);
    assert!(sq_b < def_b, "{sq_b} vs {def_b}");
}

#[test]
fn the_lowest_sync_threshold_lets_noise_through_and_the_default_does_not() {
    let blocks = |sync: u16| {
        let mut rx = receiver(Mode::O4_250, 1500);
        assert!(rx.set_thresholds(sync, 30));
        let mut n = Noise::new(1001);
        let mut buf = vec![0i16; 12_000];
        for _ in 0..60 {
            for v in buf.iter_mut() {
                *v = (3000.0 * n.g()).round() as i16;
            }
            rx.push(&buf);
            let mut b = [0u8; 64];
            rx.read(&mut b);
        }
        rx.stats().blocks
    };
    assert!(blocks(50) > 0);
    assert_eq!(blocks(DEFAULT_SYNC_TENTHS), 0);
}
