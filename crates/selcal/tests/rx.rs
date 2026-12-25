//! SELCAL decoder tests: round trips, noise and speech rejection, an SNR
//! sweep, timing tolerance and the target alert. Receive only; the
//! generator in `common` is a test aid, not a transmitter.

mod common;
use common::{add_noise, speech_like, tx, Rng, Timing};
use selcal::{Alphabet, Decode, Decoder, Params};

const RATE: u32 = 12_000;

fn decode_all(alpha: Alphabet, rate: u32, sig: &[i16]) -> Vec<Decode> {
    decode_with(alpha, rate, sig, Params::default(), None)
}

fn decode_with(
    alpha: Alphabet,
    rate: u32,
    sig: &[i16],
    params: Params,
    target: Option<[u8; 4]>,
) -> Vec<Decode> {
    let mut d = Decoder::with_params(alpha, rate, params).expect("decoder");
    d.set_target(target);
    let mut out = Vec::new();
    // Push in small chunks to prove the block boundaries do not depend on
    // how the samples arrive.
    for ch in sig.chunks(137) {
        d.push(ch, &mut |dec| out.push(*dec));
    }
    d.flush(&mut |dec| out.push(*dec));
    out
}

#[test]
fn round_trip_16() {
    for code in [b"ABCD", b"JKPS", b"AHMS", b"EFLM"] {
        let sig = tx(Alphabet::Tones16, code, 6000.0, Timing::default(), RATE);
        let got = decode_all(Alphabet::Tones16, RATE, &sig);
        assert_eq!(got.len(), 1, "code {:?}", core::str::from_utf8(code));
        assert_eq!(&got[0].code, code);
        assert!(!got[0].is_target);
    }
}

#[test]
fn round_trip_32_including_adjacent_tones() {
    // AT: A=312.6 Hz and T=329.2 Hz are the closest 32-set tones (16.6 Hz).
    for code in [b"AT19", b"BXMS", b"YZ12", b"ABCD"] {
        let sig = tx(Alphabet::Tones32, code, 6000.0, Timing::default(), RATE);
        let got = decode_all(Alphabet::Tones32, RATE, &sig);
        assert_eq!(got.len(), 1, "code {:?}", core::str::from_utf8(code));
        assert_eq!(&got[0].code, code);
    }
}

#[test]
fn round_trip_at_8000_hz() {
    let sig = tx(Alphabet::Tones16, b"ABCD", 6000.0, Timing::default(), 8000);
    let got = decode_all(Alphabet::Tones16, 8000, &sig);
    assert_eq!(got.len(), 1);
    assert_eq!(&got[0].code, b"ABCD");
}

#[test]
fn a_32_set_code_decodes_the_same_whether_the_bank_is_32_or_knows_only_16() {
    // A code built only from the original 16 tones decodes on both banks.
    let sig = tx(Alphabet::Tones16, b"ABCD", 6000.0, Timing::default(), RATE);
    assert_eq!(decode_all(Alphabet::Tones16, RATE, &sig)[0].code, *b"ABCD");
    assert_eq!(decode_all(Alphabet::Tones32, RATE, &sig)[0].code, *b"ABCD");
}

#[test]
fn white_noise_alone_decodes_nothing() {
    let mut rng = Rng::new(1);
    for sigma in [500.0, 2000.0, 6000.0, 12000.0] {
        let mut sig = vec![0i16; (RATE as f64 * 6.0) as usize];
        add_noise(&mut sig, sigma, &mut rng);
        let got = decode_all(Alphabet::Tones32, RATE, &sig);
        assert!(got.is_empty(), "noise sigma {sigma} produced {got:?}");
    }
}

#[test]
fn speech_like_audio_decodes_nothing() {
    let mut rng = Rng::new(42);
    let mut codes = 0usize;
    // Many independent 6 s stretches of wandering formants and noise.
    for _ in 0..40 {
        let sig = speech_like(6.0, RATE, &mut rng);
        codes += decode_all(Alphabet::Tones32, RATE, &sig).len();
    }
    assert_eq!(codes, 0, "speech-like audio produced {codes} false codes");
}

#[test]
fn silence_decodes_nothing() {
    let sig = vec![0i16; RATE as usize * 4];
    assert!(decode_all(Alphabet::Tones32, RATE, &sig).is_empty());
}

