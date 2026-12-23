//! The receiver on synthetic audio (see `common.rs`): clean, offsets in
//! frequency and time, the sub-modes, several signals at once, strong
//! signals, a noise sweep and noise alone.
mod common;
use common::*;
use jt65::Submode;

const SIGMA: f64 = 1000.0;

fn minute(signals: &[(&str, Submode, f64, f64, f64)], seed: u64) -> Vec<i16> {
    let mut buf = vec![0.0; MINUTE];
    for &(text, mode, f0, start, snr) in signals {
        add_signal(&mut buf, text, mode, f0, start, amp_for(snr, SIGMA));
    }
    add_noise(&mut buf, SIGMA, &mut Rng(seed));
    to_i16(&buf)
}

fn texts(d: &[jt65::rx::Decode]) -> Vec<String> {
    d.iter().map(|x| x.text.as_str().to_string()).collect()
}

#[test]
fn a_clean_signal_decodes_with_its_frequency_time_and_snr() {
    let mut rx = receiver(Submode::A);
    let d = decode(
        &mut rx,
        &minute(&[("CQ K1ABC FN42", Submode::A, 1270.5, 1.0, -10.0)], 1),
    );
    assert_eq!(texts(&d), ["CQ K1ABC FN42"], "{d:?}");
    assert!((d[0].freq_hz - 1270.5).abs() < 1.5, "{}", d[0].freq_hz);
    assert!(d[0].dt_s.abs() < 0.1, "{}", d[0].dt_s);
    assert!((d[0].snr_db + 10.0).abs() < 2.0, "{}", d[0].snr_db);
    assert_eq!(d[0].hard_errors, 0);
}

#[test]
fn very_strong_signals_give_one_decode_and_no_ghosts() {
    let mut rx = receiver(Submode::A);
    for (snr, f) in [(10.0, 800.0), (25.0, 1270.5), (40.0, 2100.3)] {
        let d = decode(
            &mut rx,
            &minute(&[("W9XYZ K1ABC -15", Submode::A, f, 1.0, snr)], 2),
        );
        assert_eq!(texts(&d), ["W9XYZ K1ABC -15"], "{snr} dB: {d:?}");
    }
}

#[test]
fn every_kind_of_message_decodes() {
    let mut rx = receiver(Submode::A);
    for (i, m) in [
        "K1ABC W9XYZ R-07",
        "W9XYZ K1ABC RRR",
        "K1ABC W9XYZ 73",
        "TNX BOB 73 GL",
        "QRZ G4ABC IO91",
        "CQ 010 JA1ABC PM95",
    ]
    .iter()
    .enumerate()
    {
        let d = decode(
            &mut rx,
            &minute(&[(m, Submode::A, 1500.0, 1.0, -15.0)], 10 + i as u64),
        );
        assert_eq!(texts(&d), [*m]);
    }
}

#[test]
fn frequency_offsets_between_bins_and_across_the_band() {
    let mut rx = receiver(Submode::A);
    for (i, f) in [350.0, 1000.37, 1500.67, 2001.0, 2499.9].iter().enumerate() {
        let d = decode(
            &mut rx,
            &minute(
                &[("CQ K1ABC FN20", Submode::A, *f, 1.0, -18.0)],
                20 + i as u64,
            ),
        );
        assert_eq!(texts(&d), ["CQ K1ABC FN20"], "{f} Hz");
        assert!(
            (d[0].freq_hz as f64 - f).abs() < 1.0,
            "{f}: {}",
            d[0].freq_hz
        );
    }
}

#[test]
fn time_offsets_from_early_to_late() {
    let mut rx = receiver(Submode::A);
    for (i, dt) in [-0.95, -0.5, -0.1, 0.0, 0.25, 0.6, 1.3, 2.5, 3.3, 4.1]
        .iter()
        .enumerate()
    {
        let d = decode(
            &mut rx,
            &minute(
                &[("K1ABC W9XYZ EN37", Submode::A, 1200.0, 1.0 + dt, -18.0)],
                30 + i as u64,
            ),
        );
        assert_eq!(texts(&d), ["K1ABC W9XYZ EN37"], "dt {dt}");
        // Starts are read to the nearest third of a symbol (0.124 s).
        assert!((d[0].dt_s as f64 - dt).abs() < 0.07, "{dt}: {}", d[0].dt_s);
    }
}

#[test]
fn submodes_b_and_c_decode_with_their_own_spacing_only() {
    for mode in [Submode::B, Submode::C] {
        let mut rx = receiver(mode);
        let d = decode(
            &mut rx,
            &minute(&[("CQ K1ABC FN42", mode, 1100.0, 1.0, -18.0)], 40),
        );
        assert_eq!(texts(&d), ["CQ K1ABC FN42"], "{mode:?}");
        let mut ra = receiver(Submode::A);
        let d = decode(
            &mut ra,
            &minute(&[("CQ K1ABC FN42", mode, 1100.0, 1.0, -18.0)], 41),
        );
        assert!(d.is_empty(), "{mode:?} read as A: {d:?}");
    }
}

#[test]
fn several_signals_at_once() {
    let mut rx = receiver(Submode::A);
    let sigs = [
        ("CQ K1ABC FN42", Submode::A, 500.0, 1.0, -16.0),
        ("W9XYZ K1ABC -15", Submode::A, 900.0, 1.2, -12.0),
        ("K1ABC W9XYZ R-12", Submode::A, 1300.0, 0.8, -19.0),
        ("CQ G4ABC IO91", Submode::A, 1700.0, 1.5, -5.0),
        ("TNX 73 GL", Submode::A, 2300.0, 1.0, -20.0),
    ];
    let a = minute(&sigs, 50);
    let d = decode(&mut rx, &a);
    let mut got = texts(&d);
    got.sort();
    let mut want: Vec<String> = sigs.iter().map(|s| s.0.to_string()).collect();
    want.sort();
    assert_eq!(got, want, "{d:?}");
}

