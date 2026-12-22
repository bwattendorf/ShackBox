//! Q65 receiver tests on synthetic 65-FSK audio made by the test
//! synthesiser (`common`). No real Q65 recording is available, and this
//! crate's code/sync are our own stand-ins, so these check the chain
//! against its own encoder, not interoperability with real Q65.

mod common;
use common::*;
use q65::rx::Receiver;
use q65::{Period, Submode};

const SIGMA: f64 = 300.0;

/// Build one period of audio with a signal, run the receiver, return the
/// decoded payloads.
fn run(
    period: Period,
    submode: Submode,
    secs: f64,
    signals: &[(&str, f64, f64, f64)], // (text, f0, start_s, snr_db)
    seed: u64,
) -> Vec<[u8; 10]> {
    let n = (secs * RATE) as usize;
    let mut buf = vec![0.0f64; n];
    let mut rng = Rng(seed);
    add_noise(&mut buf, SIGMA, &mut rng);
    for &(text, f0, start_s, snr) in signals {
        let amp = amp_for(snr, SIGMA);
        add_signal(&mut buf, text, period, submode, f0, start_s, amp);
    }
    let audio = to_i16(&buf);
    let mut rx = Box::new(Receiver::new(period, submode, 500.0, 1600.0));
    // feed in chunks to exercise the streaming path
    for ch in audio.chunks(5000) {
        rx.push(ch);
    }
    rx.finish().iter().map(|d| d.payload).collect()
}

fn payload(text: &str) -> [u8; 10] {
    q65::message::pack(text).expect("packs")
}

#[test]
fn decodes_a_clean_signal_and_the_text_round_trips() {
    let got = run(
        Period::S30,
        Submode::A,
        30.0,
        &[("CQ W1BAW FN42", 1000.0, 1.0, 12.0)],
        1,
    );
    assert!(
        got.contains(&payload("CQ W1BAW FN42")),
        "got {} decodes",
        got.len()
    );
    // and the payload unpacks back to the text
    let p = payload("CQ W1BAW FN42");
    match q65::message::unpack(&p) {
        q65::message::Unpacked::Text(m) => assert_eq!(m.as_str(), "CQ W1BAW FN42"),
        other => panic!("unexpected unpack {other:?}"),
    }
}

#[test]
fn decodes_at_a_frequency_and_time_offset() {
    // tone-0 well away from 1000 Hz and a late start
    let got = run(
        Period::S30,
        Submode::A,
        30.0,
        &[("W1BAW K1ABC 73", 1350.0, 1.8, 12.0)],
        2,
    );
    assert!(
        got.contains(&payload("W1BAW K1ABC 73")),
        "got {} decodes",
        got.len()
    );
}

#[test]
fn decodes_submode_b() {
    let got = run(
        Period::S30,
        Submode::B,
        30.0,
        &[("CQ W1BAW FN42", 900.0, 1.0, 12.0)],
        3,
    );
    assert!(
        got.contains(&payload("CQ W1BAW FN42")),
        "got {} decodes",
        got.len()
    );
}

#[test]
fn decodes_the_15_second_period() {
    let got = run(
        Period::S15,
        Submode::A,
        15.0,
        &[("CQ W1BAW FN42", 1000.0, 0.5, 14.0)],
        4,
    );
    assert!(
        got.contains(&payload("CQ W1BAW FN42")),
        "got {} decodes",
        got.len()
    );
}

#[test]
fn noise_alone_decodes_nothing() {
    // many independent noise-only periods must never produce a decode
    let mut false_decodes = 0;
    for s in 0..40 {
        let got = run(Period::S30, Submode::A, 30.0, &[], 1000 + s);
        false_decodes += got.len();
    }
    assert_eq!(
        false_decodes, 0,
        "{false_decodes} false decodes in 40 noise-only periods"
    );
}

#[test]
fn decodes_two_signals_at_different_frequencies() {
    let got = run(
        Period::S30,
        Submode::A,
        30.0,
        &[
            ("CQ W1BAW FN42", 800.0, 1.0, 13.0),
            ("K1ABC W1BAW -05", 1300.0, 1.0, 13.0),
        ],
        5,
    );
    assert!(
        got.contains(&payload("CQ W1BAW FN42")),
        "first missing; {} decodes",
        got.len()
    );
    assert!(
        got.contains(&payload("K1ABC W1BAW -05")),
        "second missing; {} decodes",
        got.len()
    );
}

#[test]
fn tolerates_a_timing_offset_off_the_subframe_grid() {
    // start between sub-frames (sub-frame = 0.1 s for 30 s); still decodes
    let got = run(
        Period::S30,
        Submode::A,
        30.0,
        &[("CQ W1BAW FN42", 1000.0, 1.05, 14.0)],
        6,
    );
    assert!(
        got.contains(&payload("CQ W1BAW FN42")),
        "got {} decodes",
        got.len()
    );
}

/// Decode rate versus SNR, printed with `--nocapture`. Not an assertion of
/// absolute sensitivity (this is a stand-in code, not Q65's QRA), only a
/// sanity curve that it works well above threshold and falls off below.
#[test]
fn decode_rate_vs_snr() {
    println!("Q65-30A decode rate vs SNR (synthetic, our own code; 30 trials each):");
    let mut prev_ok = false;
    for &snr in &[-12.0, -15.0, -18.0, -21.0, -24.0, -27.0, -30.0] {
        let mut ok = 0;
        let trials = 30;
        for s in 0..trials {
            let got = run(
                Period::S30,
                Submode::A,
                30.0,
                &[("CQ W1BAW FN42", 1000.0, 1.0, snr)],
                7000 + s,
            );
            if got.contains(&payload("CQ W1BAW FN42")) {
                ok += 1;
            }
        }
        println!("  {snr:6.1} dB : {ok:2}/{trials}");
        if ok >= trials * 9 / 10 {
            prev_ok = true;
        }
    }
    assert!(prev_ok, "never reached 90% decode even at high SNR");
}
