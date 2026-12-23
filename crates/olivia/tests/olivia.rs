mod common;
use common::*;
use olivia::code::{encode_block, gray};
use olivia::{Mode, BLOCK};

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

/// The tone in each symbol of clean audio is the one the block code
/// asks for, at the frequency the mode description gives: checked by a
/// direct DFT over the middle symbol of each burst, independently of the
/// receiver.
#[test]
fn transmitted_tones_follow_the_code() {
    for (mode, centre) in [
        (Mode::O8_500, 1500u32),
        (Mode::O32_1000, 1500),
        (Mode::O4_250, 1200),
    ] {
        let text = "Olivia!";
        let a = tx(mode, text, 48_000, centre, 10_000);
        let n = mode.symbol_samples(48_000).unwrap() as usize;
        let bits = mode.bits();
        let mut want = Vec::new();
        let mut chars: Vec<u8> = text.bytes().collect();
        while !chars.len().is_multiple_of(bits) {
            chars.push(0);
        }
        for blk in chars.chunks(bits) {
            let mut t = [0u8; BLOCK];
            assert!(encode_block(blk, bits, &mut t));
            want.extend_from_slice(&t);
        }
        assert_eq!(a.len(), (want.len() + 1) * n);
        for (j, &w) in want.iter().enumerate() {
            // burst j spans [j n, (j + 2) n): its peak is the middle symbol
            let seg = &a[j * n + n / 2..j * n + 3 * n / 2];
            let mut best = (0usize, 0.0f64);
            for k in 0..mode.tones() {
                let f = mode.tone_hz(centre as f32, k) as f64;
                let (mut re, mut im) = (0.0, 0.0);
                for (i, &v) in seg.iter().enumerate() {
                    let ph =
                        2.0 * std::f64::consts::PI * f * ((j * n + n / 2 + i) as f64) / 48_000.0;
                    re += v * ph.cos();
                    im += v * ph.sin();
                }
                let e = re * re + im * im;
                if e > best.1 {
                    best = (k, e);
                }
            }
            assert_eq!(best.0, w as usize, "{mode:?} symbol {j}");
        }
        // Gray code: neighbouring values differ in one bit
        assert_eq!(gray(3) ^ gray(4), 0b100);
    }
}

#[test]
fn clean_round_trip_every_mode() {
    for (mode, centre) in all_modes() {
        let a = framed(
            &to_12k(&tx(mode, TEXT, 48_000, centre, 8000), 48_000.0, 0.0),
            mode,
        );
        let mut a = a;
        add_noise(&mut a, 8000.0 * 8000.0 / 2.0, 30.0, 7);
        let mut rx = receiver(mode, centre);
        let got = decode(&mut rx, &to_i16(&a));
        assert_eq!(got, TEXT, "{mode:?}");
        let s = rx.stats();
        let blocks = (TEXT.len() + 1).div_ceil(mode.bits()) as u32; // LF sent as CR LF
        assert_eq!(s.blocks, blocks, "{mode:?}");
        assert!(rx.quality() > 0.8, "{mode:?} quality {}", rx.quality());
        assert!(rx.offset_hz().abs() < mode.baud() / 4.0 + 0.01);
    }
}

#[test]
fn frequency_offsets_within_two_spacings() {
    // The transmitter is put off the receiver's centre.
    for (mode, off) in [
        (Mode::O8_500, 90i32),
        (Mode::O8_500, -80),
        (Mode::O32_1000, 50),
        (Mode::O32_1000, -45),
        (Mode::O8_250, -55),
        (Mode::O16_500, 37),
    ] {
        let centre = 1500;
        let sig = to_12k(
            &tx(mode, TEXT, 48_000, (centre as i32 + off) as u32, 8000),
            48_000.0,
            0.0,
        );
        let ps = power(&sig);
        let mut a = framed(&sig, mode);
        add_noise(&mut a, ps, 0.0, 3);
        let mut rx = receiver(mode, centre);
        let got = decode(&mut rx, &to_i16(&a));
        assert_eq!(got, TEXT, "{mode:?} {off} Hz");
        let q = mode.baud() / 4.0;
        // reported in quarter spacings, to within one step
        assert!(
            (rx.offset_hz() - off as f32).abs() <= q + 0.01,
            "{mode:?} {off}: {}",
            rx.offset_hz()
        );
    }
}

#[test]
fn sample_clock_error() {
    // A long text so the error builds up over many blocks; the tracking
    // must follow it.
    let text: String = TEXT.repeat(2);
    for mode in [Mode::O8_500, Mode::O32_1000, Mode::O4_250] {
        for clock in [-0.005, -0.002, 0.002, 0.005] {
            let sig = to_12k(&tx(mode, &text, 48_000, 1500, 8000), 48_000.0, clock);
            let ps = power(&sig);
            let mut a = framed(&sig, mode);
            add_noise(&mut a, ps, 0.0, 5);
            let mut rx = receiver(mode, 1500);
            let got = decode(&mut rx, &to_i16(&a));
            assert_eq!(got, text, "{mode:?} clock {clock}");
            // misses only after the end of the text (at most the two that
            // end the lock)
            assert!(rx.stats().misses <= 2, "{mode:?} {clock}: {:?}", rx.stats());
        }
    }
}

