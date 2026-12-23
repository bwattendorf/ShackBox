//! The JT9 receiver on synthetic audio.
mod common;
use common::*;

#[test]
fn a_clean_signal_decodes_with_its_frequency_time_and_snr() {
    let mut rx = receiver();
    let a = minute(&[("CQ K1ABC FN42", 1500.0, 1.0, -12.0)], 1);
    assert_eq!(decode(&mut rx, &a), ["CQ K1ABC FN42"]);
    let d = rx.decodes()[0];
    assert!((d.freq_hz - 1500.0).abs() < 0.6, "{}", d.freq_hz);
    assert!(d.dt_s.abs() < 0.1, "{}", d.dt_s);
    assert!((d.snr_db + 12.0).abs() < 2.0, "{}", d.snr_db);
}

#[test]
fn very_strong_signals_give_one_decode() {
    let mut rx = receiver();
    for (i, snr) in [5.0, 20.0, 40.0].iter().enumerate() {
        let a = minute(
            &[("W9XYZ K1ABC -15", 1300.0 + 333.3 * i as f64, 1.0, *snr)],
            2,
        );
        assert_eq!(decode(&mut rx, &a), ["W9XYZ K1ABC -15"], "{snr} dB");
    }
}

#[test]
fn offsets_in_frequency_and_time() {
    let mut rx = receiver();
    for (i, (f, dt)) in [
        (1050.0, -0.9),
        (1333.33, 0.0),
        (1777.7, 0.37),
        (2222.2, 1.9),
        (2600.4, 4.5),
    ]
    .iter()
    .enumerate()
    {
        let a = minute(&[("K1ABC W9XYZ EN37", *f, 1.0 + dt, -18.0)], 10 + i as u64);
        assert_eq!(decode(&mut rx, &a), ["K1ABC W9XYZ EN37"], "{f} {dt}");
        let d = rx.decodes()[0];
        assert!((d.freq_hz as f64 - f).abs() < 0.6, "{f}: {}", d.freq_hz);
        assert!((d.dt_s as f64 - dt).abs() < 0.12, "{dt}: {}", d.dt_s);
    }
}

#[test]
fn several_signals_at_once_even_close_together() {
    let mut rx = receiver();
    let sigs = [
        ("CQ K1ABC FN42", 1100.0, 1.0, -15.0),
        ("W9XYZ K1ABC -15", 1125.0, 1.3, -10.0),
        ("K1ABC W9XYZ R-12", 1500.0, 0.8, -20.0),
        ("TNX 73 GL", 2000.0, 1.6, -5.0),
        ("CQ DX G4ABC", 2400.0, 1.0, -17.0),
    ];
    let a = minute(&sigs, 20);
    let mut got = decode(&mut rx, &a);
    got.sort();
    let mut want: Vec<String> = sigs.iter().map(|s| s.0.to_string()).collect();
    want.sort();
    assert_eq!(got, want);
}

#[test]
fn noise_alone_decodes_nothing() {
    let mut rx = receiver();
    for seed in 0..20 {
        assert!(
            decode(&mut rx, &minute(&[], 100 + seed)).is_empty(),
            "seed {seed}"
        );
    }
    rx.set_sync_min(0.0);
    for seed in 0..4 {
        assert!(
            decode(&mut rx, &minute(&[], 200 + seed)).is_empty(),
            "gate off, seed {seed}"
        );
    }
    assert!(decode(&mut rx, &vec![0; MINUTE]).is_empty());
}

#[test]
fn noise_sweep() {
    let mut rx = receiver();
    let mut table = Vec::new();
    for snr in [-22.0, -23.0, -24.0, -25.0, -26.0, -27.0] {
        let mut ok = 0;
        for t in 0..10u64 {
            let msg = "K1ABC W9XYZ EN37";
            let got = decode(
                &mut rx,
                &minute(
                    &[(msg, 1100.0 + 131.7 * t as f64, 1.0 + 0.05 * t as f64, snr)],
                    300 + t,
                ),
            );
            assert!(got.iter().all(|g| g == msg), "wrong at {snr}: {got:?}");
            ok += usize::from(!got.is_empty());
        }
        eprintln!("JT9 {snr} dB: {ok}/10");
        table.push((snr, ok));
    }
    assert!(table[0].1 == 10, "{table:?}");
    assert!(table.windows(2).all(|w| w[1].1 <= w[0].1 + 1), "{table:?}");
}

#[test]
#[ignore]
fn false_decode_survey() {
    // Many minutes of noise (slow; numbers in docs/cloud/jt65.md, JT9 section).
    let mut rx = receiver();
    let (mut found, mut cands) = (Vec::new(), 0);
    for seed in 0..100 {
        found.extend(decode(&mut rx, &minute(&[], 50_000 + seed)));
        cands += rx.candidates();
    }
    eprintln!(
        "100 noise minutes, default gate: {cands} candidates, {} decodes",
        found.len()
    );
    rx.set_sync_min(0.0);
    let mut cands = 0;
    for seed in 0..30 {
        found.extend(decode(&mut rx, &minute(&[], 60_000 + seed)));
        cands += rx.candidates();
    }
    eprintln!(
        "30 noise minutes, gate off: {cands} candidates, {} decodes in all: {found:?}",
        found.len()
    );
    assert!(found.is_empty(), "{found:?}");
}
#[test]
fn the_snr_estimate_follows_the_signal() {
    // Within 1.5 dB from -23 to -18 dB and 2.5 dB at -12; stronger signals
    // between bins read low (their leakage counts as noise), never high.
    let mut rx = receiver();
    for snr in [0.0, -6.0, -12.0, -18.0, -23.0] {
        for t in 0..3u64 {
            let got = decode(
                &mut rx,
                &minute(
                    &[("K1ABC W9XYZ EN37", 1100.0 + 131.7 * t as f64, 1.0, snr)],
                    300 + t,
                ),
            );
            assert_eq!(got.len(), 1, "{snr}");
            let e = rx.decodes()[0].snr_db as f64;
            if snr <= -18.0 {
                assert!((e - snr).abs() < 1.5, "{snr}: {e}");
            } else if snr <= -12.0 {
                assert!((e - snr).abs() < 2.5, "{snr}: {e}");
            } else {
                assert!(e < snr + 1.5 && e > snr - 10.0, "{snr}: {e}");
            }
        }
    }
}