#[test]
fn noise_alone_decodes_nothing() {
    let mut rx = receiver(Submode::A);
    let mut found = Vec::new();
    for seed in 0..20 {
        let d = decode(&mut rx, &minute(&[], 1000 + seed));
        found.extend(texts(&d));
    }
    assert!(found.is_empty(), "{found:?}");
    // Silence too, and a minute cut short.
    let d = decode(&mut rx, &vec![0i16; MINUTE]);
    assert!(d.is_empty());
    let a = minute(&[("CQ K1ABC FN42", Submode::A, 1270.5, 1.0, -10.0)], 3);
    let d = decode(&mut rx, &a[..30 * 12_000]);
    assert!(d.is_empty());
}

#[test]
fn noise_sweep() {
    // Decodes out of 10 per SNR (in 2500 Hz); see docs/cloud/jt65.md.
    let mut rx = receiver(Submode::A);
    let mut table = Vec::new();
    for snr in [-20.0, -21.0, -22.0, -23.0, -24.0, -25.0] {
        let mut ok = 0;
        for t in 0..10u64 {
            let msg = "K1ABC W9XYZ EN37";
            let d = decode(
                &mut rx,
                &minute(
                    &[(
                        msg,
                        Submode::A,
                        800.0 + 97.3 * t as f64,
                        1.0 + 0.07 * t as f64,
                        snr,
                    )],
                    2000 + t,
                ),
            );
            assert!(
                d.iter().all(|x| x.text.as_str() == msg),
                "wrong decode at {snr}: {d:?}"
            );
            if !d.is_empty() {
                ok += 1;
            }
        }
        eprintln!("JT65A {snr} dB: {ok}/10");
        table.push((snr, ok));
    }
    // Everything at -21 dB and above; a cliff, not a slope down to zero.
    assert!(
        table.iter().filter(|t| t.0 >= -21.0).all(|t| t.1 == 10),
        "{table:?}"
    );
    assert!(table.windows(2).all(|w| w[1].1 <= w[0].1 + 1), "{table:?}");
}

#[test]
fn noise_alone_decodes_nothing_even_with_every_candidate_tried() {
    // The sync gate off: 32 noise candidates a minute go through 3000
    // erasure patterns each; only the codeword check stands in the way.
    let mut rx = receiver(Submode::A);
    rx.set_sync_min(0.0);
    let mut found = Vec::new();
    for seed in 0..4 {
        let d = decode(&mut rx, &minute(&[], 3000 + seed));
        found.extend(texts(&d));
    }
    assert!(found.is_empty(), "{found:?}");
}

#[test]
fn starts_between_frames_lose_little() {
    // Frames are a third of a symbol apart (0.124 s): a start 0.062 s off
    // is the worst case. All decode at -21 dB.
    let mut rx = receiver(Submode::A);
    for dt in [0.031, 0.062, 0.093, 0.124] {
        for t in 0..4u64 {
            let d = decode(
                &mut rx,
                &minute(
                    &[(
                        "K1ABC W9XYZ EN37",
                        Submode::A,
                        800.0 + 97.3 * t as f64,
                        1.0 + dt,
                        -21.0,
                    )],
                    7000 + t,
                ),
            );
            assert_eq!(texts(&d), ["K1ABC W9XYZ EN37"], "dt {dt} t {t}");
        }
    }
}

#[test]
#[ignore]
fn submode_sweep() {
    // Decodes out of 10 per SNR for B and C (slow; numbers in docs/cloud/jt65.md).
    for mode in [Submode::B, Submode::C] {
        let mut rx = receiver(mode);
        for snr in [-21.0, -22.0, -23.0, -24.0] {
            let mut ok = 0;
            for t in 0..10u64 {
                let msg = "K1ABC W9XYZ EN37";
                let d = decode(
                    &mut rx,
                    &minute(
                        &[(
                            msg,
                            mode,
                            800.0 + 67.3 * t as f64,
                            1.0 + 0.07 * t as f64,
                            snr,
                        )],
                        4000 + t,
                    ),
                );
                assert!(d.iter().all(|x| x.text.as_str() == msg), "{d:?}");
                ok += usize::from(!d.is_empty());
            }
            eprintln!("JT65{mode:?} {snr} dB: {ok}/10");
        }
    }
}

#[test]
#[ignore]
fn false_decode_survey() {
    // Many minutes of noise (slow; numbers in docs/cloud/jt65.md).
    let mut rx = receiver(Submode::A);
    let (mut found, mut cands) = (Vec::new(), 0);
    for seed in 0..200 {
        found.extend(texts(&decode(&mut rx, &minute(&[], 10_000 + seed))));
        cands += rx.candidates();
    }
    eprintln!(
        "200 noise minutes, default gate: {cands} candidates, {} decodes",
        found.len()
    );
    rx.set_sync_min(0.0);
    let mut cands = 0;
    for seed in 0..30 {
        found.extend(texts(&decode(&mut rx, &minute(&[], 20_000 + seed))));
        cands += rx.candidates();
    }
    eprintln!(
        "30 noise minutes, gate off: {cands} candidates, {} decodes in all",
        found.len()
    );
    assert!(found.is_empty(), "{found:?}");
}
