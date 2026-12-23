//! Olivia's frequency output (Open705's transmitter frequency, Q15 of
//! 4000 Hz at 24 kHz): one constant-envelope tone at a time, the same
//! symbols at the same times as the audio. FM-modulated as the radio would
//! and read back by our receiver it gives the text, as the audio does.
//! Transmitter and receiver are both ours.
mod common;
use common::*;
use olivia::modulator::{Modulator, FREQ_RATE};
use olivia::Mode;

/// The transmitter's frequency output for `text`, at 24 kHz.
fn tx_freq(mode: Mode, text: &str, centre: u32) -> Vec<i16> {
    let mut t = Modulator::new(mode, FREQ_RATE, centre, 8000).expect("modulator");
    assert!(t.freq_fits());
    assert_eq!(t.send(text.as_bytes()), text.len());
    t.start();
    t.finish();
    let mut a = Vec::new();
    let mut b = [0i16; 999];
    loop {
        let n = t.fill_freq(&mut b);
        a.extend_from_slice(&b[..n]);
        if n < b.len() {
            break;
        }
    }
    assert!(!t.active());
    a
}

fn hz(q: i16) -> f64 {
    q as f64 * 4000.0 / 32768.0
}

/// FM the frequency samples (24 kHz) as the radio would: audio at 24 kHz
/// with peak `level`.
fn synthesise(f: &[i16], level: f64) -> Vec<f64> {
    let mut phase = 0.0f64;
    f.iter()
        .map(|&q| {
            phase += std::f64::consts::TAU * hz(q) / 24_000.0;
            level * phase.sin()
        })
        .collect()
}

fn all_modes() -> Vec<(Mode, u32)> {
    vec![
        (Mode::O8_500, 1500),
        (Mode::O16_500, 1500),
        (Mode::O32_1000, 1500),
        (Mode::O8_250, 1500),
        (Mode::O4_250, 1500),
        (Mode::O16_1000, 1500),
        (Mode::O32_2000, 1800),
        (Mode::new(64, 2000).unwrap(), 1800),
        (Mode::new(2, 125).unwrap(), 1000),
        (Mode::new(64, 500).unwrap(), 1500),
    ]
}

#[test]
fn frequency_output_decodes_in_every_mode() {
    for (mode, centre) in all_modes() {
        let sig = to_12k(
            &synthesise(&tx_freq(mode, TEXT, centre), 8000.0),
            24_000.0,
            0.0,
        );
        let mut a = framed(&sig, mode);
        add_noise(&mut a, 8000.0 * 8000.0 / 2.0, 30.0, 7);
        let mut rx = receiver(mode, centre);
        let got = decode(&mut rx, &to_i16(&a));
        assert_eq!(got, TEXT, "{mode:?}");
        let blocks = (TEXT.len() + 1).div_ceil(mode.bits()) as u32; // LF sent as CR LF
        assert_eq!(rx.stats().blocks, blocks, "{mode:?}");
        assert!(rx.offset_hz().abs() < mode.baud() / 4.0 + 0.01, "{mode:?}");
    }
}

#[test]
fn the_frequency_stream_has_the_audios_length_and_symbols() {
    for (mode, centre) in [
        (Mode::O8_500, 1500u32),
        (Mode::O32_1000, 1500),
        (Mode::O4_250, 1200),
    ] {
        let f = tx_freq(mode, TEXT, centre);
        let audio = tx(mode, TEXT, FREQ_RATE, centre, 8000);
        assert_eq!(f.len(), audio.len(), "{mode:?}");
        // Each symbol's tone is held, exactly, around the middle of its
        // audio burst (one symbol after the burst starts), and is one of
        // the mode's tones.
        let n = mode.symbol_samples(FREQ_RATE).unwrap() as usize;
        let tones: Vec<f64> = (0..mode.tones())
            .map(|k| mode.tone_hz(centre as f32, k) as f64)
            .collect();
        let symbols = f.len() / n - 1;
        for j in 0..symbols {
            let mid = hz(f[(j + 1) * n]);
            let near = tones
                .iter()
                .map(|t| (t - mid).abs())
                .fold(f64::MAX, f64::min);
            assert!(near < 0.07, "{mode:?} symbol {j}: {mid} Hz");
        }
        // Inside the band (half a spacing in from each edge) all the time.
        let half = mode.bandwidth() as f64 / 2.0;
        assert!(
            f.iter().all(|&q| (hz(q) - centre as f64).abs() < half),
            "{mode:?}"
        );
    }
}

