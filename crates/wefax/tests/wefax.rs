//! WEFAX: the encoder's audio read back by the receiver, clean, under noise,
//! tuned off, with a wrong sample clock, at every line rate and both IOCs;
//! start and stop; noise alone; a cut transmission. Encoder and receiver
//! are both ours, built from the published figures (docs/PROVENANCE.md):
//! these tests show they agree with each other and with those figures, not
//! that a real station's chart would be read.
mod common;
use common::*;
use wefax::{ioc_width, Decoder, Encoder, Picture, TxConfig, MAX_WIDTH};

fn rx(cfg: &TxConfig) -> Decoder {
    let mut d = Decoder::new();
    assert!(d.set_lpm(cfg.lpm));
    d
}

fn check_complete(g: &Got, lines: u32, width: usize) {
    assert_eq!(
        g.lines.len() as u32,
        lines,
        "every line, and no stop-tone line"
    );
    for (i, (y, l)) in g.lines.iter().enumerate() {
        assert_eq!(*y as usize, i, "lines in order from 0");
        assert_eq!(l.len(), width);
    }
    assert_eq!((g.ends, g.lost), (1, 0));
}

#[test]
fn clean_round_trip_ioc_576() {
    let cfg = TxConfig::new(576, 120, 300);
    let mut d = rx(&cfg);
    let g = decode_with(&mut d, &encode(cfg));
    assert_eq!(g.starts, vec![576]);
    assert_eq!(cfg.width(), 1810, "pi x 576");
    check_complete(&g, 300, 1810);
    let e = grey_error(&g, 1810, 300);
    assert!(e < 1.0, "mean grey error {e}");
    assert!(!d.busy());
    // The margin the station sends is the start of every line.
    for (_, l) in &g.lines {
        let m: f64 = l[3..80].iter().map(|&v| f64::from(v)).sum::<f64>() / 77.0;
        assert!(m > 250.0, "white margin at the line start: {m}");
    }
}

#[test]
fn clean_round_trip_ioc_288() {
    let cfg = TxConfig::new(288, 120, 300);
    let mut d = rx(&cfg);
    let g = decode_with(&mut d, &encode(cfg));
    assert_eq!(g.starts, vec![288], "675 Hz start tone means IOC 288");
    assert_eq!(cfg.width(), ioc_width(288));
    assert_eq!(d.width(), ioc_width(288));
    check_complete(&g, 300, ioc_width(288));
    let e = grey_error(&g, ioc_width(288), 300);
    assert!(e < 1.0, "mean grey error {e}");
}

#[test]
fn every_line_rate() {
    for lpm in [60, 90, 240] {
        let cfg = TxConfig::new(576, lpm, 200);
        let mut d = rx(&cfg);
        let g = decode_with(&mut d, &encode(cfg));
        check_complete(&g, 200, 1810);
        let e = grey_error(&g, 1810, 200);
        assert!(e < 2.0, "{lpm} LPM: mean grey error {e}");
        assert!(slant(&g, 1810).abs() < 2.0, "{lpm} LPM: no slant");
    }
    // The wrong line rate does not give a chart that looks right.
    let cfg = TxConfig::new(576, 90, 100);
    let g = decode(&encode(cfg));
    assert!(grey_error(&g, 1810, 100) > 10.0 || g.lines.len() != 100);
}

#[test]
fn line_rates_outside_the_range_are_refused() {
    let mut d = Decoder::new();
    assert!(!d.set_lpm(59) && !d.set_lpm(241));
    assert_eq!(d.lpm(), 120);
    let mut e = Encoder::new();
    let mut cfg = TxConfig::new(576, 300, 10);
    assert!(!e.start(cfg));
    cfg.lpm = 120;
    cfg.ioc = 352;
    assert!(!e.start(cfg), "no start tone for that IOC");
    assert!(!e.busy());
}

#[test]
fn noise_makes_it_grainier_not_broken() {
    let cfg = TxConfig::new(576, 120, 200);
    let clean = encode(cfg);
    let mut last = 0.0;
    for snr in [30.0, 20.0, 15.0, 10.0] {
        let g = decode_with(&mut rx(&cfg), &add_noise(&clean, snr, 11));
        assert_eq!(g.starts, vec![576], "{snr} dB");
        check_complete(&g, 200, 1810);
        let e = grey_error(&g, 1810, 200);
        assert!(
            e > last,
            "{snr} dB: error {e} should grow as the SNR falls (was {last})"
        );
        last = e;
        if snr >= 20.0 {
            assert!(e < 12.0, "{snr} dB: error {e}");
            assert!(slant(&g, 1810).abs() < 3.0, "{snr} dB: slant");
        }
        // Still a picture: better than the best flat grey guess (the
        // chart's median everywhere scores about 36).
        assert!(e < 34.0, "{snr} dB: error {e}");
    }
}

