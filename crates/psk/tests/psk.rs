mod common;
use common::*;
use psk::modulator::Modulator;
use psk::rx::Receiver;
use psk::{varicode, Mode};

const MODES: [Mode; 3] = [Mode::Psk31, Mode::Psk63, Mode::Psk125];

#[test]
fn varicode_structure() {
    // Every code starts and ends with 1, has no "00", is unique, and the
    // set is all 88 valid patterns of 1..=9 bits plus 40 of 10 bits.
    let mut seen = std::collections::HashSet::new();
    let mut by_len = [0usize; 11];
    for (i, &c) in varicode::TABLE.iter().enumerate() {
        let n = varicode::bits(c);
        assert!((1..=10).contains(&n), "{i}");
        assert_eq!(c & 1, 1, "{i} ends with 1");
        let s = format!("{c:b}");
        assert!(!s.contains("00"), "{i}: {s}");
        assert!(seen.insert(c), "{i} duplicate");
        by_len[n as usize] += 1;
        assert_eq!(varicode::decode(c), Some(i as u8));
    }
    // valid patterns of length n: Fibonacci F(n-1) with F(0)=F(1)=1
    let mut f = [1usize, 1, 2, 3, 5, 8, 13, 21, 34, 55];
    f[0] = 1;
    for n in 1..=9 {
        assert_eq!(by_len[n], f[n - 1], "length {n}");
    }
    assert_eq!(by_len[10], 40);
    // A few well-known codes from the published table.
    assert_eq!(varicode::TABLE[b' ' as usize], 0b1);
    assert_eq!(varicode::TABLE[b'e' as usize], 0b11);
    assert_eq!(varicode::TABLE[b't' as usize], 0b101);
    assert_eq!(varicode::TABLE[b'\n' as usize], 0b11101);
    assert_eq!(varicode::TABLE[b'\r' as usize], 0b11111);
    assert_eq!(varicode::encode(200), None);
}

#[test]
fn varicode_bit_decoder() {
    let mut d = varicode::Decoder::new();
    let mut out = Vec::new();
    for b in bits("Hello, World 73\n", 5, 0) {
        if let Some(c) = d.push(b) {
            out.push(c);
        }
    }
    assert_eq!(out, b"Hello, World 73\n");
    // Junk: a run of 1s longer than any code prints nothing.
    let mut d = varicode::Decoder::new();
    for _ in 0..20 {
        assert_eq!(d.push(true), None);
    }
    assert_eq!(d.push(false), None);
    assert_eq!(d.push(false), None);
    // 0b1101101 then 00 is 'T'... but not after junk: fresh run works.
    for b in [true, true, false, true, true, false, true, false, false] {
        if let Some(c) = d.push(b) {
            assert_eq!(c, b'T');
        }
    }
}

fn mod_audio(mode: Mode, rate: u32, f: u32, text: &str) -> Vec<i16> {
    let mut m = Modulator::new(mode, rate, f, 8000).unwrap();
    assert_eq!(m.send(text.as_bytes()), text.len());
    m.start();
    m.finish();
    let mut a = vec![0i16; rate as usize / 2];
    let mut buf = [0i16; 333];
    loop {
        let n = m.fill(&mut buf);
        a.extend_from_slice(&buf[..n]);
        if n < buf.len() {
            break;
        }
    }
    assert!(!m.active());
    a.extend(vec![0i16; rate as usize / 2]);
    a
}

#[test]
fn modulator_round_trip_every_mode_and_rate() {
    for mode in MODES {
        for rate in [8000u32, 12_000, 16_000, 24_000, 48_000] {
            let text = format!("{TEXT}\nline two\n");
            let a = mod_audio(mode, rate, 1500, &text);
            let mut rx = Receiver::new(mode, rate, 1500).unwrap();
            let got = decode(&mut rx, &a);
            // LF goes out as CR LF and comes back as LF.
            assert!(got.contains(&text), "{mode:?} {rate}: {got:?}");
            assert_eq!(rx.stats().bad_codes, 0, "{mode:?} {rate}");
        }
    }
}

