//! The frequency path end to end: the modulator's samples (24 kHz, Q15 of
//! 4000 Hz) FM-modulated here as Open705's transmitter would, every other
//! sample taken to 12 kHz, noise added, and the receiver decodes them with
//! the sync tone where `set_offset_hz` put it, beside a signal made by the
//! tests' own synthesiser.
mod common;
use common::*;
use jt65::modulator::{Modulator, TOTAL_SAMPLES};
use jt65::Submode;

/// One minute at 12 kHz: the transmission 1 s in, sync at `hz`, at
/// `snr_db` in 2500 Hz, and `other` (text, sync Hz) from the synthesiser
/// at -15 dB, in noise of standard deviation 1000.
fn on_air(
    text: &str,
    mode: Submode,
    hz: i32,
    snr_db: f64,
    other: (&str, f64),
    seed: u64,
) -> Vec<i16> {
    let mut m = Modulator::new();
    m.set_offset_hz(hz);
    m.start(&jt65::tones_for(text).expect("packs"), mode);
    let amp = amp_for(snr_db, 1000.0);
    let mut buf = vec![0.0f64; MINUTE];
    let (mut phase, mut n) = (0.0f64, 0usize);
    while let Some(q) = m.next_sample() {
        phase += std::f64::consts::TAU * (f64::from(q) * 4000.0 / 32768.0) / 24_000.0;
        if n.is_multiple_of(2) {
            buf[RATE as usize + n / 2] += amp * phase.sin();
        }
        n += 1;
    }
    assert_eq!(n, TOTAL_SAMPLES as usize);
    add_signal(
        &mut buf,
        other.0,
        mode,
        other.1,
        1.0,
        amp_for(-15.0, 1000.0),
    );
    add_noise(&mut buf, 1000.0, &mut Rng(seed));
    to_i16(&buf)
}

fn texts(d: &[jt65::rx::Decode]) -> Vec<&str> {
    let mut t: Vec<&str> = d.iter().map(|x| x.text.as_str()).collect();
    t.sort_unstable();
    t
}

#[test]
fn every_submode_decodes_from_the_frequency_samples() {
    for (mode, hz) in [(Submode::A, 1270), (Submode::B, 900), (Submode::C, 700)] {
        let mut rx = receiver(mode);
        let d = decode(
            &mut rx,
            &on_air(
                "CQ K1ABC FN42",
                mode,
                hz,
                -10.0,
                ("W9XYZ K1ABC -15", 2000.0),
                3,
            ),
        );
        assert_eq!(
            texts(&d),
            ["CQ K1ABC FN42", "W9XYZ K1ABC -15"],
            "{mode:?} {d:?}"
        );
        let ours = d
            .iter()
            .find(|x| x.text.as_str() == "CQ K1ABC FN42")
            .expect("decoded");
        assert!(
            (f64::from(ours.freq_hz) - f64::from(hz)).abs() < 1.5,
            "{mode:?} {}",
            ours.freq_hz
        );
        assert!(ours.dt_s.abs() < 0.1, "{mode:?} {}", ours.dt_s);
        assert_eq!(ours.hard_errors, 0, "{mode:?}");
    }
}

#[test]
fn a_weak_signal_from_the_frequency_samples_still_decodes() {
    let mut rx = receiver(Submode::A);
    let d = decode(
        &mut rx,
        &on_air(
            "K1ABC W9XYZ R-15",
            Submode::A,
            1500,
            -20.0,
            ("CQ K1ABC FN42", 600.0),
            9,
        ),
    );
    assert_eq!(texts(&d), ["CQ K1ABC FN42", "K1ABC W9XYZ R-15"], "{d:?}");
}
