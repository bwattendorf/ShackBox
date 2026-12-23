//! Hell: the font, the transmitter's pixel stream, and the receiver on audio
//! made by our own transmitter and by an independent synthesiser.
use hell::decoder::Decoder;
use hell::font::{glyph, pixel, CHARS};
use hell::modulator::{Modulator, RATE};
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

/// The pixel stream a text should give, bottom pixel first in each column.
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

fn transmit(text: &str) -> Vec<i16> {
    let mut m = Modulator::new();
    assert_eq!(m.send(text.as_bytes()), text.len());
    m.start();
    m.stop();
    std::iter::from_fn(|| m.next_sample()).collect()
}

fn columns(rate: u32, audio: &[i16]) -> Vec<[u8; 7]> {
    let mut d = Decoder::new(rate, 980.0);
    let mut cols = Vec::new();
    for c in audio.chunks(211) {
        d.push(c, &mut |col| cols.push(*col));
    }
    cols
}

/// A picture as text, top row first, for failure messages.
fn show(cols: &[[u8; 7]]) -> String {
    (0..ROWS)
        .map(|r| {
            cols.iter()
                .map(|c| if c[r] > 127 { '#' } else { '.' })
                .collect::<String>()
        })
        .collect::<Vec<_>>()
        .join("\n")
}

#[test]
fn the_font_has_a_distinct_glyph_for_every_character_and_none_for_the_rest() {
    for (i, &a) in CHARS.iter().enumerate() {
        let ga = glyph(a).unwrap_or_else(|| panic!("{}", a as char));
        if a != b' ' {
            assert!(ga.iter().any(|&r| r != 0), "{} is blank", a as char);
        }
        assert!(
            ga.iter().all(|&r| r < 32),
            "{} uses more than 5 columns",
            a as char
        );
        for &b in &CHARS[i + 1..] {
            assert_ne!(
                ga,
                glyph(b).unwrap(),
                "{} and {} look alike",
                a as char,
                b as char
            );
        }
    }
    assert_eq!(glyph(b'q'), glyph(b'Q'));
    for c in [b'@', b'#', b'~', 0u8, 200] {
        assert!(glyph(c).is_none());
    }
    // Every glyph reaches the top row and the bottom row or has a good reason
    // (punctuation): letters and digits all use 7 rows' worth of height.
    for &c in b"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789" {
        let g = glyph(c).unwrap();
        assert!(g[0] != 0, "{} has no top", c as char);
    }
}

#[test]
fn the_transmitter_keys_the_pixels_in_order_at_the_right_speed() {
    let text = "HELLO 73";
    let audio = transmit(text);
    let want = pixels(text);
    // Length: whole pixels at 122.5 a second, plus the tail.
    let px = RATE as f32 / PIXEL_RATE;
    let expect = (want.len() as f32 + 4.0) * px;
    assert!(
        (audio.len() as f32 - expect).abs() < 3.0 * px,
        "{} vs {expect}",
        audio.len()
    );
    // The tone is on in the middle of each "on" pixel and gone in the middle
    // of each "off" one. Look at the peak over the middle third of a pixel.
    for (k, &on) in want.iter().enumerate() {
        let a = ((k as f32 + 0.35) * px) as usize;
        let b = ((k as f32 + 0.65) * px) as usize;
        let peak = audio[a..b].iter().map(|&v| (v as i32).abs()).max().unwrap();
        if on {
            assert!(peak > 6000, "pixel {k} should be on, peak {peak}");
        } else {
            assert!(peak < 2000, "pixel {k} should be off, peak {peak}");
        }
    }
}

#[test]
fn it_ends_by_itself_after_stop_and_not_before() {
    let mut m = Modulator::new();
    assert_eq!(m.next_sample(), None);
    m.send(b"E");
    m.start();
    let n = (0..4000).filter(|_| m.next_sample().is_some()).count();
    assert_eq!(n, 4000, "keeps going with the line open");
    m.stop();
    let rest = std::iter::from_fn(|| m.next_sample()).count();
    assert!(rest > 0 && !m.busy());
    // Unsupported characters are dropped without stopping the queue.
    let mut m = Modulator::new();
    assert_eq!(m.send(b"A@B"), 3);
    assert_eq!(m.queued(), 2);
    m.send(&[b'A'; 200]);
    assert!(m.queued() <= 129);
}