#[test]
fn modulator_timing_and_shape() {
    // PSK31 at 8000: 256 samples a symbol. Length = half fade in +
    // preamble + data + tail + half fade out.
    let mut m = Modulator::new(Mode::Psk31, 8000, 1000, 10000).unwrap();
    m.send(b"e");
    m.start();
    m.finish();
    let mut a = Vec::new();
    while let Some(v) = m.next_sample() {
        a.push(v);
    }
    // 'e' = 11 then 00: 4 data symbols; preamble 48, tail 16.
    assert_eq!(a.len(), 128 + 48 * 256 + 4 * 256 + 16 * 256 + 128);
    assert!(a.iter().all(|&v| v.unsigned_abs() <= 10000));
    // It starts and ends quietly.
    assert!(a[..8].iter().all(|&v| v.abs() < 1000));
    assert!(a[a.len() - 8..].iter().all(|&v| v.abs() < 1000));
    // Phase continuity / no clicks: sample-to-sample change never beyond
    // what a 1000 Hz full-scale sine does (2 pi f / rate * peak).
    let lim = (2.0 * std::f64::consts::PI * 1000.0 / 8000.0 * 10000.0 * 1.05) as i32;
    for w in a.windows(2) {
        assert!((w[1] as i32 - w[0] as i32).abs() <= lim);
    }
    // LF goes out as CR LF; refused settings.
    assert!(Modulator::new(Mode::Psk31, 11_025, 1000, 1).is_none());
    assert!(Modulator::new(Mode::Psk31, 8000, 50, 1).is_none());
    assert!(Modulator::new(Mode::Psk31, 8000, 3900, 1).is_none());
}

/// Power (relative) of `a` at frequency `f` by a windowed DFT bin.
fn power_at(a: &[f64], rate: f64, f: f64) -> f64 {
    let n = a.len();
    let (mut re, mut im) = (0.0, 0.0);
    for (i, &v) in a.iter().enumerate() {
        let w = 0.5 - 0.5 * (2.0 * std::f64::consts::PI * i as f64 / n as f64).cos();
        let ph = 2.0 * std::f64::consts::PI * f * i as f64 / rate;
        re += v * w * ph.cos();
        im += v * w * ph.sin();
    }
    re * re + im * im
}

#[test]
fn spectrum_stays_narrow() {
    // Random text: the power more than 4 baud from the carrier is at least
    // 40 dB below the peak (cosine shaping: no splatter).
    let text =
        "the five boxing wizards jump quickly 0123456789 PACK MY BOX WITH FIVE DOZEN LIQUOR JUGS";
    for mode in MODES {
        let a = mod_audio(mode, 12_000, 1500, text);
        let x: Vec<f64> = a[6000..a.len() - 6000].iter().map(|&v| v as f64).collect();
        let b = mode.baud() as f64;
        let mut peak: f64 = 0.0;
        let mut k = -1.0;
        while k <= 1.0 {
            peak = peak.max(power_at(&x, 12_000.0, 1500.0 + k * b));
            k += 0.125;
        }
        for &off in &[4.0, 5.0, 6.0, 8.0, 12.0] {
            for s in [-1.0, 1.0] {
                let p = power_at(&x, 12_000.0, 1500.0 + s * off * b);
                let db = 10.0 * (p / peak).log10();
                assert!(db < -40.0, "{mode:?} at {off} baud: {db:.1} dB");
            }
        }
    }
}

#[test]
fn clean_independent_signal_all_modes() {
    for mode in MODES {
        let b = bits(TEXT, 40, 20);
        let x = synth(
            &b,
            mode.baud() as f64,
            12_000.0,
            1200.0,
            6000.0,
            0.0,
            (0.7, 0.5),
        );
        let mut rx = Receiver::new(mode, 12_000, 1200).unwrap();
        let got = decode(&mut rx, &to_i16(&x));
        assert!(got.contains(TEXT), "{mode:?}: {got:?}");
    }
}