#[test]
fn tuning_offset_is_measured_and_removed() {
    let cfg = TxConfig::new(576, 120, 150);
    let clean = encode(cfg);
    for off in [-150.0, -60.0, 80.0, 150.0] {
        let mut d = rx(&cfg);
        let g = decode_with(&mut d, &shift(&clean, off));
        check_complete(&g, 150, 1810);
        assert!(
            (f64::from(d.tuning_hz()) - off).abs() <= 3.0,
            "{off} Hz: measured {}",
            d.tuning_hz()
        );
        let e = grey_error(&g, 1810, 150);
        assert!(e < 1.5, "{off} Hz: error {e}");
    }
}

#[test]
fn a_wrong_shift_is_corrected_by_the_setting() {
    // A station with +-425 Hz.
    let mut cfg = TxConfig::new(576, 120, 100);
    cfg.shift_hz = 850.0;
    let x = encode(cfg);
    let mut d = rx(&cfg);
    let wrong = grey_error(&decode_with(&mut d, &x), 1810, 100);
    assert!(d.set_shift(850));
    let g = decode_with(&mut d, &x);
    check_complete(&g, 100, 1810);
    let right = grey_error(&g, 1810, 100);
    assert!(
        right < 1.0 && right * 3.0 < wrong,
        "850 Hz shift: {right} set, {wrong} not"
    );
    assert!(!d.set_shift(50) && !d.set_shift(2000));
}

#[test]
fn slant_from_a_wrong_clock_is_measured_and_corrected() {
    for ppm in [-300.0, -100.0, 100.0, 300.0] {
        let mut cfg = TxConfig::new(576, 120, 300);
        cfg.rate = 12_000.0 * (1.0 + ppm * 1e-6);
        let x = encode(cfg);
        // Uncorrected, the bar leans by the clock error times the samples.
        let mut off = rx(&cfg);
        off.set_auto_slant(false);
        let g = decode_with(&mut off, &x);
        assert_eq!(g.ends, 1);
        let expect = ppm * 1e-6 * 300.0 * 1810.0;
        let before = slant(&g, 1810);
        assert!(
            (before - expect).abs() < 0.2 * expect.abs() + 2.0,
            "{ppm} ppm uncorrected: slant {before}, expected about {expect}"
        );
        // Measured on the phasing lines.
        let mut on = rx(&cfg);
        let g = decode_with(&mut on, &x);
        check_complete(&g, 300, 1810);
        let after = slant(&g, 1810);
        assert!(
            (f64::from(on.slant_ppm()) - ppm).abs() < 10.0,
            "{ppm} ppm: measured {}",
            on.slant_ppm()
        );
        assert!(
            after.abs() < 2.0 && after.abs() * 10.0 < before.abs(),
            "{ppm} ppm: slant {before} -> {after}"
        );
        assert!(grey_error(&g, 1810, 300) < 1.0);
        // Or given by the caller.
        let mut given = rx(&cfg);
        given.set_auto_slant(false);
        assert!(given.set_clock_ppm(ppm as i32));
        let g = decode_with(&mut given, &x);
        assert!(slant(&g, 1810).abs() < 2.0, "{ppm} ppm given");
    }
    let mut d = Decoder::new();
    assert!(!d.set_clock_ppm(5000));
}

#[test]
fn slant_is_corrected_under_noise() {
    let mut cfg = TxConfig::new(576, 120, 300);
    cfg.rate = 12_000.0 * (1.0 + 200e-6);
    let x = add_noise(&encode(cfg), 15.0, 5);
    let mut d = rx(&cfg);
    let g = decode_with(&mut d, &x);
    check_complete(&g, 300, 1810);
    assert!(
        (f64::from(d.slant_ppm()) - 200.0).abs() < 15.0,
        "measured {}",
        d.slant_ppm()
    );
    assert!(
        slant(&g, 1810).abs() < 5.0,
        "slant {} (108 px uncorrected)",
        slant(&g, 1810)
    );
}

