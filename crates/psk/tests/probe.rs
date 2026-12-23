//! Measurements used to choose the squelch (run with --ignored): the
//! highest quality reading noise alone reaches, and the readings of weak
//! signals. Not checks.
mod common;
use common::*;
#[test]
#[ignore]
fn probe_noise_quality() {
    for mode in [psk::Mode::Psk31, psk::Mode::Psk63, psk::Mode::Psk125] {
        let mut worst: f32 = 0.0;
        let mut qw: f32 = 0.0;
        let minutes: u64 = std::env::var("PSKMIN")
            .ok()
            .and_then(|v| v.parse().ok())
            .unwrap_or(6);
        for seed in 1..=minutes {
            let mut x = vec![0.0; 12_000 * 60];
            add_noise(&mut x, 12_000.0, 6000.0, -10.0, seed);
            let a = to_i16(&x);
            let mut rx = psk::rx::Receiver::new(mode, 12_000, 1500).unwrap();
            for c in a.chunks(64) {
                rx.push(c);
                worst = worst.max(rx.quality());
                qw = qw.max(rx.quick());
            }
        }
        println!("{mode:?} max noise quality {worst:.3} quick {qw:.3}");
    }
}
#[test]
#[ignore]
fn probe_signal_quality() {
    for (mode, snrs) in [
        (psk::Mode::Psk31, [-12.0, -11.0, -10.0, -9.0]),
        (psk::Mode::Psk125, [-6.0, -5.0, -4.0, -3.0]),
    ] {
        for snr in snrs {
            let b = bits(&TEXT.repeat(2), 48, 0);
            let mut x = synth(
                &b,
                mode.baud() as f64,
                12_000.0,
                1500.0,
                3000.0,
                0.0,
                (0.0, 0.0),
            );
            add_noise(&mut x, 12_000.0, 3000.0, snr, 7);
            let a = to_i16(&x);
            let mut rx = psk::rx::Receiver::new(mode, 12_000, 1500).unwrap();
            let (mut s, mut n, mut lo) = (0.0, 0, 1.0f32);
            for (i, c) in a.chunks(64).enumerate() {
                rx.push(c);
                if i * 64 > a.len() / 4 {
                    s += rx.quality();
                    n += 1;
                    lo = lo.min(rx.quality());
                }
            }
            println!("{mode:?} {snr}: mean q {:.3} min {:.3}", s / n as f32, lo);
        }
    }
}
#[test]
#[ignore]
fn probe_acquisition() {
    for mode in [psk::Mode::Psk31, psk::Mode::Psk63, psk::Mode::Psk125] {
        for off in [0.0, 15.0, 30.0, 50.0] {
            let b = bits("", 400, 0);
            let x = synth(
                &b,
                mode.baud() as f64,
                12_000.0,
                1500.0 + off,
                6000.0,
                0.0,
                (0.0, 0.0),
            );
            let a = to_i16(&x);
            let mut rx = psk::rx::Receiver::new(mode, 12_000, 1500).unwrap();
            let per = psk::Mode::symbol_samples(mode, 12_000).unwrap() as usize;
            let mut when = None;
            for (i, c) in a.chunks(per).enumerate() {
                rx.push(c);
                if rx.open() && when.is_none() {
                    when = Some(i);
                }
            }
            println!(
                "{mode:?} {off} Hz: open after {when:?} symbols, afc {:.1}",
                rx.afc_hz()
            );
        }
    }
}
#[test]
#[ignore]
fn probe_sizes_and_speed() {
    println!(
        "Receiver {} bytes, Modulator {} bytes",
        std::mem::size_of::<psk::rx::Receiver>(),
        std::mem::size_of::<psk::modulator::Modulator>()
    );
    let x = vec![0i16; 12_000 * 60];
    for mode in [psk::Mode::Psk31, psk::Mode::Psk125] {
        let mut rx = psk::rx::Receiver::new(mode, 12_000, 1500).unwrap();
        let t = std::time::Instant::now();
        rx.push(&x);
        println!(
            "{mode:?}: 60 s of 12 kHz audio in {:?} on this PC",
            t.elapsed()
        );
    }
}