#[test]
fn frequency_offset_within_50_hz() {
    for mode in MODES {
        for off in [-50.0, -35.0, -20.0, -7.0, 7.0, 20.0, 35.0, 50.0] {
            let b = bits(TEXT, 64, 20);
            let x = synth(
                &b,
                mode.baud() as f64,
                12_000.0,
                1500.0 + off,
                6000.0,
                0.0,
                (0.3, 0.3),
            );
            let mut rx = Receiver::new(mode, 12_000, 1500).unwrap();
            let got = decode(&mut rx, &to_i16(&x));
            assert!(got.contains(&TEXT[4..]), "{mode:?} {off} Hz: {got:?}");
            assert!(
                (rx.afc_hz() as f64 - off).abs() < 2.0,
                "{mode:?} {off}: afc {}",
                rx.afc_hz()
            );
        }
    }
}

#[test]
fn clock_error() {
    // The transmitter's clock off by up to 0.5 % either way.
    for mode in MODES {
        for clock in [-0.005, -0.001, 0.001, 0.005] {
            let b = bits(TEXT, 40, 20);
            let x = synth(
                &b,
                mode.baud() as f64,
                12_000.0,
                1000.0,
                6000.0,
                clock,
                (0.3, 0.3),
            );
            let mut rx = Receiver::new(mode, 12_000, 1000).unwrap();
            let got = decode(&mut rx, &to_i16(&x));
            assert!(got.contains(TEXT), "{mode:?} clock {clock}: {got:?}");
        }
    }
}

#[test]
fn noise_alone_prints_nothing() {
    for mode in MODES {
        for seed in 1..=10u64 {
            let mut x = vec![0.0; 12_000 * 60];
            add_noise(&mut x, 12_000.0, 6000.0, -10.0, seed);
            let mut rx = Receiver::new(mode, 12_000, 1500).unwrap();
            let got = decode(&mut rx, &to_i16(&x));
            assert!(got.is_empty(), "{mode:?} seed {seed}: {got:?}");
        }
    }
}

#[test]
fn strong_carrier_alone_prints_nothing() {
    let x = synth(
        &vec![true; 400],
        31.25,
        12_000.0,
        1500.0,
        8000.0,
        0.0,
        (0.2, 0.2),
    );
    let mut rx = Receiver::new(Mode::Psk31, 12_000, 1500).unwrap();
    assert!(decode(&mut rx, &to_i16(&x)).is_empty());
}

/// Character error rate at each SNR (2500 Hz), averaged over a few runs.
fn sweep(mode: Mode, snrs: &[f64]) -> Vec<(f64, f64)> {
    let mut r = Vec::new();
    for &snr in snrs {
        let mut tot = 0.0;
        let runs = 4;
        for seed in 0..runs {
            // A lead-in copy gives the receiver time to lock; the CER is
            // measured on the two copies after it (the end of the output).
            let body = TEXT.repeat(2);
            let text = format!("{TEXT}{body}");
            let b = bits(&text, 48, 20);
            let mut x = synth(
                &b,
                mode.baud() as f64,
                12_000.0,
                1500.0,
                3000.0,
                0.0,
                (0.3, 0.3),
            );
            add_noise(&mut x, 12_000.0, 3000.0, snr, 100 + seed as u64);
            let mut rx = Receiver::new(mode, 12_000, 1500).unwrap();
            if let Ok(v) = std::env::var("PSKSQ") {
                rx.set_squelch(v.parse().unwrap());
            }
            let got = decode(&mut rx, &to_i16(&x));
            if std::env::var("PSKDBG").is_ok() {
                println!("{snr} {got:?}");
            }
            let tail: String = got
                .chars()
                .rev()
                .take(body.len())
                .collect::<Vec<_>>()
                .into_iter()
                .rev()
                .collect();
            tot += cer(&body, &tail).min(1.0);
        }
        r.push((snr, tot / runs as f64));
    }
    r
}

