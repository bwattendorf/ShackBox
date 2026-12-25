mod common;
use bpsk1200::rx::Receiver;
use bpsk1200::scramble::{Descrambler, NrziDecoder, NrziEncoder, Scrambler};
use common::*;

fn frames(seed: u64, n: usize, len: usize) -> Vec<Vec<u8>> {
    let mut rng = Rng::new(seed);
    (0..n).map(|_| frame(&mut rng, len)).collect()
}

/// Frames sent, frames got back intact (in order, no extras allowed).
fn run(sig: &Sig, sent: &[Vec<u8>]) -> (usize, Receiver) {
    let bits = hdlc_bits(sent, 40);
    let audio = sig.audio(&bits);
    let mut rx = Receiver::new(sig.rate, sig.centre as u32, sig.scrambled).unwrap();
    let got = decode(&mut rx, &audio);
    for g in &got {
        assert!(sent.contains(g), "a frame that was not sent came out");
    }
    (got.len(), rx)
}

#[test]
fn scrambler_round_trip_and_self_sync() {
    let mut rng = Rng::new(5);
    let bits: Vec<u8> = (0..2000).map(|_| (rng.next() & 1) as u8).collect();
    let mut s = Scrambler::new();
    let tx: Vec<u8> = bits.iter().map(|&b| s.push(b)).collect();
    // A descrambler started late (wrong state) is right after 17 bits.
    let mut d = Descrambler::new();
    for _ in 0..5 {
        d.push(1);
    }
    let rx: Vec<u8> = tx[100..].iter().map(|&b| d.push(b)).collect();
    assert_eq!(&rx[17..], &bits[117..]);
    // All ones in gives a sequence with plenty of changes (scrambling).
    let mut s = Scrambler::new();
    s.push(0);
    let ones: Vec<u8> = (0..1000).map(|_| s.push(1)).collect();
    let changes = ones.windows(2).filter(|w| w[0] != w[1]).count();
    assert!(changes > 400, "{changes}");
}

#[test]
fn inverted_levels_give_the_same_bits() {
    let mut rng = Rng::new(9);
    let bits: Vec<u8> = (0..1000).map(|_| (rng.next() & 1) as u8).collect();
    let mut n = NrziEncoder::new();
    let mut s = Scrambler::new();
    let lv: Vec<u8> = bits.iter().map(|&b| s.push(n.push(b))).collect();
    for inv in [0u8, 1] {
        let mut d = Descrambler::new();
        let mut z = NrziDecoder::new();
        let out: Vec<u8> = lv.iter().map(|&l| z.push(d.push(l ^ inv))).collect();
        assert_eq!(&out[20..], &bits[20..], "inverted {inv}");
    }
}

#[test]
fn refuses_bad_settings() {
    assert!(Receiver::new(11025, 1500, true).is_none());
    assert!(Receiver::new(8000, 900, true).is_none());
    assert!(Receiver::new(8000, 2200, true).is_none());
    assert!(Receiver::new(8000, 2100, true).is_some());
    assert!(Receiver::new(48000, 1500, false).is_some());
}

#[test]
fn clean_every_rate_scrambled_and_not() {
    let sent = frames(1, 5, 60);
    for rate in [8000, 12000, 16000, 24000, 48000] {
        for scrambled in [true, false] {
            let mut sig = Sig::new(rate);
            sig.scrambled = scrambled;
            let (n, rx) = run(&sig, &sent);
            assert_eq!(n, sent.len(), "rate {rate} scrambled {scrambled}");
            assert!(rx.locked());
        }
    }
}

#[test]
fn both_phases_and_start_points() {
    let sent = frames(2, 3, 40);
    for k in 0..8 {
        let mut sig = Sig::new(12000);
        sig.start_phase = k as f64 * 0.8;
        sig.invert = k % 2 == 1;
        sig.lead = 0.05 + k as f64 * 0.000_11;
        assert_eq!(run(&sig, &sent).0, 3, "case {k}");
    }
}

