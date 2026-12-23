//! The picture receiver (`hell::picture`) on synthetic Feld Hell and FSK
//! Hell, made here (not by our transmitter): a 14-slot field at 245 slots a
//! second with letters 10 slots tall in the middle of it, as real Hell fonts
//! leave a blank band at the top and bottom.
//!
//! Legibility is measured with a template reader standing in for the eye:
//! each received 7-column cell is compared with every glyph of the font at
//! every one of the 14 vertical places (a reader of the doubled picture can
//! read either copy), and the best match is the character read. The figure
//! is the share of non-space characters read right.
use hell::font::glyph;
use hell::picture::{Keying, PictureRx};
use hell::tall::TALL_ROWS;

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        self.0 >> 33
    }
    /// Gaussian, unit variance.
    fn gauss(&mut self) -> f64 {
        let u = (self.next() as f64 + 1.0) / (1u64 << 31) as f64;
        let v = self.next() as f64 / (1u64 << 31) as f64;
        (-2.0 * u.ln()).sqrt() * (2.0 * std::f64::consts::PI * v).cos()
    }
}

const TEXT: &[u8] = b"CQ CQ DE N0CALL THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG 0123456789 K";
const ALPHABET: &[u8] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

/// Font row `r` (0 the top) as slots (bit 0 the bottom slot): the 7 rows
/// spread over slots 2..12.
fn row_slots(r: usize) -> u16 {
    let lo = 2 + (6 - r) * 10 / 7;
    let hi = 2 + (7 - r) * 10 / 7;
    (lo..hi.max(lo + 1)).fold(0, |v, k| v | 1 << k)
}

/// A glyph's 5 columns as 14-slot columns. As in real Hell fonts, no ink
/// run is a single slot (the "two pixel rule"): one is grown upward.
fn glyph_cols(c: u8) -> [u16; 5] {
    let g = glyph(c).unwrap_or([0; 7]);
    let mut cols = [0u16; 5];
    for (x, col) in cols.iter_mut().enumerate() {
        for (r, bits) in g.iter().enumerate() {
            if bits >> (4 - x) & 1 == 1 {
                *col |= row_slots(r);
            }
        }
        let v = *col;
        for k in 0..14 {
            let on = |i: i32| (0..14).contains(&i) && v >> i & 1 == 1;
            if on(k) && !on(k - 1) && !on(k + 1) {
                *col |= 1 << (k + 1);
            }
        }
    }
    cols
}

fn columns(text: &[u8]) -> Vec<u16> {
    text.iter()
        .flat_map(|&c| glyph_cols(c).into_iter().chain([0, 0]))
        .collect()
}

struct Sig {
    tone: f64,
    /// FSK: the blank tone, sent whenever ink is not.
    blank: Option<f64>,
    /// The sender's clock against nominal (1.005 is half a percent fast).
    clock: f64,
    /// Signal to noise, dB in 3 kHz, the tone's power while it is on.
    snr_db: f64,
    seed: u64,
}

/// 8 kHz audio: 1 s of noise, the text, 1 s of noise.
fn audio(s: &Sig, text: &[u8]) -> Vec<i16> {
    let fs = 8000.0;
    let cols = columns(text);
    let slot = fs / (245.0 * s.clock);
    let slots: Vec<bool> = cols
        .iter()
        .flat_map(|&c| (0..14).map(move |k| c >> k & 1 == 1))
        .collect();
    let mut rng = Rng(s.seed);
    // A start that is not on a slot or sample boundary.
    let lead = fs + (rng.next() % 1000) as f64 * slot / 1000.0 * 14.0;
    let n = (lead + slots.len() as f64 * slot + fs) as usize;
    let amp = 6000.0;
    // White noise over 0..4 kHz: 3/4 of it in 3 kHz.
    let sigma = (amp * amp / 2.0 / 10f64.powf(s.snr_db / 10.0) / 0.75).sqrt();
    let (mut env, mut ph) = (0.0f64, 0.0f64);
    (0..n)
        .map(|i| {
            let t = (i as f64 - lead) / slot;
            let on = t >= 0.0 && slots.get(t as usize).copied().unwrap_or(false);
            let live = t >= 0.0 && (t as usize) < slots.len();
            let y = match s.blank {
                None => {
                    // About a millisecond of rise and fall.
                    env += ((on as u8 as f64) - env) * 0.35;
                    ph += 2.0 * std::f64::consts::PI * s.tone / fs;
                    env * ph.sin()
                }
                Some(b) => {
                    env += ((live as u8 as f64) - env) * 0.35;
                    ph += 2.0 * std::f64::consts::PI * if on { s.tone } else { b } / fs;
                    env * ph.sin()
                }
            };
            (amp * y + sigma * rng.gauss()).clamp(-32768.0, 32767.0) as i16
        })
        .collect()
}

