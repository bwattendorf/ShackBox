//! Full-chain tests for the WWV/WWVH receiver on synthetic AM audio built
//! by an independent encoder (the frame layout typed here straight from the
//! NIST SP 432 second-by-second table, not shared with the decoder's own
//! field constants, so the two agree only if both are right).
//!
//! No real WWV recording was available: everything here is synthetic.

use wwv::code::doy_to_date;
use wwv::{Decode, Receiver};

#[path = "rx_common.rs"]
mod common;
use common::{symbols, Rng, HOLE, MARK, ONE, ZERO};

/// One minute of WWV AM audio from the 60 symbols: a 100 Hz subcarrier
/// present during each second's burst (30 ms hole, then 170/470/770 ms),
/// amplitude `amp`, plus Gaussian noise of standard deviation `sd`.
fn minute_audio(syms: &[u8; 60], rate: u32, amp: f64, sd: f64, rng: &mut Rng) -> Vec<i16> {
    let r = rate as f64;
    let mut out = Vec::with_capacity(rate as usize * 60);
    let mut ph = 0.0f64;
    for (sec, &sym) in syms.iter().enumerate() {
        let burst_ms = match sym {
            HOLE => 0.0,
            ZERO => 170.0,
            ONE => 470.0,
            MARK => 770.0,
            _ => 0.0,
        };
        let on_start = (0.030 * r) as usize;
        let on_end = on_start + ((burst_ms / 1000.0) * r) as usize;
        let _ = sec;
        for n in 0..rate as usize {
            let mut v = sd * rng.gauss();
            if n >= on_start && n < on_end {
                ph += 2.0 * core::f64::consts::PI * 100.0 / r;
                v += amp * ph.sin();
            } else {
                // keep phase advancing so bursts are phase-continuous enough
                ph += 2.0 * core::f64::consts::PI * 100.0 / r;
            }
            out.push(v.clamp(-32768.0, 32767.0) as i16);
        }
    }
    out
}

/// Run `minutes` of audio for one time (advancing the minute each frame)
/// through a receiver and collect the decodes.
fn run(rate: u32, amp: f64, sd: f64, minutes: u16, seed: u64) -> Vec<Decode> {
    let mut rx = Receiver::new(rate).unwrap();
    let mut rng = Rng(seed);
    let mut decodes = Vec::new();
    // Start 20:08 so a few minutes stay inside the hour (20:08..20:12).
    let (yy, doy) = (26u16, 359u16);
    for m in 0..minutes {
        let minute = 8 + m;
        let syms = symbols(yy, doy, 20, minute, false, true, false, true, 2);
        let audio = minute_audio(&syms, rate, amp, sd, &mut rng);
        // Push in 20 ms pieces, as the firmware would.
        let step = (rate / 50) as usize;
        for c in audio.chunks(step) {
            rx.push(c, |d| decodes.push(d));
        }
    }
    decodes
}

#[test]
fn clean_signal_decodes_time_date_and_flags() {
    // A strong subcarrier, light noise.
    let decodes = run(12_000, 4000.0, 300.0, 3, 1);
    assert!(!decodes.is_empty(), "a clean signal should decode");
    let d = decodes.last().unwrap();
    assert_eq!(d.tc.year, 2026);
    assert_eq!(d.tc.day_of_year, 359);
    assert_eq!((d.tc.month, d.tc.day), doy_to_date(2026, 359).unwrap());
    assert_eq!(d.tc.hour, 20);
    assert!((8..=11).contains(&d.tc.minute));
    assert!(d.tc.dst2 && !d.tc.dst1);
    assert!(d.tc.ut1_positive);
    assert_eq!(d.tc.ut1_dsec, 2);
    assert!(
        d.tc.confidence >= 90,
        "clean frame confidence {}",
        d.tc.confidence
    );
    // since_ref_ms is about one minute (the frame takes ~59 s to arrive).
    assert!(
        (50_000..=61_000).contains(&d.since_ref_ms),
        "since_ref_ms {}",
        d.since_ref_ms
    );
}