#[test]
fn static_offsets() {
    // With the carrier at 1500 Hz the signal's lower sidebands reach 0 Hz
    // and fold over once it moves much below; at 2000 Hz there is room
    // for +-500 Hz.
    let sent = frames(3, 4, 60);
    for (centre, offs) in [
        (1500.0, &[-250.0, -100.0, 0.0, 150.0, 250.0][..]),
        (2000.0, &[-500.0, -300.0, 300.0, 500.0][..]),
    ] {
        for &off in offs {
            let mut sig = Sig::new(12000);
            sig.centre = centre;
            sig.offset = off;
            let (n, rx) = run(&sig, &sent);
            // The first frame may go while the carrier is pulled in.
            assert!(n >= 3, "centre {centre} offset {off}: {n}");
            let f = rx.offset_hz() as f64;
            assert!((f - off).abs() < 2.0, "offset {off} measured {f}");
        }
    }
}

#[test]
fn doppler_ramps() {
    // Frames back to back while the carrier moves about 560 Hz in all.
    for (rate, n) in [(50.0, 32), (100.0, 16), (200.0, 8), (-150.0, 11)] {
        let sent = frames(4, n, 30);
        let mut sig = Sig::new(24000);
        sig.centre = 2000.0;
        sig.offset = -280.0 * f64::signum(rate);
        sig.drift = rate;
        let (got, _) = run(&sig, &sent);
        assert!(got + 1 >= n, "drift {rate} Hz/s: {got} of {n}");
    }
}

#[test]
fn doppler_pass_shape() {
    // Residual Doppler shaped like a pass: 700 Hz swing, fastest 175 Hz/s
    // at the middle (350 / 2 s).
    let sent = frames(5, 24, 30);
    let mut sig = Sig::new(48000);
    sig.centre = 2000.0;
    sig.pass_hz = 350.0;
    sig.pass_tau = 2.0;
    let (n, _) = run(&sig, &sent);
    assert!(n >= 23, "{n} of 24");
}

#[test]
fn symbol_clock_errors() {
    let sent = frames(6, 6, 60);
    for ppm in [-2000.0, -500.0, 500.0, 2000.0] {
        let mut sig = Sig::new(16000);
        sig.ppm = ppm;
        assert_eq!(run(&sig, &sent).0, 6, "ppm {ppm}");
    }
}

#[test]
fn noise_alone_gives_no_frames() {
    let mut rng = Rng::new(77);
    for rate in [12000u32, 48000] {
        let mut rx = Receiver::new(rate, 1500, true).unwrap();
        let audio: Vec<i16> = (0..rate * 30)
            .map(|_| (rng.gauss() * 3000.0) as i16)
            .collect();
        assert!(decode(&mut rx, &audio).is_empty());
        assert_eq!(rx.counts().frames, 0);
    }
}

#[test]
fn full_queue_counts_drops() {
    let sent = frames(7, 6, 30);
    let bits = hdlc_bits(&sent, 40);
    let audio = Sig::new(12000).audio(&bits);
    let mut rx = Receiver::new(12000, 1500, true).unwrap();
    rx.push(&audio);
    assert_eq!(rx.frames_waiting(), bpsk1200::rx::QUEUE);
    assert_eq!(rx.counts().frames, 6);
    assert_eq!(rx.counts().dropped, 2);
    let mut b = [0u8; 400];
    for f in sent.iter().take(4) {
        let n = rx.read_frame(&mut b).unwrap();
        assert_eq!(&b[..n], &f[..]);
    }
    assert!(rx.read_frame(&mut b).is_none());
}