fn receive(rx: &mut PictureRx, a: &[i16]) -> Vec<[u8; TALL_ROWS]> {
    let mut v = Vec::new();
    for c in a.chunks(160) {
        rx.push(c, &mut |col| v.push(*col));
    }
    v
}

/// A received column (top first, 0..255) as levels -1..1, bottom slot first.
fn levels(c: &[u8; TALL_ROWS]) -> [f64; TALL_ROWS] {
    let mut l = [0.0; TALL_ROWS];
    for k in 0..TALL_ROWS {
        l[k] = c[TALL_ROWS - 1 - k] as f64 / 127.5 - 1.0;
    }
    l
}

/// How well glyph `g` matches the received slots (a time series, bottom
/// slot of each column first) from slot `at` on, `rot` slots later: what
/// a reader sees when the letter sits `rot` slots up in the doubled
/// picture (a letter across the column's edge is drawn sheared by a column;
/// that is let pass here).
fn score(series: &[f64], at: i64, g: &[u16; 5], rot: usize) -> f64 {
    let mut s = 0.0;
    for x in 0..5i64 {
        for k in 0..TALL_ROWS {
            let want = if g[x as usize] >> k & 1 == 1 {
                1.0
            } else {
                -1.0
            };
            let i = at + x * 14 + k as i64 + rot as i64;
            s += want
                * if i >= 0 {
                    series.get(i as usize).copied().unwrap_or(0.0)
                } else {
                    0.0
                };
        }
    }
    s
}

struct Reading {
    /// Characters read right, of the non-space ones.
    right: usize,
    of: usize,
    /// For each character read right, the vertical place it was read at
    /// (0: upright in the column, as sent; slots up, -6..7).
    rots: Vec<i32>,
    text: String,
}

/// The best glyph at slot `at` give or take `win` slots: (score, glyph,
/// slot).
fn best_at(series: &[f64], glyphs: &[(u8, [u16; 5])], at: i64, win: i64) -> (f64, u8, i64) {
    let mut best = (f64::MIN, b'?', at);
    for (gc, g) in glyphs {
        for d in -win..=win {
            let sc = score(series, at + d, g, 0);
            if sc > best.0 {
                best = (sc, *gc, at + d);
            }
        }
    }
    best
}

/// The template reader, as an eye follows a line: the first letter looked
/// for anywhere in the first columns, each next one where the last one
/// says it should be, give or take 4 slots (the picture may jump a little
/// while auto settles, or slant). The place of each letter read right is
/// where it sits in its column (0: upright, as sent).
fn read(cols: &[[u8; TALL_ROWS]], text: &[u8]) -> Reading {
    let series: Vec<f64> = cols.iter().flat_map(levels).collect();
    let glyphs: Vec<(u8, [u16; 5])> = ALPHABET.iter().map(|&c| (c, glyph_cols(c))).collect();
    let one = |c: u8| -> Vec<(u8, [u16; 5])> { vec![(c, glyph_cols(c))] };
    let follow = |start: i64| -> Reading {
        let mut r = Reading {
            right: 0,
            of: 0,
            rots: vec![],
            text: String::new(),
        };
        let mut at = start;
        for &c in text {
            if c != b' ' {
                r.of += 1;
                // Where the letter that should be here is (read or not);
                // lost (a jump while auto settles), look further.
                let (sc, _, f) = best_at(&series, &one(c), at, 4);
                let at_c = if sc >= 0.5 * 70.0 {
                    f
                } else {
                    let (sc, _, f) = best_at(&series, &one(c), at, 24);
                    if sc >= 0.5 * 70.0 {
                        f
                    } else {
                        at
                    }
                };
                // What is read there.
                let (_, got, found) = best_at(&series, &glyphs, at_c, 1);
                r.text.push(got as char);
                if got == c {
                    r.right += 1;
                    let rot = found.rem_euclid(14) as i32;
                    r.rots.push(if rot > 7 { rot - 14 } else { rot });
                }
                at = at_c;
            } else {
                r.text.push(' ');
            }
            at += 7 * 14;
        }
        r
    };
    // Where the text starts: a pair of letters near its start (the first
    // may be lost while the receiver opens), looked for along the whole of
    // what was received, the best few places each followed from there.
    let mut starts: Vec<(f64, i64)> = vec![];
    for j in (0..16).filter(|&j| text[j] != b' ' && text[j + 1] != b' ') {
        let (g0, g1) = (glyph_cols(text[j]), glyph_cols(text[j + 1]));
        let mut s: Vec<(f64, i64)> = (-(14 * 14)..series.len() as i64)
            .map(|at| {
                (
                    score(&series, at, &g0, 0) + score(&series, at + 98, &g1, 0),
                    at - 98 * j as i64,
                )
            })
            .collect();
        s.sort_by(|a, b| b.0.partial_cmp(&a.0).unwrap());
        starts.extend(s.into_iter().take(8));
    }
    starts
        .iter()
        .take(40)
        .map(|&(_, at)| follow(at))
        .max_by_key(|r| r.right)
        .unwrap()
}

