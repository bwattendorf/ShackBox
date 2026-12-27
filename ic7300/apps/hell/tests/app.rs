//! The HELL app on the made-up radio.

use app_hell::Hell;
use kit::fake::{with, Card};
use kit::sim::{file, mix, noise, Sim};

type S = Sim<Hell, 32768>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"tone".into(), 980);
        r.settings.insert(c"auto".into(), 1);
        r.settings.insert(c"next".into(), 1);
    });
    let mut s = S::new();
    s.open();
    s
}

fn app(s: &mut S) -> &mut Hell {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

/// One half dot of a letter, `half` 0 at the bottom. Real Hell letters leave
/// blank half dots above and below: here the crate's font squeezed into the
/// middle 10 of the 14.
fn dot(glyph: &[u8; 7], col: usize, half: usize) -> bool {
    (2..12).contains(&half) && hell::font::pixel(glyph, col, (half - 2) * 7 / 10)
}

/// Hell at 48 kHz, keyed here and not with the crate's transmitter: 7
/// columns of 14 half dots a letter, bottom first, 245 half dots a second.
fn sent(text: &str, tone: f64, amp: f64, clock: f64) -> Vec<i16> {
    let mut dots = vec![];
    for c in text.bytes() {
        let g = hell::font::glyph(c).expect("in the font");
        for col in 0..7 {
            for half in 0..14 {
                dots.push(dot(&g, col, half));
            }
        }
    }
    let per = 48_000.0 / (245.0 * clock);
    (0..(dots.len() as f64 * per) as usize)
        .map(|n| {
            let on = dots[((n as f64 / per) as usize).min(dots.len() - 1)];
            let x = 2.0 * std::f64::consts::PI * tone * n as f64 / 48_000.0;
            if on {
                (amp * x.sin()) as i16
            } else {
                0
            }
        })
        .collect()
}

/// Read a column picture back: the best letter at each place, over every
/// start of the paper's columns and rows. The eye's work.
fn read(s: &mut S, want: &str) -> f64 {
    let cols: Vec<_> = app(s).columns().copied().collect();
    let mut best = 0.0f64;
    let letters: Vec<_> = want
        .bytes()
        .flat_map(|c| {
            let g = hell::font::glyph(c).unwrap();
            (0..7).map(move |k| -> [bool; 14] { std::array::from_fn(|h| dot(&g, k, 13 - h)) })
        })
        .collect();
    for at in 0..cols.len().saturating_sub(letters.len()) {
        for up in 0..14 {
            let (mut on, mut off, mut n_on, mut n_off) = (0.0, 0.0, 0.0, 0.0);
            for (k, l) in letters.iter().enumerate() {
                for (h, &ink) in l.iter().enumerate() {
                    let j = h + up;
                    let v = cols[at + k][j % 14] as f64;
                    if ink {
                        on += v;
                        n_on += 1.0;
                    } else {
                        off += v;
                        n_off += 1.0;
                    }
                }
            }
            best = best.max((on / n_on - off / n_off) / 255.0);
        }
    }
    best
}

const TEXT: &str = "CQ CQ CQ DE K1ABC K1ABC K1ABC PSE K ";

#[test]
fn letters_come_out_on_the_paper() {
    let mut s = open();
    let sound = mix(
        &sent(&TEXT.repeat(2), 980.0, 6000.0, 1.0),
        &noise(29.0, 300.0, 4),
    );
    s.hear(&noise(1.0, 300.0, 5));
    s.hear(&sound);
    s.page("hell_clean");
    let r = read(&mut s, "K1ABC K1ABC");
    assert!(r > 0.75, "{r}");
    // A text that was not sent reads much worse.
    let other = read(&mut s, "W9XYZ 73 GL");
    assert!(other < 0.45, "{other}");
    s.help();
    s.page("hell_help");
}

#[test]
fn weak_in_noise_it_can_still_be_read() {
    let mut s = open();
    // 9 dB in 2500 Hz while keyed.
    let sound = mix(
        &sent(&TEXT.repeat(2), 980.0, 1700.0, 1.0),
        &noise(29.0, 1870.0, 4),
    );
    s.hear(&noise(1.0, 1870.0, 5));
    s.hear(&sound);
    s.page("hell_noise");
    let r = read(&mut s, "K1ABC K1ABC");
    assert!(r > 0.5, "{r}");
}

#[test]
fn noise_and_silence_leave_the_paper_white() {
    let mut s = open();
    s.hear(&noise(40.0, 1000.0, 7));
    s.hear(&vec![0; 48_000 * 5]);
    let n = app(&mut s).columns().count();
    // Some noise opens the squelch now and then: under a fifth of 700.
    assert!(n < 140, "{n} columns from noise");
    // The silence printed nothing dark.
    let dark = |c: &&[u8; 14]| c.iter().any(|&v| v > 128);
    s.button(4);
    s.hear(&vec![0; 48_000 * 60]);
    assert_eq!(app(&mut s).columns().filter(dark).count(), 0);
    s.hear(&vec![0; 48_000 * 30]);
    assert!(s.shell.status_for_tests().contains("WAITING"));
    s.page("hell_none");
    // Nothing on the paper, nothing to save.
    s.button(4);
    s.button(5);
    assert!(file("SBXH0001.BMP").is_none());
}

#[test]
fn the_wrong_sample_rate_draws_nothing_more() {
    let mut s = open();
    s.speed = 44_100;
    s.hear(&sent(&TEXT.repeat(3), 980.0, 6000.0, 1.0));
    assert!(s.shell.status_for_tests().starts_with("WRONG SOUND SPEED"));
    let n = app(&mut s).columns().count();
    s.hear(&sent(TEXT, 980.0, 6000.0, 1.0));
    assert_eq!(app(&mut s).columns().count(), n);
}

#[test]
fn the_tone_moves_and_is_kept() {
    let mut s = open();
    for _ in 0..3 {
        s.button(1);
    }
    assert_eq!(app(&mut s).tone(), 1040);
    s.hear(&noise(0.5, 100.0, 1));
    s.hear(&sent(TEXT, 1040.0, 6000.0, 1.0));
    let r = read(&mut s, "K1ABC K1ABC");
    assert!(r > 0.7, "{r}");
    s.exit();
    assert_eq!(with(|r| (r.settings[c"tone"], r.saves)), (1040, 1));
    s.open();
    for _ in 0..100 {
        s.button(0);
    }
    assert_eq!(app(&mut s).tone(), 500);
    s.button(4);
    s.page("hell_cleared");
    assert_eq!(app(&mut s).columns().count(), 0);
}

#[test]
fn saves_a_picture_under_the_next_free_name() {
    let mut s = open();
    s.hear(&noise(0.5, 100.0, 1));
    s.hear(&sent(&TEXT.repeat(8), 980.0, 6000.0, 1.0));
    with(|r| {
        r.files
            .insert("C:\\IC-705\\SBXH0001.BMP".into(), b"mine".to_vec())
    });
    s.button(5);
    assert_eq!(s.shell.status_for_tests(), "SAVED AS SBXH0002.BMP");
    s.page("hell_saved");
    assert_eq!(file("SBXH0001.BMP").unwrap(), b"mine");
    let b = file("SBXH0002.BMP").unwrap();
    let int = |at: usize| u32::from_le_bytes(b[at..at + 4].try_into().unwrap()) as usize;
    assert_eq!(&b[..2], b"BM");
    assert_eq!((int(2), int(10), int(18)), (b.len(), 1078, 480));
    let (high, first) = (int(22), int(10));
    assert_eq!(b.len(), first + 480 * high);
    assert!(high % 52 == 0 && high >= 52 * 5, "{high}");
    assert!(b[first..].iter().filter(|&&v| v < 80).count() > 5000);
    std::fs::write(
        concat!(env!("CARGO_MANIFEST_DIR"), "/../../out/pages/hell_file.bmp"),
        &b,
    )
    .unwrap();
    assert_eq!(with(|r| r.settings[c"next"]), 3);
}

#[test]
fn a_full_or_missing_card_is_said() {
    let mut s = open();
    s.hear(&noise(0.5, 100.0, 1));
    s.hear(&sent(TEXT, 980.0, 6000.0, 1.0));
    with(|r| r.card = Card::Room(3000));
    s.button(5);
    assert!(s.shell.status_for_tests().contains("CARD FULL"));
    with(|r| r.card = Card::Missing);
    s.button(5);
    assert!(s.shell.status_for_tests().contains("NO SD CARD"));
    s.page("hell_card_missing");
    assert_eq!(with(|r| r.most_open), 1);
    s.exit();
    assert!(!with(|r| r.shown));
}
