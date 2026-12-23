//! The frequency path end to end: the modulator's samples (24 kHz, Q15 of
//! 4000 Hz) FM-modulated here as Open705's transmitter would, every other
//! sample taken to 12 kHz and added to a minute of noise (with a signal
//! from the tests' own synthesiser beside it), and the receiver decodes
//! them with the sync tone where `set_offset_hz` put it.
mod common;
use common::*;
use jt9::modulator::{Modulator, TOTAL_SAMPLES};

/// One minute at 12 kHz: the transmission 1 s in, sync at `hz`, at
/// `snr_db` in 2500 Hz, added to `minute`'s noise holding `other` (text,
/// sync Hz) at -15 dB (noise of standard deviation 1000).
fn on_air(text: &str, hz: i32, snr_db: f64, other: (&str, f64), seed: u64) -> Vec<i16> {
    let mut m = Modulator::new();
    m.set_offset_hz(hz);
    m.start(&jt9::tones_for(text).expect("packs"));
    let amp = (2.0 * 1000.0f64 * 1000.0 * 2500.0 / 6000.0 * 10f64.powf(snr_db / 10.0)).sqrt();
    let mut buf: Vec<f64> = minute(&[(other.0, other.1, 1.0, -15.0)], seed)
        .iter()
        .map(|&v| f64::from(v))
        .collect();
    let (mut phase, mut n) = (0.0f64, 0usize);
    while let Some(q) = m.next_sample() {
        phase += std::f64::consts::TAU * (f64::from(q) * 4000.0 / 32768.0) / 24_000.0;
        if n.is_multiple_of(2) {
            buf[RATE as usize + n / 2] += amp * phase.sin();
        }
        n += 1;
    }
    assert_eq!(n, TOTAL_SAMPLES as usize);
    buf.iter()
        .map(|&v| v.round().clamp(-32768.0, 32767.0) as i16)
        .collect()
}

#[test]
fn the_frequency_samples_decode_with_their_frequency_and_time() {
    // Inside the receiver's default search, 1000..2700 Hz.
    for hz in [1100, 1700, 2600] {
        let mut rx = receiver();
        let mut got = decode(
            &mut rx,
            &on_air("CQ K1ABC FN42", hz, -12.0, ("W9XYZ K1ABC -15", 2050.0), 5),
        );
        got.sort_unstable();
        assert_eq!(got, ["CQ K1ABC FN42", "W9XYZ K1ABC -15"], "{hz}");
        let d = rx
            .decodes()
            .iter()
            .find(|d| d.text.as_str() == "CQ K1ABC FN42")
            .copied()
            .expect("decoded");
        assert!(
            (f64::from(d.freq_hz) - f64::from(hz)).abs() < 0.6,
            "{hz}: {}",
            d.freq_hz
        );
        assert!(d.dt_s.abs() < 0.1, "{hz}: {}", d.dt_s);
    }
}

#[test]
fn a_weak_signal_from_the_frequency_samples_still_decodes() {
    let mut rx = receiver();
    let mut got = decode(
        &mut rx,
        &on_air(
            "K1ABC W9XYZ R-15",
            1200,
            -22.0,
            ("CQ K1ABC FN42", 2100.0),
            11,
        ),
    );
    got.sort_unstable();
    assert_eq!(got, ["CQ K1ABC FN42", "K1ABC W9XYZ R-15"]);
}