fn feld(snr_db: f64, seed: u64) -> Sig {
    Sig {
        tone: 980.0,
        blank: None,
        clock: 1.0,
        snr_db,
        seed,
    }
}

fn fsk(snr_db: f64, seed: u64) -> Sig {
    Sig {
        tone: 980.0,
        blank: Some(1225.0),
        clock: 1.0,
        snr_db,
        seed,
    }
}

fn legibility(s: &Sig, keying: Keying, auto: bool) -> (f64, Reading) {
    let a = audio(s, TEXT);
    let mut rx = PictureRx::new(8000, s.tone as f32, keying);
    rx.set_auto(auto);
    let r = read(&receive(&mut rx, &a), TEXT);
    (100.0 * r.right as f64 / r.of as f64, r)
}

const FSK: Keying = Keying::Fsk { blank_hz: 1225.0 };

#[test]
fn feld_hell_reads_through_noise_down_to_a_few_db() {
    let mut table = vec![];
    for snr in [30.0, 10.0, 5.0, 0.0, -3.0, -6.0] {
        let mut sum = 0.0;
        for seed in 1..=3 {
            sum += legibility(&feld(snr, seed), Keying::Tone, true).0;
        }
        table.push((snr, sum / 3.0));
    }
    println!("Feld Hell, characters read right (3 runs, auto on):");
    for (snr, p) in &table {
        println!("  {snr:>5.1} dB in 3 kHz: {p:5.1}%");
    }
    assert!(
        table[0].1 >= 97.0 && table[1].1 >= 97.0 && table[2].1 >= 90.0,
        "{table:?}"
    );
    // Worse noise never reads better (within one character in 3 runs).
    assert!(
        table.windows(2).all(|w| w[1].1 <= w[0].1 + 2.0),
        "{table:?}"
    );
}

#[test]
fn fsk_hell_reads_through_noise_down_to_a_few_db() {
    let mut table = vec![];
    for snr in [30.0, 10.0, 5.0, 0.0, -3.0, -6.0] {
        let mut sum = 0.0;
        for seed in 1..=3 {
            sum += legibility(&fsk(snr, seed), FSK, true).0;
        }
        table.push((snr, sum / 3.0));
    }
    println!("FSK Hell (245 Hz), characters read right (3 runs, auto on):");
    for (snr, p) in &table {
        println!("  {snr:>5.1} dB in 3 kHz: {p:5.1}%");
    }
    assert!(
        table[0].1 >= 97.0 && table[1].1 >= 97.0 && table[2].1 >= 90.0,
        "{table:?}"
    );
    assert!(
        table.windows(2).all(|w| w[1].1 <= w[0].1 + 2.0),
        "{table:?}"
    );
}

#[test]
fn auto_stands_the_letters_upright_from_any_start() {
    for seed in 1..=6 {
        for (s, k) in [(feld(20.0, seed), Keying::Tone), (fsk(20.0, seed), FSK)] {
            let (p, r) = legibility(&s, k, true);
            // Auto takes the start after about 24 columns (3 letters), and
            // those may be misread; after them nearly every letter read is
            // upright in the column: no slot up or down.
            let late = &r.rots[r.rots.len() / 4..];
            let upright = late.iter().filter(|&&x| x == 0).count();
            assert!(
                p >= 94.0 && upright * 10 >= late.len() * 9,
                "seed {seed} {k:?}: {p}% {:?} {}",
                r.rots,
                r.text
            );
        }
    }
}

