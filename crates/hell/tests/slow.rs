//! Slow Hell: the same cell keyed at 14 pixels a second, through the
//! keyed-tone and the FM transmitters and back through their receivers.
use hell::decoder::Decoder;
use hell::fm::{FmDecoder, FmModulator};
use hell::font::{glyph, pixel};
use hell::modulator::{Modulator, RATE};
use hell::{Speed, CELL_COLS, PIXEL_RATE, ROWS, SLOW_PIXEL_RATE};

fn lit(text: &str) -> u32 {
    text.bytes()
        .map(|c| {
            glyph(c)
                .unwrap()
                .iter()
                .map(|r| r.count_ones())
                .sum::<u32>()
        })
        .sum()
}

fn transmit(text: &str, speed: Speed) -> Vec<i16> {
    let mut m = Modulator::new();
    assert!(m.set_speed(speed));
    assert_eq!(m.send(text.as_bytes()), text.len());
    m.start();
    m.stop();
    std::iter::from_fn(|| m.next_sample()).collect()
}

#[test]
fn feld_stays_the_default() {
    assert_eq!(Speed::default(), Speed::Feld);
    assert_eq!(Modulator::new().speed(), Speed::Feld);
    assert_eq!(Speed::Feld.pixel_rate(), PIXEL_RATE);
    assert_eq!(Speed::from_code(0), Some(Speed::Feld));
    assert_eq!(Speed::from_code(1), Some(Speed::Slow));
    assert_eq!(Speed::from_code(2), None);
}

#[test]
fn slow_hell_keys_the_same_pixels_at_14_a_second() {
    let text = "HI";
    let slow = transmit(text, Speed::Slow);
    let feld = transmit(text, Speed::Feld);
    // The same pixels plus the same tail, at the slower rate.
    let ratio = slow.len() as f32 / feld.len() as f32;
    let want = PIXEL_RATE / SLOW_PIXEL_RATE;
    assert!((ratio - want).abs() < 0.02 * want, "{ratio} vs {want}");
    let px = RATE as f32 / SLOW_PIXEL_RATE;
    let mut k = 0;
    for c in text.bytes() {
        let g = glyph(c).unwrap();
        for col in 0..CELL_COLS {
            for row in 0..ROWS {
                let a = ((k as f32 + 0.35) * px) as usize;
                let b = ((k as f32 + 0.65) * px) as usize;
                let peak = slow[a..b].iter().map(|&v| (v as i32).abs()).max().unwrap();
                if pixel(&g, col, row) {
                    assert!(peak > 6000, "pixel {k} should be on, peak {peak}");
                } else {
                    assert!(peak < 2000, "pixel {k} should be off, peak {peak}");
                }
                k += 1;
            }
        }
    }
}

#[test]
fn the_speed_holds_while_sending_and_through_an_abort() {
    let mut m = Modulator::new();
    assert!(m.set_speed(Speed::Slow));
    m.send(b"E");
    m.start();
    assert!(!m.set_speed(Speed::Feld));
    assert_eq!(m.speed(), Speed::Slow);
    m.abort();
    assert_eq!(m.speed(), Speed::Slow);
    let mut f = FmModulator::new();
    f.send(b"E");
    f.start();
    assert!(!f.set_speed(Speed::Slow));
}

#[test]
fn slow_hell_reads_back_through_the_tone_receiver() {
    let mut audio = vec![0i16; 8000];
    audio.extend(transmit("HI", Speed::Slow).iter().step_by(3)); // 24 to 8 kHz
    audio.extend(vec![0i16; 8000]);
    let mut d = Decoder::with_pixel_rate(8000, 980.0, SLOW_PIXEL_RATE);
    let (mut cols, mut got) = (0, 0u32);
    for c in audio.chunks(200) {
        d.push(c, &mut |col| {
            cols += 1;
            got += col.iter().filter(|&&v| v > 127).count() as u32;
        });
    }
    // Every lit pixel of H and I, less what the first column held (it can
    // be lost while the receiver opens).
    let first = glyph(b'H')
        .unwrap()
        .iter()
        .filter(|&&r| r & 0b10000 != 0)
        .count() as u32;
    let want = lit("HI");
    assert!(cols >= 13, "{cols} columns");
    assert!(
        got <= want && got >= want - first,
        "{got} lit pixels, font has {want}"
    );
}

#[test]
fn slow_hell_reads_back_through_the_fm_receiver_and_not_at_feld_speed() {
    let read = |rx: Speed| {
        let mut m = FmModulator::new();
        assert!(m.set_speed(Speed::Slow));
        m.send(b"HI");
        m.start();
        let mut disc = vec![-612i16; 12_000];
        disc.extend(
            std::iter::from_fn(|| m.next_sample())
                .map(|q| (q as f32 * 4000.0 / 32768.0 * 5.0) as i16),
        );
        disc.extend(vec![-612i16; 12_000]);
        let mut d = FmDecoder::with_speed(245.0, false, rx);
        let (mut cols, mut got) = (0, 0u32);
        for c in disc.chunks(500) {
            d.push(c, &mut |col| {
                cols += 1;
                got += col.iter().filter(|&&v| v > 127).count() as u32;
            });
        }
        (cols, got)
    };
    let first = glyph(b'H')
        .unwrap()
        .iter()
        .filter(|&&r| r & 0b10000 != 0)
        .count() as u32;
    let want = lit("HI");
    let (cols, got) = read(Speed::Slow);
    assert!((13..=16).contains(&cols), "{cols} columns");
    assert!(
        got <= want && got >= want - first,
        "{got} lit pixels, font has {want}"
    );
    // A receiver left at Feld speed makes about 8.75 times as many columns:
    // the speed setting matters on both ends.
    let (feld_cols, _) = read(Speed::Feld);
    assert!(feld_cols > 5 * cols, "{feld_cols} vs {cols}");
}
