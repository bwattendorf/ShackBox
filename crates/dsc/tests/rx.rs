//! The DSC receiver on synthetic audio from the test-only transmitter.
mod common;

use common::*;
use dsc::demod::Channel;
use dsc::message::Call;
use dsc::rx::Receiver;

/// Decode a whole buffer, returning every call reported.
fn decode(ch: Channel, rate: u32, center: u32, audio: &[i16]) -> Vec<Call> {
    let mut rx = Receiver::new(ch, rate, center).unwrap();
    let mut calls = Vec::new();
    for blk in audio.chunks(160) {
        rx.push(blk, &mut |c| calls.push(c));
    }
    calls
}

/// Transmit `content` with `f`, add noise if asked, decode.
fn round_trip(content: &[u8], f: &Fsk, snr: Option<f64>, seed: u64) -> Vec<Call> {
    let els = elements(content, 64);
    let mut a = f.audio(&els, 0.2);
    if let Some(snr) = snr {
        let bw = f.ch.shift_hz() as f64 * 3.0;
        add_noise(&mut a, f.amp, snr, bw, f.rate, seed);
    }
    decode(f.ch, f.rate, f.center as u32, &to_i16(&a))
}

#[test]
fn mf_individual_round_trip_each_rate() {
    for &rate in &[8000u32, 12_000, 16_000] {
        let f = Fsk::mf(rate);
        let calls = round_trip(&individual_routine(), &f, None, 1);
        assert_eq!(calls.len(), 1, "rate {rate}");
        let c = &calls[0];
        assert_eq!(c.format, dsc::message::FMT_INDIVIDUAL);
        assert!(c.ecc_ok);
        assert_eq!(c.address.unwrap().nine(), [3, 1, 6, 1, 2, 3, 4, 5, 6]);
        assert_eq!(c.self_id.unwrap().nine(), [3, 3, 8, 6, 5, 4, 3, 2, 1]);
        assert_eq!(c.telecommand1, Some(109));
    }
}

#[test]
fn mf_distress_round_trip() {
    let f = Fsk::mf(12_000);
    let calls = round_trip(&distress(), &f, None, 2);
    assert_eq!(calls.len(), 1);
    let c = &calls[0];
    assert!(c.is_distress());
    assert_eq!(c.self_id.unwrap().nine(), [3, 3, 8, 6, 5, 4, 3, 2, 1]);
    assert_eq!(c.nature, Some(105));
    let p = c.position.unwrap();
    assert!(p.have && p.quadrant == 1 && p.lat_deg == 41 && p.lon_deg == 70);
    assert_eq!(c.time.unwrap().hour, 13);
}

#[test]
fn vhf_individual_round_trip_each_rate() {
    for &rate in &[8000u32, 12_000, 16_000] {
        let f = Fsk::vhf(rate);
        let calls = round_trip(&individual_routine(), &f, None, 3);
        assert_eq!(calls.len(), 1, "rate {rate}");
        assert_eq!(
            calls[0].address.unwrap().nine(),
            [3, 1, 6, 1, 2, 3, 4, 5, 6]
        );
    }
}

#[test]
fn vhf_distress_round_trip() {
    let f = Fsk::vhf(12_000);
    let calls = round_trip(&distress(), &f, None, 4);
    assert_eq!(calls.len(), 1);
    assert!(calls[0].is_distress());
    assert_eq!(calls[0].nature, Some(105));
}

#[test]
fn mistuned_within_afc_still_decodes() {
    for off in [-40.0, -20.0, 20.0, 40.0] {
        let mut f = Fsk::mf(12_000);
        f.offset = off;
        let calls = round_trip(&individual_routine(), &f, None, 5);
        assert_eq!(calls.len(), 1, "offset {off}");
        assert_eq!(
            calls[0].self_id.unwrap().nine(),
            [3, 3, 8, 6, 5, 4, 3, 2, 1]
        );
    }
}

#[test]
fn a_slightly_off_clock_still_decodes() {
    for clk in [0.997, 1.003] {
        let mut f = Fsk::mf(12_000);
        f.clock = clk;
        let calls = round_trip(&individual_routine(), &f, None, 6);
        assert_eq!(calls.len(), 1, "clock {clk}");
    }
}

#[test]
fn noise_alone_decodes_nothing() {
    for &ch in &[Channel::Mf, Channel::Vhf] {
        let rate = 12_000u32;
        let bw = ch.shift_hz() as f64 * 3.0;
        for seed in 0..40u64 {
            // Pure Gaussian noise, no signal.
            let mut a = vec![0.0f64; rate as usize * 2];
            add_noise(&mut a, 8000.0, -3.0, bw, rate, seed.wrapping_add(777));
            let calls = decode(ch, rate, 1700, &to_i16(&a));
            assert!(
                calls.is_empty(),
                "{ch:?} seed {seed}: {} false call(s)",
                calls.len()
            );
        }
    }
}

/// Measure the decode rate against SNR for a channel and print it; assert
/// it decodes reliably at a strong SNR and the error check never lets a
/// wrong call through.
fn snr_sweep(ch: Channel, label: &str, strong_snr: f64, strong_min: usize) {
    let rate = 12_000u32;
    let bw = ch.shift_hz() as f64 * 3.0;
    let content = individual_routine();
    let want_self = [3u8, 3, 8, 6, 5, 4, 3, 2, 1];
    println!("DSC {label} decode rate vs SNR (in {bw:.0} Hz), 40 trials each:");
    let f = if ch == Channel::Mf {
        Fsk::mf(rate)
    } else {
        Fsk::vhf(rate)
    };
    for &snr in &[20.0, 16.0, 12.0, 10.0, 8.0, 6.0, 4.0, 2.0, 0.0] {
        let trials = 40;
        let mut ok = 0;
        let mut wrong = 0;
        for seed in 0..trials {
            let calls = round_trip(&content, &f, Some(snr), seed * 131 + 1);
            for c in &calls {
                if c.format == dsc::message::FMT_INDIVIDUAL
                    && c.self_id.map(|m| m.nine()) == Some(want_self)
                {
                    ok += 1;
                } else {
                    wrong += 1;
                }
            }
        }
        println!("  {snr:5.1} dB: {ok:2}/{trials} correct, {wrong} wrong");
        // The error check must never pass a wrong call.
        assert_eq!(wrong, 0, "{label} {snr} dB: a wrong call passed the check");
        if (snr - strong_snr).abs() < 0.01 {
            assert!(
                ok >= strong_min,
                "{label} at {snr} dB: only {ok}/{trials} correct"
            );
        }
    }
}

#[test]
fn mf_snr_sweep() {
    // MF/HF, 100 Bd: decode essentially every time at a strong SNR.
    snr_sweep(Channel::Mf, "MF/HF", 20.0, 38);
}

#[test]
fn vhf_snr_sweep() {
    // VHF, 1200 Bd: a short element, so it needs a stronger SNR.
    snr_sweep(Channel::Vhf, "VHF", 20.0, 34);
}