#[test]
fn the_tone_sequence_is_the_audios() {
    // The strongest tone in each symbol of the audio (a DFT over the
    // middle of each burst) is the frequency output's tone there.
    let (mode, centre) = (Mode::O16_500, 1500u32);
    let f = tx_freq(mode, TEXT, centre);
    let audio = tx(mode, TEXT, FREQ_RATE, centre, 8000);
    let n = mode.symbol_samples(FREQ_RATE).unwrap() as usize;
    let symbols = f.len() / n - 1;
    for j in 0..symbols {
        let at = (j + 1) * n;
        let seg = &audio[at - n / 2..at + n / 2];
        let mut best = (0usize, 0.0f64);
        for k in 0..mode.tones() {
            let w = std::f64::consts::TAU * mode.tone_hz(centre as f32, k) as f64 / 24_000.0;
            let (mut re, mut im) = (0.0, 0.0);
            for (i, &x) in seg.iter().enumerate() {
                re += x * (w * i as f64).cos();
                im += x * (w * i as f64).sin();
            }
            let p = re * re + im * im;
            if p > best.1 {
                best = (k, p);
            }
        }
        let want = mode.tone_hz(centre as f32, best.0) as f64;
        assert!(
            (hz(f[at]) - want).abs() < 0.07,
            "symbol {j}: {} Hz, audio {want} Hz",
            hz(f[at])
        );
    }
}

#[test]
fn frequency_output_under_noise_matches_the_audio() {
    // At -8 dB in 3 kHz both copy (the audio's own sweep holds this).
    for mode in [Mode::O8_500, Mode::O32_1000, Mode::O8_250] {
        for seed in 0..2u64 {
            let sig = to_12k(
                &synthesise(&tx_freq(mode, TEXT, 1500), 8000.0),
                24_000.0,
                0.0,
            );
            let ps = power(&sig);
            let mut a = framed(&sig, mode);
            add_noise(&mut a, ps, -8.0, 300 + seed);
            let mut rx = receiver(mode, 1500);
            let got = decode(&mut rx, &to_i16(&a));
            let c = cer(TEXT, &got);
            assert!(c < 0.02, "{mode:?} seed {seed}: CER {c} {got:?}");
        }
    }
}

#[test]
fn the_frequency_moves_smoothly() {
    // Between neighbouring tones the frequency glides; the largest step
    // from one sample to the next is a small part of the band.
    let (mode, centre) = (Mode::O8_500, 1500u32);
    let f = tx_freq(mode, TEXT, centre);
    let worst = f
        .windows(2)
        .map(|w| (hz(w[1]) - hz(w[0])).abs())
        .fold(0.0, f64::max);
    assert!(worst < mode.bandwidth() as f64 / 50.0, "{worst} Hz");
}

#[test]
fn a_band_past_the_transmitters_range_gives_no_frequency() {
    // 3900 Hz is the most the frequency scale (4000 Hz) is used for.
    let mut t = Modulator::new(Mode::O8_500, FREQ_RATE, 3800, 8000).unwrap();
    assert!(!t.freq_fits());
    t.send(b"TEST");
    t.start();
    let mut b = [0i16; 100];
    assert_eq!(t.fill_freq(&mut b), 0);
    // Not at 24 kHz: not the transmitter's rate either.
    let mut t = Modulator::new(Mode::O8_500, 12_000, 1500, 8000).unwrap();
    assert!(!t.freq_fits());
    t.start();
    assert_eq!(t.fill_freq(&mut b), 0);
    // Not started: nothing.
    let mut t = Modulator::new(Mode::O8_500, FREQ_RATE, 1500, 8000).unwrap();
    assert!(t.freq_fits());
    assert_eq!(t.fill_freq(&mut b), 0);
}
