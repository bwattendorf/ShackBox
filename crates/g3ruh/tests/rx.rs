mod common;
use common::*;
use g3ruh::rx::Receiver;
use g3ruh::slicer::{Config, Slicer};

fn frames(seed: u64, n: usize, len: usize) -> Vec<Vec<u8>> {
    let mut rng = Rng::new(seed);
    (0..n).map(|_| frame(&mut rng, len)).collect()
}

fn run(fm: &Fm, sent: &[Vec<u8>]) -> (usize, Receiver) {
    let audio = fm.audio(&hdlc_bits(sent, 40));
    let mut rx = Receiver::new(fm.rate).unwrap();
    let got = decode(&mut rx, &audio);
    for g in &got {
        assert!(sent.contains(g), "a frame that was not sent came out");
    }
    (got.len(), rx)
}

#[test]
fn refuses_bad_settings() {
    assert!(Receiver::new(22050).is_none());
    assert!(Receiver::new(24000).is_some());
    assert!(Slicer::new(Config {
        rate: 20000,
        ..Config::g3ruh(48000)
    })
    .is_none());
    assert!(Slicer::new(Config {
        kp: 0.5,
        ..Config::g3ruh(48000)
    })
    .is_none());
    assert!(Slicer::new(Config {
        baud: 0,
        ..Config::g3ruh(48000)
    })
    .is_none());
}

#[test]
fn clean_at_every_rate() {
    let sent = frames(1, 6, 100);
    for rate in [24000, 38400, 48000, 96000] {
        let (n, rx) = run(&Fm::new(rate), &sent);
        assert_eq!(n, 6, "rate {rate}");
        assert_eq!(rx.counts().frames, 6);
    }
}

#[test]
fn either_polarity() {
    let sent = frames(2, 4, 60);
    let mut fm = Fm::new(48000);
    fm.invert = true;
    assert_eq!(run(&fm, &sent).0, 4);
}

#[test]
fn frequency_error_shows_as_dc_and_is_removed() {
    let sent = frames(3, 4, 60);
    for dc in [-1500.0, -600.0, 800.0, 1500.0] {
        let mut fm = Fm::new(48000);
        fm.dc_hz = dc;
        let (n, rx) = run(&fm, &sent);
        assert_eq!(n, 4, "dc {dc}");
        let got = rx.slicer().dc() as f64 / 5.0;
        // The DC average sees the trailing silence too; check it moved.
        assert!(got * dc > 0.0, "dc {dc} measured {got}");
    }
}

#[test]
fn bit_clock_errors() {
    let sent = frames(4, 6, 200);
    for ppm in [-3000.0, -1000.0, 1000.0, 3000.0] {
        for rate in [24000, 48000] {
            let mut fm = Fm::new(rate);
            fm.ppm = ppm;
            let (n, rx) = run(&fm, &sent);
            assert_eq!(n, 6, "ppm {ppm} rate {rate}");
            let est = rx.slicer().clock_ppm() as f64;
            // Positive correction: the sender is slow (a negative ppm here).
            assert!((est + ppm).abs() < 300.0, "ppm {ppm} measured {est}");
        }
    }
}

#[test]
fn narrower_transmit_filter() {
    // A transmitter with a tighter filter (more inter-symbol interference).
    let sent = frames(5, 4, 100);
    for lp in [0.5, 0.65, 0.8] {
        let mut fm = Fm::new(48000);
        fm.lp = lp;
        let (n, rx) = run(&fm, &sent);
        assert_eq!(n, 4, "lp {lp}: eye {}", rx.slicer().eye());
    }
}

#[test]
fn data_carrier_detect() {
    let sent = frames(9, 3, 200);
    for rate in [24000u32, 48000] {
        let mut fm = Fm::new(rate);
        fm.lead = 0.0;
        fm.snr = Some(20.0);
        let audio = fm.audio(&hdlc_bits(&sent, 40));
        let mut rx = Receiver::new(rate).unwrap();
        rx.push(&audio[..audio.len() / 2]);
        assert!(rx.slicer().dcd(), "rate {rate}: eye {}", rx.slicer().eye());
        let mut rng = Rng::new(3);
        let x: Vec<i16> = (0..rate / 5)
            .map(|_| (rng.gauss() * 4000.0) as i16)
            .collect();
        rx.push(&x);
        assert!(
            !rx.slicer().dcd(),
            "rate {rate}: eye {} on noise",
            rx.slicer().eye()
        );
    }
}

#[test]
fn noise_alone_gives_no_frames() {
    let mut rng = Rng::new(5);
    for rate in [24000u32, 48000] {
        let mut rx = Receiver::new(rate).unwrap();
        let x: Vec<i16> = (0..rate * 20)
            .map(|_| (rng.gauss() * 4000.0) as i16)
            .collect();
        assert!(decode(&mut rx, &x).is_empty());
        assert!(!rx.slicer().dcd());
    }
}

#[test]
fn full_queue_counts_drops() {
    let sent = frames(6, 6, 30);
    let audio = Fm::new(48000).audio(&hdlc_bits(&sent, 40));
    let mut rx = Receiver::new(48000).unwrap();
    rx.push(&audio);
    assert_eq!(rx.frames_waiting(), g3ruh::rx::QUEUE);
    assert_eq!(rx.counts().dropped, 2);
    let mut b = [0u8; 400];
    for f in sent.iter().take(4) {
        let n = rx.read_frame(&mut b).unwrap();
        assert_eq!(&b[..n], &f[..]);
    }
    assert!(rx.read_frame(&mut b).is_none());
}

#[test]
fn sizes_are_bounded() {
    let r = std::mem::size_of::<Receiver>();
    let s = std::mem::size_of::<Slicer>();
    println!("Receiver {r} bytes, Slicer {s} bytes");
    assert!(r < 4096 && s < 512, "{r} {s}");
}

/// Frames intact against discriminator SNR (in half the bit rate); run
/// with --nocapture for the table.
#[test]
fn noise_sweep() {
    let sent = frames(8, 20, 100);
    let mut table = Vec::new();
    for rate in [24000u32, 48000] {
        for db in [8.0, 10.0, 12.0, 14.0, 16.0] {
            let mut ok = 0;
            for seed in 0..3 {
                let mut fm = Fm::new(rate);
                fm.snr = Some(db);
                fm.seed = 10 + seed;
                fm.ppm = 400.0;
                fm.dc_hz = 300.0;
                ok += run(&fm, &sent).0;
            }
            println!(
                "{rate} Hz, SNR {db:4.1} dB: {ok} of 60 frames ({:.0}%)",
                ok as f64 / 0.6
            );
            table.push((rate, db, ok));
        }
    }
    let at = |r: u32, d: f64| table.iter().find(|t| t.0 == r && t.1 == d).unwrap().2;
    assert!(at(48000, 16.0) >= 57, "{}", at(48000, 16.0));
    assert!(at(24000, 16.0) >= 54, "{}", at(24000, 16.0));
}