#[test]
fn noise_sweep() {
    // Report and guard: each mode copies well 3 dB above where its symbol
    // rate makes it a little harder (PSK63 = PSK31 + 3 dB, PSK125 + 6 dB).
    let cases = [
        (
            Mode::Psk31,
            [-14.0, -13.0, -12.0, -11.0, -10.0, -9.0, -8.0],
            -9.0,
        ),
        (
            Mode::Psk63,
            [-11.0, -10.0, -9.0, -8.0, -7.0, -6.0, -5.0],
            -5.0,
        ),
        (
            Mode::Psk125,
            [-8.0, -7.0, -6.0, -5.0, -4.0, -3.0, -2.0],
            -2.0,
        ),
    ];
    for (mode, snrs, good) in cases {
        let r = sweep(mode, &snrs);
        for (snr, c) in &r {
            println!(
                "{mode:?} SNR {snr:+.0} dB in 2500 Hz: CER {:.2} %",
                c * 100.0
            );
        }
        let at_good = r.iter().find(|p| p.0 == good).unwrap().1;
        assert!(at_good < 0.02, "{mode:?} at {good} dB: CER {at_good}");
        // Monotonic enough: the best SNR is no worse than the worst.
        assert!(r.last().unwrap().1 <= r[0].1 + 1e-9);
    }
}

#[test]
fn queue_limits_and_refusals() {
    let mut m = Modulator::new(Mode::Psk31, 12_000, 1000, 1000).unwrap();
    let big = [b'a'; 300];
    assert_eq!(m.send(&big), psk::modulator::QUEUE);
    assert_eq!(m.send(b"x"), 0);
    assert!(!m.active());
    m.start();
    assert!(m.active());
    m.clear();
    m.finish();
    let mut buf = [0i16; 1000];
    let mut n = 0;
    while m.fill(&mut buf) == buf.len() {
        n += 1;
        assert!(n < 1000, "never ends");
    }
    assert!(!m.active());
    // Bytes above 127 go out as '?'; stop() ends at once.
    let mut m = Modulator::new(Mode::Psk63, 12_000, 1000, 1000).unwrap();
    m.send(&[0xE9]);
    m.start();
    m.stop();
    assert_eq!(m.next_sample(), None);
    assert!(!m.set_freq(20));
    assert!(m.set_freq(1500));
    let mut r = Receiver::new(Mode::Psk31, 12_000, 1000).unwrap();
    assert!(!r.retune(50));
    assert!(r.retune(2000));
    assert!(Receiver::new(Mode::Psk31, 11_025, 1000).is_none());
    assert!(Receiver::new(Mode::Psk31, 8000, 3900).is_none());
}

#[test]
fn non_ascii_goes_out_as_question_mark() {
    let mut m = Modulator::new(Mode::Psk31, 12_000, 1000, 8000).unwrap();
    m.send(&[b'A', 0xE9, b'B']);
    m.start();
    m.finish();
    let mut a = vec![0i16; 6000];
    while let Some(v) = m.next_sample() {
        a.push(v);
    }
    a.extend(vec![0i16; 6000]);
    let mut rx = Receiver::new(Mode::Psk31, 12_000, 1000).unwrap();
    assert_eq!(decode(&mut rx, &a), "A?B");
}

#[test]
fn unread_text_is_counted_not_overwritten() {
    let text = "ABCDEFGHIJ".repeat(24) + "abcdefghij";
    assert!(text.len() <= psk::modulator::QUEUE);
    // Twice the text in one push, read once: the ring keeps the first OUT.
    let mut a = mod_audio(Mode::Psk125, 12_000, 1000, &text);
    a.extend(mod_audio(Mode::Psk125, 12_000, 1000, &text));
    let text = text.repeat(2);
    let mut rx = Receiver::new(Mode::Psk125, 12_000, 1000).unwrap();
    rx.push(&a);
    let mut out = [0u8; 400];
    let n = rx.read(&mut out);
    assert_eq!(n, psk::rx::OUT);
    assert_eq!(&out[..n], &text.as_bytes()[..n]);
    assert_eq!(rx.stats().lost as usize, text.len() - n);
}