#[test]
fn transmitter_rates_8k_and_48k_and_12k() {
    let mode = Mode::O16_500;
    for rate in [8000u32, 12_000, 16_000, 24_000, 48_000] {
        let sig = to_12k(&tx(mode, TEXT, rate, 1500, 8000), rate as f64, 0.0);
        let mut rx = receiver(mode, 1500);
        assert_eq!(
            decode(&mut rx, &to_i16(&framed(&sig, mode))),
            TEXT,
            "{rate}"
        );
    }
}

#[test]
fn starting_mid_transmission() {
    let text: String = TEXT.repeat(2);
    for (mode, frac) in [
        (Mode::O8_500, 0.37),
        (Mode::O32_1000, 0.52),
        (Mode::O8_250, 0.211),
    ] {
        let sig = to_12k(&tx(mode, &text, 48_000, 1500, 8000), 48_000.0, 0.0);
        let ps = power(&sig);
        let cut = (sig.len() as f64 * frac) as usize;
        let mut a = framed(&sig[cut..], mode);
        add_noise(&mut a, ps, -4.0, 9);
        let mut rx = receiver(mode, 1500);
        let got = decode(&mut rx, &to_i16(&a));
        // At least everything from the first whole block after the cut
        // (a block missing only a few symbols may decode too), and only
        // the end of the text.
        let sent = text.replace('\n', "\r\n");
        let n = mode.symbol_samples(12_000).unwrap() as usize;
        let first_block = cut.div_ceil(64 * n);
        let from = first_block * mode.bits();
        let want: String = sent[from..].replace("\r\n", "\n");
        assert!(
            got.len() >= want.len() && text.ends_with(&got),
            "{mode:?} cut at {frac}: {got:?}"
        );
    }
}

/// Character error rate against SNR in 3000 Hz (one 90-character text
/// per point). Printed; the assertions hold the levels measured when this
/// was written with a margin of about 2 dB.
#[test]
fn noise_sweep() {
    let modes = [
        Mode::O8_500,
        Mode::O16_500,
        Mode::O32_1000,
        Mode::O8_250,
        Mode::O4_250,
    ];
    for mode in modes {
        let sig = to_12k(&tx(mode, TEXT, 48_000, 1500, 8000), 48_000.0, 0.0);
        let ps = power(&sig);
        let mut line = format!("{:>2}/{:<4}", mode.tones(), mode.bandwidth());
        for (k, snr) in [-6.0, -8.0, -10.0, -12.0, -13.0, -14.0, -15.0, -16.0]
            .into_iter()
            .enumerate()
        {
            let mut total = 0.0;
            for seed in 0..2u64 {
                let mut a = framed(&sig, mode);
                add_noise(&mut a, ps, snr, 100 + seed * 7 + k as u64);
                let mut rx = receiver(mode, 1500);
                let got = decode(&mut rx, &to_i16(&a));
                let c = cer(TEXT, &got);
                total += c;
                if snr >= -8.0 {
                    assert!(c < 0.02, "{mode:?} at {snr} dB: CER {c} {got:?}");
                }
            }
            line += &format!(" {snr}:{:.3}", total / 2.0);
        }
        eprintln!("{line}");
    }
}

#[test]
fn noise_alone_prints_nothing() {
    let modes = [
        (Mode::O8_500, 1500u32),
        (Mode::O32_1000, 1500),
        (Mode::O8_250, 1500),
        (Mode::O4_250, 1500),
        (Mode::new(2, 125).unwrap(), 1000),
        (Mode::O32_2000, 1800),
    ];
    for (i, (mode, centre)) in modes.into_iter().enumerate() {
        let mut rx = receiver(mode, centre);
        let mut n = Noise::new(1000 + i as u64);
        let mut buf = vec![0i16; 12_000];
        let mut text = Vec::new();
        for _ in 0..300 {
            for v in buf.iter_mut() {
                *v = (3000.0 * n.g()).round() as i16;
            }
            rx.push(&buf);
            let mut b = [0u8; 64];
            let k = rx.read(&mut b);
            text.extend_from_slice(&b[..k]);
        }
        eprintln!(
            "{mode:?}: 5 min of noise, {} blocks, {:?}",
            rx.stats().blocks,
            String::from_utf8_lossy(&text)
        );
        assert_eq!(rx.stats().blocks, 0, "{mode:?}");
        assert!(text.is_empty());
        assert!(!rx.locked());
    }
}

#[test]
fn two_transmissions_in_a_row_with_a_gap() {
    let mode = Mode::O8_500;
    let a1 = to_12k(
        &tx(mode, "FIRST OVER K\n", 48_000, 1500, 8000),
        48_000.0,
        0.0,
    );
    let a2 = to_12k(
        &tx(mode, "SECOND OVER SK\n", 48_000, 1520, 8000),
        48_000.0,
        0.0,
    );
    let mut a = framed(&a1, mode);
    a.extend_from_slice(&silence(3.3));
    a.extend_from_slice(&a2);
    a.extend(silence(4.0));
    let ps = power(&a1);
    add_noise(&mut a, ps, -3.0, 21);
    let mut rx = receiver(mode, 1500);
    assert_eq!(
        decode(&mut rx, &to_i16(&a)),
        "FIRST OVER K\nSECOND OVER SK\n"
    );
}
