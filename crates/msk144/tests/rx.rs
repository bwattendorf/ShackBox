//! The receiver on made-up pings. Real recordings: `real_audio.rs`.

mod common;
use common::*;

const SLOT: usize = 15 * 12_000;
const CQ: &str = "CQ K1ABC FN42";

#[test]
fn clean_pings_decode_at_any_phase_and_offset() {
    for (i, off) in [-90.0, -47.0, -3.0, 0.0, 26.0, 88.0]
        .into_iter()
        .enumerate()
    {
        let p = ping(&frame(CQ), 1 + i, 1500.0 + off, i as f64);
        let x = slot(SLOT, 0.0, 0, &[(50_000 + 777 * i, p, 9000.0)]);
        let d = decode(&x);
        assert_eq!(d.len(), 1, "offset {off}");
        assert_eq!(d[0].text(), CQ);
        assert!(
            (d[0].freq_off_hz as f64 - off).abs() < 4.0,
            "{off}: {}",
            d[0].freq_off_hz
        );
        let at = d[0].start_sample as i64 - (50_000 + 777 * i as i64);
        assert!(
            at.rem_euclid(864).min((-at).rem_euclid(864)) <= 2,
            "{off}: {at}"
        );
    }
}

#[test]
fn every_kind_of_message_we_can_show_comes_back_whole() {
    for t in [
        "K1ABC W9XYZ EN37",
        "W9XYZ K1ABC R-07",
        "K1ABC W9XYZ RRR",
        "CQ K1ABC/R FN42",
        "TNX BOB 73 GL",
    ] {
        let x = slot(
            SLOT,
            300.0,
            5,
            &[(70_000, ping(&frame(t), 3, 1500.0, 0.4), amp(300.0, 14.0))],
        );
        assert_eq!(texts(&x), [t]);
    }
}

#[test]
fn a_ping_after_digital_silence_is_found() {
    // A recording's (or a late joined slot's) zeros must not set the noise
    // floor: with them in it the whole slot looked like one ping.
    let p = ping(&frame(CQ), 2, 1490.0, 1.0);
    let mut x = slot(SLOT, 300.0, 11, &[(105_000, p, amp(300.0, 12.0))]);
    x[..4000].fill(0);
    x[SLOT - 4000..].fill(0);
    assert_eq!(texts(&x), [CQ]);
}

#[test]
fn two_pings_in_digital_silence_are_both_found() {
    let other = "K1ABC W9XYZ -11";
    let pings = [
        (4_000, ping(&frame(CQ), 3, 1500.0, 0.0), 10_000.0),
        (30_000, ping(&frame(other), 3, 1460.0, 0.0), 10_000.0),
    ];
    let mut t = texts(&slot(60_000, 0.0, 0, &pings));
    t.sort();
    assert_eq!(t, [CQ, other]);
}

#[test]
fn a_strong_ping_does_not_hide_a_weaker_one() {
    let other = "K1ABC W9XYZ -11";
    let x = slot(
        SLOT,
        300.0,
        3,
        &[
            (20_000, ping(&frame(CQ), 3, 1500.0, 0.0), amp(300.0, 30.0)),
            (
                120_000,
                ping(&frame(other), 3, 1470.0, 2.0),
                amp(300.0, 12.0),
            ),
        ],
    );
    let mut t = texts(&x);
    t.sort();
    assert_eq!(t, [CQ, other]);
}

#[test]
fn a_damaged_message_is_dropped_not_shown() {
    // One wrong bit anywhere in the message or the CRC (the sync words and
    // the parity bits do not count).
    for bit in (8..56).chain(64..106).step_by(5) {
        let mut f = frame(CQ);
        f[bit] ^= 1;
        let x = slot(SLOT, 0.0, 0, &[(60_000, ping(&f, 3, 1500.0, 0.0), 9000.0)]);
        assert!(decode(&x).is_empty(), "bit {bit}");
    }
}

#[test]
fn silence_a_carrier_and_short_input_decode_nothing() {
    assert!(decode(&[]).is_empty());
    assert!(decode(&[100; 500]).is_empty());
    assert!(decode(&vec![0; SLOT]).is_empty());
    let tone: Vec<f64> = (0..60_000)
        .map(|k| (2.0 * std::f64::consts::PI * 1000.0 * k as f64 / 12_000.0).sin())
        .collect();
    assert!(decode(&slot(SLOT, 100.0, 2, &[(30_000, tone, 5000.0)])).is_empty());
}

/// Fraction of 15 s slots with an `n`-frame ping at `snr_db` decoded right.
fn rate(n: usize, snr_db: f64, trials: u64) -> f64 {
    let ok = (0..trials)
        .filter(|&s| {
            let p = ping(
                &frame(CQ),
                n,
                1500.0 + (s % 9) as f64 * 11.0 - 44.0,
                s as f64,
            );
            let at = 40_000 + s as usize * 311;
            texts(&slot(
                SLOT,
                300.0,
                s * 7 + n as u64,
                &[(at, p, amp(300.0, snr_db))],
            )) == [CQ]
        })
        .count();
    ok as f64 / trials as f64
}

#[test]
fn strong_pings_decode_nearly_always() {
    assert!(rate(1, 12.0, 20) >= 0.9);
    assert!(rate(7, 6.0, 20) >= 0.9);
}

#[test]
#[ignore = "survey"]
fn sensitivity_survey() {
    let snrs = [0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0, 12.0];
    println!("SNR in 2500 Hz {snrs:?}");
    let rows: Vec<_> = [1usize, 2, 3, 5, 7, 14]
        .map(|n| std::thread::spawn(move || (n, snrs.map(|s| (rate(n, s, 40) * 100.0) as u32))))
        .into_iter()
        .map(|t| t.join().expect("row"))
        .collect();
    for (n, r) in rows {
        println!("{n:2} frame(s) ({:4} ms): {r:?} %", n * 72);
    }
}

/// Noise alone, with bursts of louder noise so that the ping finder has
/// something to try.
#[test]
#[ignore = "survey"]
fn false_decode_survey() {
    const SLOTS: u64 = 1200;
    let threads: Vec<_> = (0..4)
        .map(|t| {
            std::thread::spawn(move || {
                let mut bad = 0;
                for s in (t..SLOTS).step_by(4) {
                    let mut rng = Rng(s ^ 0x5EED);
                    let bursts: Vec<_> = (0..8)
                        .map(|b| {
                            let n = (0..2600).map(|_| rng.gauss()).collect();
                            (10_000 + b * 20_000, n, 450.0)
                        })
                        .collect();
                    for d in decode(&slot(SLOT, 300.0, s + 9, &bursts)) {
                        println!("slot {s}: {} ({} frames)", d.text(), d.frames);
                        bad += 1;
                    }
                }
                bad
            })
        })
        .collect();
    let bad: u32 = threads.into_iter().map(|t| t.join().expect("run")).sum();
    println!("{bad} false decodes in {SLOTS} slots of noise with 8 bursts each");
}