/// The grouping of the picture into columns depends on where the receiver
/// started counting pixels; for each of the seven slips, the fewest columns
/// that differ from the text's picture anywhere in what was received. Exactly
/// one slip reads the text.
fn mismatches(rate: u32, audio: &[i16], text: &str) -> Vec<usize> {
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
    // The first two columns are read while the squelch is still opening
    // (the first ink pixels have gone by before it opens), so they are not
    // part of the match.
    want.drain(..2);
    (0..ROWS)
        .map(|slip| {
            let mut d = Decoder::new(rate, 980.0);
            for _ in 0..slip {
                d.slip_one();
            }
            let mut cols: Vec<[u8; 7]> = Vec::new();
            for c in audio.chunks(211) {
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

fn find_text(rate: u32, audio: &[i16], text: &str) -> Vec<usize> {
    let m = mismatches(rate, audio, text);
    assert!(
        m.iter().filter(|&&x| x == 0).count() <= 1 && m.iter().min().unwrap() < &3,
        "mismatches per slip: {m:?}"
    );
    (0..ROWS).filter(|&s| m[s] == 0).collect()
}

#[test]
fn the_receiver_draws_what_was_sent_at_every_sample_rate() {
    let text = "CQ DE W1BAW 599 K";
    let audio24 = transmit(&format!("   {text}   "));
    for (rate, step) in [(24_000u32, 1usize), (12_000, 2), (8000, 3)] {
        let audio: Vec<i16> = audio24.iter().step_by(step).copied().collect();
        // A second of silence in front, as on a quiet band.
        let mut a = vec![0i16; rate as usize / 2];
        a.extend(audio);
        a.extend(vec![0i16; rate as usize / 2]);
        let hits = find_text(rate, &a, text);
        assert_eq!(
            hits.len(),
            1,
            "rate {rate}: slips that read it: {hits:?}\n{}",
            show(&columns(rate, &a)[..60.min(columns(rate, &a).len())])
        );
    }
}

#[test]
fn the_picture_survives_noise_and_a_slow_sender_clock() {
    let text = "TEST 73";
    let audio24 = transmit(&format!("  {text}  "));
    // The sender's clock 0.5% slow: resample by linear interpolation.
    let stretch = |x: &[i16], f: f64| -> Vec<i16> {
        let n = (x.len() as f64 * f) as usize;
        (0..n)
            .map(|i| {
                let t = i as f64 / f;
                let k = t as usize;
                let fr = t - k as f64;
                let b = x.get(k + 1).copied().unwrap_or(0) as f64;
                (x[k] as f64 * (1.0 - fr) + b * fr) as i16
            })
            .collect()
    };
    for f in [1.005, 0.995] {
        let mut a = vec![0i16; 12_000];
        a.extend(stretch(&audio24, f));
        a.extend(vec![0i16; 12_000]);
        assert_eq!(find_text(24_000, &a, text).len(), 1, "clock factor {f}");
    }
    // Noise: tone amplitude 8000 (in-band power about 32e6/2), white noise.
    let mut rng = Rng(5);
    let mut noisy = vec![0i16; 24_000];
    noisy.extend(audio24.iter().copied());
    noisy.extend(vec![0i16; 24_000]);
    let noisy: Vec<i16> = noisy
        .iter()
        .map(|&v| (v as f32 + 3000.0 * rng.gauss()) as i16)
        .collect();
    assert_eq!(find_text(24_000, &noisy, text).len(), 1);
}

#[test]
fn noise_alone_draws_nothing_and_signal_present_follows_the_tone() {
    let mut rng = Rng(11);
    let noise: Vec<i16> = (0..24_000 * 20)
        .map(|_| (3000.0 * rng.gauss()) as i16)
        .collect();
    let cols = columns(24_000, &noise);
    assert!(cols.len() < 20, "{} columns from noise", cols.len());
    let mut d = Decoder::new(24_000, 980.0);
    let audio = transmit("HELLO WORLD");
    let mut seen = false;
    d.push(&vec![0i16; 12_000], &mut |_| {});
    assert!(!d.signal_present());
    for c in audio.chunks(240) {
        d.push(c, &mut |_| {});
        seen |= d.signal_present();
    }
    assert!(seen);
}
