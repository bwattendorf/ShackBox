//! FM Hell: the transmitter's frequency samples, the receiver on discriminator
//! samples from our transmitter and from an independent synthesiser.
use hell::fm::{FmDecoder, FmModulator, DEFAULT_SHIFT_HZ, UNITS_PER_HZ};
use hell::font::{glyph, pixel};
use hell::{CELL_COLS, PIXEL_RATE, ROWS};

struct Rng(u64);
impl Rng {
    fn gauss(&mut self) -> f32 {
        let mut s = 0.0;
        for _ in 0..12 {
            self.0 = self
                .0
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            s += (self.0 >> 40) as f32 / (1u64 << 24) as f32;
        }
        s - 6.0
    }
}

fn pixels(text: &str) -> Vec<bool> {
    let mut v = Vec::new();
    for c in text.bytes() {
        let g = glyph(c).unwrap();
        for col in 0..CELL_COLS {
            for row in 0..ROWS {
                v.push(pixel(&g, col, row));
            }
        }
    }
    v
}

fn transmit(text: &str, shift: f32, centre: f32) -> Vec<i16> {
    let mut m = FmModulator::new();
    assert!(m.configure(shift, centre));
    assert_eq!(m.send(text.as_bytes()), text.len());
    m.start();
    std::iter::from_fn(|| m.next_sample()).collect()
}

/// What the radio's discriminator would give for a frequency track: units a Hz.
fn discriminator(q15: &[i16], offset_hz: f32, noise_hz: f32, seed: u64) -> Vec<i16> {
    let mut rng = Rng(seed);
    q15.iter()
        .map(|&q| {
            let hz = q as f32 * 4000.0 / 32768.0 + offset_hz + noise_hz * rng.gauss();
            (hz * UNITS_PER_HZ) as i16
        })
        .collect()
}

/// The fewest columns that differ from the text's picture, for each of the
/// seven slips (the first two columns are not compared: the receiver opens
/// after the first ink).
fn mismatches(disc: &[i16], text: &str, shift: f32, reverse: bool) -> Vec<usize> {
    let mut want: Vec<[u8; 7]> = Vec::new();
    for c in text.bytes() {
        let g = glyph(c).unwrap();
        for col in 0..CELL_COLS {
            let mut column = [0u8; 7];
            for r in 0..ROWS {
                column[ROWS - 1 - r] = if pixel(&g, col, r) { 255 } else { 0 };
            }
            want.push(column);
        }
    }
    want.drain(..2);
    (0..ROWS)
        .map(|slip| {
            let mut d = FmDecoder::new(shift, reverse);
            for _ in 0..slip {
                d.slip_one();
            }
            let mut cols: Vec<[u8; 7]> = Vec::new();
            for c in disc.chunks(211) {
                d.push(c, &mut |col| cols.push(*col));
            }
            let bin: Vec<[u8; 7]> = cols
                .iter()
                .map(|c| c.map(|v| if v > 127 { 255 } else { 0 }))
                .collect();
            (0..bin.len().saturating_sub(want.len()) + 1)
                .map(|o| {
                    (0..want.len())
                        .filter(|&i| bin.get(o + i) != Some(&want[i]))
                        .count()
                })
                .min()
                .unwrap_or(want.len())
        })
        .collect()
}

fn reads(m: &[usize]) -> usize {
    assert!(
        m.iter().filter(|&&x| x == 0).count() <= 1,
        "mismatches per slip: {m:?}"
    );
    m.iter().filter(|&&x| x == 0).count()
}

fn padded(x: Vec<i16>, lead: usize, tail: usize, level: i16) -> Vec<i16> {
    let mut v = vec![level; lead];
    v.extend(x);
    v.extend(vec![level; tail]);
    v
}

const TEXT: &str = "CQ DE W1BAW 73";

