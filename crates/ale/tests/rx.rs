//! Whole-chain ALE receive tests on audio from the test transmitter in
//! `common`. Receive only; no real ALE signal is used (see
//! `docs/cloud/ale-rx.md`).

mod common;
use ale::word::WordType;
use ale::Receiver;
use common::{ale_audio, noise_only};

fn call_strings(rx: &Receiver) -> Vec<String> {
    rx.heard()
        .iter()
        .map(|h| String::from_utf8_lossy(h.call()).into_owned())
        .collect()
}

#[test]
fn a_clean_call_is_decoded_at_every_rate() {
    for &rate in &[8000u32, 12000, 16000, 24000] {
        let words = [
            (WordType::To, *b"W1A"),
            (WordType::Tis, *b"K0B"),
            (WordType::Twas, *b"K0B"),
        ];
        let audio = ale_audio(&words, rate, 9000.0, 20, 0.0, 1);
        let mut rx = Receiver::new(rate).unwrap();
        rx.push(&audio);
        rx.flush();
        assert!(rx.words() >= 3, "rate {rate}: only {} words", rx.words());
        let calls = call_strings(&rx);
        assert!(calls.contains(&"W1A".to_string()), "rate {rate}: {calls:?}");
        assert!(calls.contains(&"K0B".to_string()), "rate {rate}: {calls:?}");
    }
}

#[test]
fn an_extended_address_is_reassembled() {
    let words = [
        (WordType::To, *b"QRM"),
        (WordType::Data, *b"XYZ"),
        (WordType::Tis, *b"W1A"),
        (WordType::Twas, *b"W1A"),
    ];
    let audio = ale_audio(&words, 12000, 9000.0, 20, 0.0, 2);
    let mut rx = Receiver::new(12000).unwrap();
    rx.push(&audio);
    rx.flush();
    let calls = call_strings(&rx);
    assert!(calls.contains(&"QRMXYZ".to_string()), "{calls:?}");
    assert!(calls.contains(&"W1A".to_string()), "{calls:?}");
}

#[test]
fn a_sounding_is_flagged() {
    // A station identifying itself (THIS WAS) with no call to anyone.
    let words = [(WordType::Twas, *b"N0C"), (WordType::Twas, *b"N0C")];
    let audio = ale_audio(&words, 12000, 9000.0, 20, 0.0, 3);
    let mut rx = Receiver::new(12000).unwrap();
    rx.push(&audio);
    rx.flush();
    assert!(rx.soundings() >= 1, "soundings {}", rx.soundings());
    let h = rx.heard();
    assert_eq!(h.len(), 1);
    assert_eq!(h[0].call(), b"N0C");
    assert!(h[0].sounding);
    assert!(h[0].count >= 1);
}

#[test]
fn noise_alone_decodes_nothing() {
    for seed in 0..6u64 {
        let audio = noise_only(12000, 8.0, 3000.0, 100 + seed);
        let mut rx = Receiver::new(12000).unwrap();
        rx.push(&audio);
        rx.flush();
        assert_eq!(rx.words(), 0, "seed {seed}: {} false words", rx.words());
        assert_eq!(rx.heard().len(), 0, "seed {seed}: false stations");
    }
}

#[test]
fn survives_noise_added_to_the_signal() {
    // A moderate noise level: the call should still come through.
    let words = [
        (WordType::To, *b"W1A"),
        (WordType::Tis, *b"K0B"),
        (WordType::Twas, *b"K0B"),
    ];
    let audio = ale_audio(&words, 12000, 9000.0, 24, 1500.0, 7);
    let mut rx = Receiver::new(12000).unwrap();
    rx.push(&audio);
    rx.flush();
    let calls = call_strings(&rx);
    assert!(
        calls.contains(&"K0B".to_string()),
        "{calls:?} words={}",
        rx.words()
    );
}

/// An amplitude/noise sweep: report how many of three sent words decode and
/// confirm there are never false stations from the noise. Not an SNR figure
/// against a real receiver, just the chain's behaviour as noise grows.
#[test]
fn noise_sweep() {
    let rate = 12000u32;
    let words = [
        (WordType::To, *b"W1A"),
        (WordType::Tis, *b"K0B"),
        (WordType::Twas, *b"K0B"),
    ];
    let amp = 9000.0f32;
    println!("sigma  amp/sigma  words(of 3)  stations");
    let mut last_clean_ok = 0;
    for &sigma in &[0.0f32, 500.0, 1000.0, 2000.0, 3000.0, 5000.0, 8000.0] {
        // average over seeds for stability
        let mut words_sum = 0u32;
        let mut false_station = false;
        for seed in 0..4u64 {
            let audio = ale_audio(&words, rate, amp, 24, sigma, seed + 1);
            let mut rx = Receiver::new(rate).unwrap();
            rx.push(&audio);
            rx.flush();
            words_sum += rx.words().min(3);
            // a "false" station is any call not among those sent
            for h in rx.heard() {
                let c = h.call();
                if c != b"W1A" && c != b"K0B" {
                    false_station = true;
                }
            }
        }
        let ratio = if sigma > 0.0 {
            amp / sigma
        } else {
            f32::INFINITY
        };
        println!(
            "{sigma:6.0} {ratio:9.1} {:11.2} {}",
            words_sum as f32 / 4.0,
            if false_station { "FALSE" } else { "clean" }
        );
        assert!(!false_station, "sigma {sigma}: a false station appeared");
        if sigma == 0.0 {
            last_clean_ok = words_sum;
        }
    }
    assert_eq!(last_clean_ok, 12, "clean: all 3 words over 4 seeds");
}