#[test]
fn consecutive_frames_agree() {
    let decodes = run(12_000, 4000.0, 300.0, 4, 7);
    let best = decodes.iter().map(|d| d.agree).max().unwrap_or(0);
    assert!(best >= 2, "expected two agreeing frames, got agree={best}");
    // Minutes should advance by one between agreeing frames.
    let mins: Vec<u8> = decodes.iter().map(|d| d.tc.minute).collect();
    for w in mins.windows(2) {
        assert_eq!(w[1], w[0] + 1, "minutes {mins:?} should step by one");
    }
}

#[test]
fn different_rates_decode() {
    for &rate in &[8000u32, 16_000, 24_000] {
        let decodes = run(rate, 5000.0, 350.0, 3, 3);
        assert!(!decodes.is_empty(), "rate {rate} should decode");
        assert_eq!(decodes.last().unwrap().tc.day_of_year, 359);
    }
}

#[test]
fn noise_alone_never_decodes() {
    // amp = 0: no subcarrier at all, only noise. Several minutes, a few
    // seeds, must produce nothing (a wrong time is worse than no time).
    for seed in 0..6u64 {
        let mut rx = Receiver::new(12_000).unwrap();
        let mut rng = Rng(100 + seed);
        let mut got = 0;
        for _ in 0..4 {
            let syms = [0u8; 60]; // ignored, amp 0
            let audio = minute_audio(&syms, 12_000, 0.0, 400.0, &mut rng);
            for c in audio.chunks(240) {
                rx.push(c, |_d| got += 1);
            }
        }
        assert_eq!(got, 0, "noise alone decoded {got} frames (seed {seed})");
    }
}

#[test]
fn a_subcarrier_only_carrier_no_code_does_not_decode() {
    // A steady 100 Hz tone with no keying (every second "on"): there is a
    // signal but no hole and no markers, so nothing valid should come out.
    let mut rx = Receiver::new(12_000).unwrap();
    let mut rng = Rng(5);
    let mut got = 0;
    let syms = [MARK; 60]; // every second a full-length burst: no hole
    for _ in 0..4 {
        let audio = minute_audio(&syms, 12_000, 4000.0, 300.0, &mut rng);
        for c in audio.chunks(240) {
            rx.push(c, |_d| got += 1);
        }
    }
    assert_eq!(got, 0, "a carrier with no code decoded {got} frames");
}

#[test]
fn snr_sweep() {
    // Decode rate against subcarrier amplitude (noise sd fixed at 300).
    // Prints a table; asserts the trend: strong decodes, weak does not,
    // and nothing is ever decoded wrong (a decode must read day 359).
    let sd = 300.0;
    let mut summary = Vec::new();
    for &amp in &[
        3000.0f64, 1500.0, 800.0, 400.0, 200.0, 100.0, 50.0, 20.0, 5.0,
    ] {
        let mut ok = 0;
        let trials = 6;
        for seed in 0..trials {
            let decodes = run(12_000, amp, sd, 3, 1000 + seed);
            for d in &decodes {
                // Any decode must be correct: never a wrong date.
                assert_eq!(
                    d.tc.day_of_year, 359,
                    "wrong decode at amp {amp}: doy {}",
                    d.tc.day_of_year
                );
            }
            if !decodes.is_empty() {
                ok += 1;
            }
        }
        let ratio20 = 20.0 * (amp / sd).log10();
        summary.push((amp, ok, trials, ratio20));
        println!("amp {amp:6.0} (subcarrier/noise {ratio20:5.1} dB): decoded {ok}/{trials}");
    }
    // Strongest amplitude always decodes; the weakest (100, ~ -9.5 dB)
    // should essentially never (its bursts sink into the noise).
    assert_eq!(
        summary[0].1, summary[0].2,
        "strong signal must always decode"
    );
    assert!(
        summary.last().unwrap().1 <= 1,
        "the weakest signal should rarely or never decode"
    );
}