#[test]
fn the_stop_tone_ends_the_chart_without_junk_lines() {
    for lpm in [60, 240] {
        let cfg = TxConfig::new(576, lpm, 60);
        let x = encode(cfg);
        let g = decode_with(&mut rx(&cfg), &x);
        check_complete(&g, 60, 1810);
        // The last line is the chart's last line, not stop tone.
        let last = Got {
            lines: vec![g.lines[59].clone()],
            ..Got::default()
        };
        assert!(
            grey_error(&last, 1810, 60) < 2.0,
            "{lpm} LPM: the last line is picture"
        );
        // End comes during the stop tone, not after the black.
        let stop_at = (cfg.start_s + f64::from(lpm / 2 + 60) * 60.0 / f64::from(lpm)) * 12_000.0;
        let end_at = g.end_at.unwrap_or(0) as f64;
        assert!(
            end_at > stop_at && end_at < stop_at + cfg.stop_s * 12_000.0,
            "{lpm}: End at {end_at}, stop {stop_at}"
        );
    }
}

#[test]
fn two_charts_in_a_row() {
    let a = TxConfig::new(576, 120, 50);
    let b = TxConfig::new(288, 120, 40);
    let mut x = encode(a);
    x.extend(noise(24_000, 300.0, 2));
    x.extend(encode(b));
    let mut d = rx(&a);
    let g = decode_with(&mut d, &x);
    assert_eq!(g.starts, vec![576, 288]);
    assert_eq!((g.ends, g.lost), (2, 0));
    assert_eq!(g.lines.len(), 90);
    assert_eq!(g.lines[50].0, 0, "the second chart starts again at line 0");
    assert_eq!(g.lines[50].1.len(), ioc_width(288));
}

#[test]
fn a_chosen_width() {
    let cfg = TxConfig::new(576, 120, 60);
    let mut d = rx(&cfg);
    d.set_width(900);
    let g = decode_with(&mut d, &encode(cfg));
    check_complete(&g, 60, 900);
    // The bar sits at the same share of the line.
    let p = g.lines.iter().map(|(_, l)| bar_pos(l, 900)).sum::<f64>() / 60.0;
    let q = bar_pos(&encode_line_reference(), 1810) / 1810.0 * 900.0;
    assert!((p - q).abs() < 2.0, "bar at {p} of 900, {q} expected");
    d.set_width(5000);
    let g = decode_with(&mut d, &encode(cfg));
    assert_eq!(g.lines[0].1.len(), MAX_WIDTH);
}

/// The chart's line 0 as sent (with the margin), at 1810 pixels.
fn encode_line_reference() -> Vec<u8> {
    let mut c = Chart { w: 1810, h: 60 };
    let mut l = vec![0u8; 1810];
    c.line(0, &mut l);
    l
}

#[test]
fn noise_alone_starts_nothing() {
    for (sd, seed) in [(30.0, 1), (1000.0, 2), (8000.0, 3), (25_000.0, 4)] {
        let mut d = Decoder::new();
        let g = decode_with(&mut d, &noise(12_000 * 180, sd, seed));
        assert!(
            g.starts.is_empty() && g.lines.is_empty(),
            "noise {sd}: {:?}",
            g.starts
        );
        assert!(!d.busy());
    }
    // Silence and a steady carrier.
    let mut d = Decoder::new();
    let g = decode_with(&mut d, &vec![0i16; 12_000 * 30]);
    assert!(g.starts.is_empty());
    let carrier: Vec<i16> = (0..12_000 * 30)
        .map(|i| (10_000.0 * (std::f64::consts::TAU * 1900.0 * i as f64 / 12_000.0).sin()) as i16)
        .collect();
    let g = decode_with(&mut d, &carrier);
    assert!(g.starts.is_empty());
}

#[test]
fn a_cut_transmission_ends_as_lost() {
    let cfg = TxConfig::new(576, 120, 300);
    let x = encode(cfg);
    // 150 picture lines in: start tone, 60 phasing lines, 150 lines.
    let cut = ((5.0 + 210.0 * 0.5) * 12_000.0) as usize;
    for (what, tail) in [
        ("silence", vec![0i16; 12_000 * 10]),
        ("noise", noise(12_000 * 10, 3000.0, 9)),
    ] {
        let mut y = x[..cut].to_vec();
        y.extend(&tail);
        let mut d = rx(&cfg);
        let g = decode_with(&mut d, &y);
        assert_eq!((g.ends, g.lost), (0, 1), "{what}");
        assert!(
            (148..=150).contains(&g.lines.len()),
            "{what}: {} lines",
            g.lines.len()
        );
        let e = grey_error(&g, 1810, 300);
        assert!(e < 1.0, "{what}: lines before the cut are good ({e})");
        let lost_after = g.end_at.unwrap_or(0) as f64 / 12_000.0 - cut as f64 / 12_000.0;
        assert!(
            (2.5..=4.0).contains(&lost_after),
            "{what}: Lost {lost_after} s after the cut"
        );
        assert!(!d.busy());
    }
    // Cut during phasing: Lost, no lines.
    let cut = ((5.0 + 20.0 * 0.5) * 12_000.0) as usize;
    let mut y = x[..cut].to_vec();
    y.extend(vec![0i16; 12_000 * 10]);
    let g = decode(&y);
    assert_eq!((g.starts.len(), g.lines.len(), g.lost), (1, 0, 1));
}