#[test]
fn the_transmitter_steps_between_two_frequencies_a_shift_apart_in_pixel_order() {
    let q = transmit("HELLO 73", DEFAULT_SHIFT_HZ, 0.0);
    let want = pixels("HELLO 73");
    let px = 24_000.0 / PIXEL_RATE;
    let hz = |i: usize| q[i] as f32 * 4000.0 / 32768.0;
    for (k, &on) in want.iter().enumerate() {
        // The end of each pixel, after the step has settled (about 1.5 ms of
        // smoothing against a pixel of 8 ms): within a few Hz of its frequency
        // when the previous pixel was the same, and on the right side of the
        // middle always.
        let i = ((k as f32 + 0.9) * px) as usize;
        let f = hz(i);
        if on {
            assert!(f > 0.0, "pixel {k} should be above the middle: {f}");
        } else {
            assert!(f < 0.0, "pixel {k} should be below the middle: {f}");
        }
        if k > 0 && want[k - 1] == on {
            let target = if on {
                DEFAULT_SHIFT_HZ / 2.0
            } else {
                -DEFAULT_SHIFT_HZ / 2.0
            };
            assert!((f - target).abs() < 5.0, "pixel {k}: {f} against {target}");
        }
    }
    // A whole number of pixels plus the tail, and nothing after the end.
    let expect = (want.len() as f32 + 4.0) * px;
    assert!(
        (q.len() as f32 - expect).abs() < 3.0 * px,
        "{} against {expect}",
        q.len()
    );
}

#[test]
fn configure_checks_its_limits_and_the_centre_moves_both_frequencies() {
    let mut m = FmModulator::new();
    assert!(!m.configure(10.0, 0.0));
    assert!(!m.configure(1500.0, 0.0));
    assert!(
        !m.configure(300.0, 3850.0),
        "the upper frequency would pass 3900 Hz"
    );
    assert!(m.configure(400.0, 1000.0));
    let q = transmit("E", 400.0, 1000.0);
    let hz: Vec<f32> = q.iter().map(|&v| v as f32 * 4000.0 / 32768.0).collect();
    let (lo, hi) = (
        hz.iter().cloned().fold(f32::MAX, f32::min),
        hz.iter().cloned().fold(f32::MIN, f32::max),
    );
    assert!(
        (hi - 1200.0).abs() < 8.0 && (lo - 800.0).abs() < 8.0,
        "{lo} .. {hi}"
    );
    // Not while sending.
    m.send(b"E");
    m.start();
    assert!(!m.configure(300.0, 0.0));
    m.abort();
    assert!(!m.busy());
}

#[test]
fn the_receiver_reads_what_our_transmitter_sends_and_what_an_independent_synth_makes() {
    let q = transmit(TEXT, DEFAULT_SHIFT_HZ, 0.0);
    let disc = padded(discriminator(&q, 0.0, 0.0, 1), 12_000, 12_000, 0);
    assert_eq!(reads(&mismatches(&disc, TEXT, DEFAULT_SHIFT_HZ, false)), 1);

    // Independent: the pixel stream straight from the font, a hard step in
    // frequency smoothed by a different filter (a 6-sample moving average).
    let px = 24_000.0 / PIXEL_RATE as f64;
    let n = (pixels(TEXT).len() as f64 * px) as usize;
    let p = pixels(TEXT);
    let raw: Vec<f32> = (0..n)
        .map(|i| {
            if p[(i as f64 / px) as usize] {
                150.0
            } else {
                -150.0
            }
        })
        .collect();
    let smooth: Vec<i16> = (0..n)
        .map(|i| {
            let a = i.saturating_sub(5);
            let m = raw[a..=i].iter().sum::<f32>() / (i - a + 1) as f32;
            (m * UNITS_PER_HZ) as i16
        })
        .collect();
    let disc = padded(smooth, 12_000, 12_000, -150 * 5);
    assert_eq!(reads(&mismatches(&disc, TEXT, DEFAULT_SHIFT_HZ, false)), 1);
}

#[test]
fn a_carrier_offset_noise_and_a_slow_sender_clock_do_not_break_it() {
    let q = transmit(TEXT, DEFAULT_SHIFT_HZ, 0.0);
    // The radio is 120 Hz off frequency, and there is discriminator noise.
    let disc = padded(discriminator(&q, 120.0, 40.0, 7), 12_000, 12_000, 120 * 5);
    assert_eq!(
        reads(&mismatches(&disc, TEXT, DEFAULT_SHIFT_HZ, false)),
        1,
        "offset and noise"
    );
    // The sender's clock 0.5% slow.
    let f = 1.005f64;
    let n = (q.len() as f64 * f) as usize;
    let slow: Vec<i16> = (0..n)
        .map(|i| {
            let t = i as f64 / f;
            let k = t as usize;
            let fr = t - k as f64;
            let b = q.get(k + 1).copied().unwrap_or(q[k]) as f64;
            (q[k] as f64 * (1.0 - fr) + b * fr) as i16
        })
        .collect();
    let disc = padded(discriminator(&slow, 0.0, 0.0, 1), 12_000, 12_000, 0);
    assert_eq!(
        reads(&mismatches(&disc, TEXT, DEFAULT_SHIFT_HZ, false)),
        1,
        "slow clock"
    );
}