#[test]
fn without_auto_the_start_is_wherever_it_falls_but_the_text_still_reads() {
    // The reader of the doubled picture reads either copy: the letters are
    // there at some vertical place, whatever the start.
    let mut places = std::collections::BTreeSet::new();
    for seed in 1..=6 {
        let (p, r) = legibility(&feld(20.0, seed), Keying::Tone, false);
        assert!(p >= 98.0, "seed {seed}: {p}% {}", r.text);
        places.insert(r.rots[r.rots.len() / 2]);
    }
    // ... and it is not always upright (the start is not in the signal).
    assert!(places.len() > 1, "{places:?}");
}

#[test]
fn fourteen_slips_go_round_and_each_moves_the_letters_down_a_slot() {
    let a = audio(&feld(20.0, 3), TEXT);
    let mut prev: Option<i32> = None;
    let mut first: Option<i32> = None;
    for slips in 0..=14 {
        let mut rx = PictureRx::new(8000, 980.0, Keying::Tone);
        for _ in 0..slips {
            rx.slip_one();
        }
        let r = read(&receive(&mut rx, &a), TEXT);
        assert!(r.right * 100 >= r.of * 98, "slips {slips}: {}", r.text);
        let rot = r.rots[r.rots.len() / 2];
        if let Some(p) = prev {
            // A column starting a slot later puts the letters a slot lower.
            assert_eq!((p - rot).rem_euclid(14), 1, "slips {slips}");
        }
        first.get_or_insert(rot);
        prev = Some(rot);
        if slips == 14 {
            assert_eq!(rot.rem_euclid(14), first.unwrap().rem_euclid(14));
        }
    }
}

#[test]
fn a_sender_clock_off_by_half_a_percent_is_found_by_auto() {
    for (clock, keying) in [
        (1.005, Keying::Tone),
        (0.995, Keying::Tone),
        (1.005, FSK),
        (0.997, FSK),
    ] {
        let mut s = if keying == Keying::Tone {
            feld(15.0, 7)
        } else {
            fsk(15.0, 7)
        };
        s.clock = clock;
        // Twice the text: time to settle.
        let text: Vec<u8> = TEXT.iter().chain(b" ").chain(TEXT).copied().collect();
        let a = audio(&s, &text);
        let mut rx = PictureRx::new(8000, 980.0, keying);
        rx.set_auto(true);
        let r = read(&receive(&mut rx, &a), &text);
        let want = ((clock - 1.0) * 1e6) as i32;
        let late = &r.rots[r.rots.len() / 2..];
        let upright = late.iter().filter(|&&x| x == 0).count();
        println!(
            "clock {clock} {keying:?}: {}/{} read, trim {} ppm (sender {want}), {upright}/{} upright in the second half",
            r.right,
            r.of,
            rx.trim_ppm(),
            late.len()
        );
        assert!(r.right * 100 >= r.of * 97, "{}", r.text);
        assert!(
            (rx.trim_ppm() - want).abs() <= 1500,
            "trim {} for {want}",
            rx.trim_ppm()
        );
        assert!(upright * 10 >= late.len() * 9, "{:?}", r.rots);
    }
}

#[test]
fn a_slanted_picture_without_auto_reads_once_the_trim_is_set() {
    let mut s = feld(20.0, 5);
    s.clock = 1.005;
    let a = audio(&s, TEXT);
    // Not trimmed: the letters climb (0.07 slot a column), a slot every two
    // characters; read in the doubled picture they still read, but the
    // place moves along the line.
    let mut rx = PictureRx::new(8000, 980.0, Keying::Tone);
    let r = read(&receive(&mut rx, &a), TEXT);
    let spread = r.rots.iter().max().unwrap() - r.rots.iter().min().unwrap();
    println!("untrimmed: {}/{} read, places {:?}", r.right, r.of, r.rots);
    assert!(spread >= 4, "{:?}", r.rots);
    // Trimmed to the sender's clock: one place all along.
    let mut rx = PictureRx::new(8000, 980.0, Keying::Tone);
    rx.set_trim_ppm(5000);
    let r = read(&receive(&mut rx, &a), TEXT);
    let spread = r.rots.iter().max().unwrap() - r.rots.iter().min().unwrap();
    assert!(
        r.right * 100 >= r.of * 98 && spread <= 1,
        "{}/{} {:?}",
        r.right,
        r.of,
        r.rots
    );
}