/// A chart of random pixels: as busy as a signal gets.
struct Busy(Rng);
impl Picture for Busy {
    fn line(&mut self, _y: usize, grey: &mut [u8]) {
        for g in grey.iter_mut() {
            *g = if self.0.next() < 0.5 { 0 } else { 255 };
        }
    }
}

#[test]
fn a_busy_chart_at_low_snr_is_not_taken_for_a_lost_signal() {
    let cfg = TxConfig::new(576, 120, 200);
    let mut e = Encoder::new();
    assert!(e.start(cfg));
    let mut p = Busy(Rng(4));
    let mut x = Vec::new();
    while let Some(s) = e.next_sample(&mut p) {
        x.push(s);
    }
    for snr in [30.0, 10.0] {
        let g = decode_with(&mut rx(&cfg), &add_noise(&x, snr, 1));
        assert_eq!((g.lines.len(), g.ends, g.lost), (200, 1, 0), "{snr} dB");
    }
}

#[test]
fn a_start_tone_without_phasing_gives_up() {
    let mut cfg = TxConfig::new(576, 120, 0);
    cfg.phasing_lines = 1;
    cfg.stop_s = 0.0;
    cfg.black_s = 0.0;
    let mut x = encode(cfg);
    x.extend(noise(12_000 * 100, 2000.0, 3));
    let mut d = Decoder::new();
    let g = decode_with(&mut d, &x);
    assert_eq!(
        (g.starts.len(), g.lines.len(), g.ends, g.lost),
        (1, 0, 0, 1)
    );
    assert!(!d.busy());
}

#[test]
fn a_short_phasing_is_enough() {
    let mut cfg = TxConfig::new(576, 120, 100);
    cfg.phasing_lines = 10;
    let g = decode_with(&mut rx(&cfg), &encode(cfg));
    check_complete(&g, 100, 1810);
    assert!(grey_error(&g, 1810, 100) < 1.0);
}

#[test]
fn reset_drops_a_chart_in_progress() {
    let cfg = TxConfig::new(576, 120, 100);
    let x = encode(cfg);
    let mut d = rx(&cfg);
    let half = x.len() / 2;
    let g = decode_with(&mut d, &x[..half]);
    assert!(d.busy() && d.in_picture() && !g.lines.is_empty());
    d.reset();
    assert!(!d.busy());
    let g = decode_with(&mut d, &x[half..]);
    assert!(
        g.lines.is_empty() && g.ends == 0,
        "nothing more from the cut chart"
    );
    assert_eq!(d.ioc(), 576);
}

#[test]
fn near_the_noise_floor_the_chart_keeps_its_shape() {
    // At 6 dB in 3 kHz the grey is mostly noise, but the start, the line
    // timing and the stop are still found.
    let cfg = TxConfig::new(576, 120, 200);
    let g = decode_with(&mut rx(&cfg), &add_noise(&encode(cfg), 6.0, 2));
    check_complete(&g, 200, 1810);
}

/// Black for the first `black` lines, then dark grey (50).
struct DarkTop {
    black: usize,
}
impl Picture for DarkTop {
    fn line(&mut self, y: usize, grey: &mut [u8]) {
        grey.fill(if y < self.black { 0 } else { 50 });
    }
}

#[test]
fn black_lines_right_after_phasing_read_as_phasing() {
    // A known limit: a picture line that is white margin then black looks
    // exactly like a phasing line, so black lines at the top of a chart are
    // not handed over and the first line given is the first one that is
    // not black. Dark grey is enough to tell them apart.
    let cfg = TxConfig::new(576, 120, 100);
    let mut e = Encoder::new();
    assert!(e.start(cfg));
    let mut p = DarkTop { black: 20 };
    let mut x = Vec::new();
    while let Some(s) = e.next_sample(&mut p) {
        x.push(s);
    }
    let g = decode_with(&mut rx(&cfg), &x);
    assert_eq!((g.ends, g.lost), (1, 0));
    assert_eq!(
        g.lines.len(),
        80,
        "the 20 black lines are taken for phasing"
    );
    let mid: f64 = g.lines[0].1[900..1000]
        .iter()
        .map(|&v| f64::from(v))
        .sum::<f64>()
        / 100.0;
    assert!(
        (mid - 50.0).abs() < 3.0,
        "the first line given is dark grey: {mid}"
    );
}