#[test]
fn snr_sweep() {
    // Report the decode rate against noise level; a clean signal must
    // decode and pure noise must not. Sigma is the noise standard
    // deviation in i16 units; each tone has amplitude 6000.
    let code = b"JKPS";
    let trials = 30;
    let mut summary = Vec::new();
    for &sigma in &[0.0f64, 1000.0, 3000.0, 6000.0, 10000.0, 16000.0] {
        let mut ok = 0;
        for seed in 0..trials {
            let mut rng = Rng::new(1000 + seed);
            let mut sig = tx(Alphabet::Tones16, code, 6000.0, Timing::default(), RATE);
            if sigma > 0.0 {
                add_noise(&mut sig, sigma, &mut rng);
            }
            let got = decode_all(Alphabet::Tones16, RATE, &sig);
            if got.len() == 1 && &got[0].code == code {
                ok += 1;
            }
            // A wrong code must never come out.
            assert!(
                got.iter().all(|d| &d.code == code),
                "sigma {sigma} seed {seed}: wrong code {got:?}"
            );
        }
        summary.push((sigma, ok));
        println!("sigma {sigma:>7.0}: {ok}/{trials} decoded");
    }
    // No noise: every trial decodes.
    assert_eq!(summary[0].1, trials, "clean signal must always decode");
    // Light noise (sigma 1000, tone amp 6000): still reliable.
    assert!(summary[1].1 >= trials - 1, "light noise should be reliable");
}

#[test]
fn pulse_timing_tolerance() {
    // Pulses at the edges of the 1.0 +/- 0.25 s tolerance still decode.
    for pulse in [0.8, 1.0, 1.2] {
        let t = Timing {
            pulse_s: pulse,
            ..Timing::default()
        };
        let sig = tx(Alphabet::Tones16, b"ABCD", 6000.0, t, RATE);
        let got = decode_all(Alphabet::Tones16, RATE, &sig);
        assert_eq!(got.len(), 1, "pulse {pulse}s");
        assert_eq!(&got[0].code, b"ABCD");
    }
}

#[test]
fn too_short_pulses_are_rejected() {
    // A pair of tones for only 0.3 s is not a SELCAL pulse.
    let t = Timing {
        pulse_s: 0.3,
        ..Timing::default()
    };
    let sig = tx(Alphabet::Tones16, b"ABCD", 6000.0, t, RATE);
    assert!(decode_all(Alphabet::Tones16, RATE, &sig).is_empty());
}

#[test]
fn too_long_a_gap_is_rejected() {
    // A 2 s gap breaks the two pulses into unrelated events.
    let t = Timing {
        gap_s: 2.0,
        ..Timing::default()
    };
    let sig = tx(Alphabet::Tones16, b"ABCD", 6000.0, t, RATE);
    assert!(decode_all(Alphabet::Tones16, RATE, &sig).is_empty());
}

#[test]
fn target_alert_only_for_the_chosen_code() {
    let want = *b"JKPS";
    let hit = tx(Alphabet::Tones16, &want, 6000.0, Timing::default(), RATE);
    let miss = tx(Alphabet::Tones16, b"ABCD", 6000.0, Timing::default(), RATE);

    let got = decode_with(Alphabet::Tones16, RATE, &hit, Params::default(), Some(want));
    assert_eq!(got.len(), 1);
    assert!(got[0].is_target, "the chosen code must alert");

    let got = decode_with(
        Alphabet::Tones16,
        RATE,
        &miss,
        Params::default(),
        Some(want),
    );
    assert_eq!(got.len(), 1);
    assert!(!got[0].is_target, "another code must not alert");
}

#[test]
fn stats_count_codes_and_targets() {
    let want = *b"ABCD";
    let mut both = tx(Alphabet::Tones16, &want, 6000.0, Timing::default(), RATE);
    both.extend(tx(
        Alphabet::Tones16,
        b"JKPS",
        6000.0,
        Timing::default(),
        RATE,
    ));
    let mut d = Decoder::new(Alphabet::Tones16, RATE).unwrap();
    d.set_target(Some(want));
    d.push(&both, &mut |_| {});
    let s = d.stats();
    assert_eq!(s.codes, 2);
    assert_eq!(s.targets, 1);
    assert_eq!(s.pulses, 4);
}

#[test]
fn flush_gives_a_code_cut_off_before_the_trailing_silence() {
    // A transmission whose recording stops on the last tone (no tail).
    let t = Timing {
        tail_s: 0.0,
        ..Timing::default()
    };
    let sig = tx(Alphabet::Tones16, b"ABCD", 6000.0, t, RATE);
    let mut d = Decoder::new(Alphabet::Tones16, RATE).unwrap();
    let mut out = Vec::new();
    d.push(&sig, &mut |dec| out.push(*dec));
    // Without the trailing silence the second pulse has not ended, so the
    // streaming callback has not fired yet; flush completes it.
    assert!(out.is_empty());
    d.flush(&mut |dec| out.push(*dec));
    assert_eq!(out.len(), 1);
    assert_eq!(&out[0].code, b"ABCD");
}

#[test]
fn bad_rates_and_params_are_refused() {
    assert!(Decoder::new(Alphabet::Tones16, 2000).is_none());
    assert!(Decoder::new(Alphabet::Tones16, 200_000).is_none());
    let bad = Params {
        min_on: 0,
        ..Params::default()
    };
    assert!(Decoder::with_params(Alphabet::Tones16, RATE, bad).is_none());
}