#[test]
fn fsk_needs_the_right_tones_and_polarity() {
    // Ink high (blank below): the receiver told so reads it ...
    let s = Sig {
        tone: 1225.0,
        blank: Some(980.0),
        clock: 1.0,
        snr_db: 20.0,
        seed: 4,
    };
    let (p, _) = legibility(&s, Keying::Fsk { blank_hz: 980.0 }, true);
    assert!(p >= 98.0, "{p}");
    // ... and the receiver set the other way round reads nothing of it.
    let a = audio(&s, TEXT);
    let mut rx = PictureRx::new(8000, 980.0, Keying::Fsk { blank_hz: 1225.0 });
    rx.set_auto(true);
    let r = read(&receive(&mut rx, &a), TEXT);
    assert!(
        r.right * 100 <= r.of * 30,
        "{}/{} {}",
        r.right,
        r.of,
        r.text
    );
    // A Feld receiver on the ink tone of an FSK signal sees the blank tone
    // leak through: it reads worse than the FSK receiver at 0 dB.
    let s = fsk(0.0, 2);
    let (p_fsk, _) = legibility(&s, FSK, true);
    let (p_feld, _) = legibility(&s, Keying::Tone, true);
    println!("FSK at 0 dB: FSK receiver {p_fsk:.1}%, Feld receiver on the ink tone {p_feld:.1}%");
    assert!(p_fsk > p_feld, "{p_fsk} {p_feld}");
}

#[test]
fn noise_alone_draws_next_to_nothing() {
    for seed in 1..=3 {
        let mut rng = Rng(seed);
        let a: Vec<i16> = (0..8000 * 30)
            .map(|_| (2000.0 * rng.gauss()) as i16)
            .collect();
        for k in [Keying::Tone, FSK] {
            let mut rx = PictureRx::new(8000, 980.0, k);
            rx.set_auto(true);
            let n = receive(&mut rx, &a).len();
            // 30 s is 525 columns.
            assert!(n <= 25, "seed {seed} {k:?}: {n} columns from noise");
        }
    }
}

#[test]
fn every_rate_reads_the_same_text() {
    for rate in [8000u32, 12_000, 24_000, 48_000] {
        let a8 = audio(&feld(20.0, 2), TEXT);
        // Up-sampled by repeating (images far above the tone, filtered out).
        let k = rate as usize / 8000;
        let a: Vec<i16> = if rate % 8000 == 0 {
            a8.iter().flat_map(|&v| std::iter::repeat_n(v, k)).collect()
        } else {
            (0..a8.len() * 3 / 2).map(|i| a8[i * 2 / 3]).collect()
        };
        let mut rx = PictureRx::new(rate, 980.0, Keying::Tone);
        rx.set_auto(true);
        let r = read(&receive(&mut rx, &a), TEXT);
        assert!(r.right * 100 >= r.of * 96, "{rate}: {}", r.text);
    }
}

/// The real recording (ignored: third-party audio, used in place). Writes
/// the picture as PGM to `HELL_PGM` (each column twice, one copy over the
/// other, as the radio draws it).
#[test]
#[ignore]
fn real_recording() {
    let dir = std::env::var("SHACKBOX_AUDIO_DIR").expect("SHACKBOX_AUDIO_DIR");
    let b = std::fs::read(std::path::Path::new(&dir).join("Sound_Sample_FeldHell.wav"))
        .expect("the recording");
    let mut p = 12;
    while &b[p..p + 4] != b"data" {
        p += 8 + u32::from_le_bytes(b[p + 4..p + 8].try_into().unwrap()) as usize;
    }
    let a: Vec<i16> = b[p + 8..]
        .chunks_exact(2)
        .map(|x| i16::from_le_bytes([x[0], x[1]]))
        .collect();
    let mut rows = vec![];
    for (auto, slips) in [(true, 0), (false, 0), (false, 7)] {
        let mut rx = PictureRx::new(8000, 1000.0, Keying::Tone);
        rx.set_auto(auto);
        for _ in 0..slips {
            rx.slip_one();
        }
        let cols = receive(&mut rx, &a);
        println!(
            "auto {auto} slips {slips}: {} columns, trim {} ppm",
            cols.len(),
            rx.trim_ppm()
        );
        for _copy in 0..2 {
            for k in 0..TALL_ROWS {
                rows.push(cols.iter().map(|c| c[k]).collect::<Vec<u8>>());
            }
        }
        rows.push(vec![]);
    }
    if let Ok(path) = std::env::var("HELL_PGM") {
        let w = rows.iter().map(|r| r.len()).max().unwrap();
        let mut f = format!("P5 {w} {} 255\n", rows.len()).into_bytes();
        for r in &rows {
            f.extend(
                r.iter()
                    .copied()
                    .chain(std::iter::repeat_n(60, w - r.len())),
            );
        }
        std::fs::write(path, f).unwrap();
    }
}