/// Frame success rate against Eb/N0 (printed; run with --nocapture).
#[test]
fn noise_sweep() {
    let sent = frames(8, 20, 40);
    let mut table = Vec::new();
    for db in [6.0, 7.0, 8.0, 9.0, 10.0, 12.0] {
        let mut ok = 0;
        for seed in 0..3 {
            let mut sig = Sig::new(12000);
            sig.ebn0 = Some(db);
            sig.seed = 100 + seed;
            sig.offset = 120.0;
            sig.drift = 30.0;
            ok += run(&sig, &sent).0;
        }
        println!(
            "Eb/N0 {db:4.1} dB: {ok} of 60 frames ({:.0}%)",
            ok as f64 / 0.6
        );
        table.push((db, ok));
    }
    let at = |d: f64| table.iter().find(|t| t.0 == d).unwrap().1;
    assert!(at(10.0) >= 54, "10 dB: {}", at(10.0));
    assert!(at(12.0) >= 58, "12 dB: {}", at(12.0));
}

#[test]
fn finds_the_carrier_again_after_a_fade() {
    // A burst, a second of noise only, then a burst 300 Hz away.
    let sent_a = frames(10, 3, 40);
    let sent_b = frames(11, 3, 40);
    let mut a = Sig::new(12000);
    a.centre = 2000.0;
    a.offset = -200.0;
    a.ebn0 = Some(15.0);
    let mut b = a;
    b.offset = 100.0;
    b.seed = 2;
    let mut audio = a.audio(&hdlc_bits(&sent_a, 40));
    let mut rng = Rng::new(3);
    let sigma = 0.3 * (12000.0f64 / (4.0 * 1200.0 * 10f64.powf(1.5))).sqrt();
    audio.extend((0..12000).map(|_| (rng.gauss() * sigma * 32767.0) as i16));
    audio.extend(b.audio(&hdlc_bits(&sent_b, 40)));
    let mut rx = Receiver::new(12000, 2000, true).unwrap();
    let mut got = Vec::new();
    let mut buf = [0u8; 400];
    let mut off_at_last = 0.0;
    for chunk in audio.chunks(480) {
        rx.push(chunk);
        while let Some(n) = rx.read_frame(&mut buf) {
            got.push(buf[..n].to_vec());
            off_at_last = rx.offset_hz();
        }
    }
    let a_ok = got.iter().filter(|g| sent_a.contains(g)).count();
    let b_ok = got.iter().filter(|g| sent_b.contains(g)).count();
    assert!(a_ok >= 2 && b_ok >= 2, "{a_ok} {b_ok} {:?}", rx.counts());
    assert!((off_at_last - 100.0).abs() < 3.0, "{off_at_last}");
}

#[test]
fn receiver_size_is_bounded() {
    let n = std::mem::size_of::<Receiver>();
    println!("Receiver {n} bytes");
    assert!(n < 8192, "{n}");
}

/// Processor load: how fast the receiver runs the 16 kHz feed the firmware
/// gives it (printed; a rough guide only, measured on the host's CPU, not
/// the radio's Cortex-A9, so the ratio there is lower). On the radio the
/// page shows the real figure (`us/s`, the decode time for a second of
/// audio). Run with --nocapture to see it.
#[test]
fn throughput() {
    let sent = frames(12, 40, 40);
    let mut sig = Sig::new(16000);
    sig.offset = 120.0;
    sig.drift = 30.0;
    let audio = sig.audio(&hdlc_bits(&sent, 40));
    let secs = audio.len() as f64 / 16000.0;
    let mut rx = Receiver::new(16000, 1500, true).unwrap();
    let reps = 5;
    let t = std::time::Instant::now();
    for _ in 0..reps {
        rx.reset();
        for chunk in audio.chunks(512) {
            rx.push(chunk);
        }
    }
    let per = t.elapsed().as_secs_f64() / reps as f64;
    println!(
        "16 kHz: {:.1} s of audio decoded in {:.1} ms ({:.0}x real time on the host, {:.0} us per 1 s of audio)",
        secs,
        per * 1000.0,
        secs / per,
        per / secs * 1e6
    );
    // It must run well faster than real time, or the radio has no chance.
    assert!(
        per < secs * 0.5,
        "too slow on the host: {per:.3}s for {secs:.1}s"
    );
}