#[test]
fn polarity_and_shift_settings_must_match() {
    // Ink as the lower frequency: read with `reverse`, not without.
    let q: Vec<i16> = transmit(TEXT, DEFAULT_SHIFT_HZ, 0.0)
        .iter()
        .map(|&v| -v)
        .collect();
    let disc = padded(discriminator(&q, 0.0, 0.0, 1), 12_000, 12_000, 0);
    assert_eq!(reads(&mismatches(&disc, TEXT, DEFAULT_SHIFT_HZ, true)), 1);
    assert_eq!(reads(&mismatches(&disc, TEXT, DEFAULT_SHIFT_HZ, false)), 0);
    // A receiver expecting a shift a third of the real one stays closed.
    let q = transmit(TEXT, 300.0, 0.0);
    let disc = padded(discriminator(&q, 0.0, 0.0, 1), 12_000, 12_000, 0);
    let mut d = FmDecoder::new(100.0, false);
    let mut cols = 0;
    for c in disc.chunks(211) {
        d.push(c, &mut |_| cols += 1);
    }
    assert!(cols < 10, "{cols} columns from a shift it does not expect");
}

#[test]
fn it_draws_nothing_from_noise_or_while_the_radio_squelch_is_closed() {
    let mut rng = Rng(3);
    let noise: Vec<i16> = (0..24_000 * 20)
        .map(|_| (400.0 * rng.gauss() * UNITS_PER_HZ) as i16)
        .collect();
    let mut d = FmDecoder::new(DEFAULT_SHIFT_HZ, false);
    let mut cols = 0;
    for c in noise.chunks(240) {
        d.push(c, &mut |_| cols += 1);
    }
    assert!(cols < 20, "{cols} columns from noise");
    // A good signal with the radio's squelch held closed.
    let q = transmit(TEXT, DEFAULT_SHIFT_HZ, 0.0);
    let disc = padded(discriminator(&q, 0.0, 0.0, 1), 12_000, 12_000, 0);
    let mut d = FmDecoder::new(DEFAULT_SHIFT_HZ, false);
    d.allow(false);
    let mut cols = 0;
    for c in disc.chunks(211) {
        d.push(c, &mut |_| cols += 1);
        assert!(!d.signal_present());
    }
    assert_eq!(cols, 0);
}

#[test]
fn ink_low_swaps_the_two_frequencies_and_the_receiver_reverse_flag_reads_it() {
    let mut m = FmModulator::new();
    assert!(m.configure(245.0, 0.0));
    assert!(m.set_ink_low(true));
    m.send(b"E");
    m.start();
    assert!(!m.set_ink_low(false), "not while sending");
    m.abort();
    let up: Vec<i16> = transmit(TEXT, 245.0, 0.0);
    let mut m = FmModulator::new();
    assert!(m.configure(245.0, 0.0) && m.set_ink_low(true));
    assert_eq!(m.send(TEXT.as_bytes()), TEXT.len());
    m.start();
    let low: Vec<i16> = std::iter::from_fn(|| m.next_sample()).collect();
    // The low-ink track is the mirror of the high-ink one.
    assert_eq!(up.len(), low.len());
    let worst = up
        .iter()
        .zip(&low)
        .map(|(&a, &b)| (a as i32 + b as i32).abs())
        .max()
        .unwrap();
    assert!(worst < 40, "{worst}");
    let disc = padded(discriminator(&low, 0.0, 0.0, 1), 12_000, 12_000, 122 * 5);
    assert_eq!(reads(&mismatches(&disc, TEXT, 245.0, true)), 1);
    assert_eq!(reads(&mismatches(&disc, TEXT, 245.0, false)), 0);
}
