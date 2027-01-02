//! Pictures through fades, and pictures whose start was not heard (issue
//! #298): our own encoder's audio with noise, fades and a sample clock up
//! to 200 ppm off; how many of the lines sent outside the fades come out
//! right and in their place; which sounds start a picture that are none.
//! Made-up signals only.
use sstv::{Decoder, Encoder, Event, Image, Mode, ALL_MODES};
use std::f64::consts::TAU;

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> f64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        (self.0 >> 11) as f64 / (1u64 << 53) as f64
    }
    fn gauss(&mut self) -> f64 {
        (-2.0 * self.next().max(1e-300).ln()).sqrt() * (TAU * self.next()).cos()
    }
}

/// Noise of rms 1: white, falling to nothing at 6 kHz, or as after an FM
/// receiver's de-emphasis (falling from 800 Hz on).
struct Noise {
    rng: Rng,
    colour: usize,
    last: f64,
    lp: f64,
}
impl Noise {
    fn new(seed: u64, colour: usize) -> Noise {
        Noise {
            rng: Rng(seed),
            colour,
            last: 0.0,
            lp: 0.0,
        }
    }
    fn next(&mut self) -> f64 {
        const A: f64 = 0.342; // 1 - exp(-2 pi 800 / 12000)
        let g = self.rng.gauss();
        let v = match self.colour {
            1 => (g + self.last) / 2f64.sqrt(),
            2 => {
                self.lp += A * (g - self.lp);
                self.lp / (A / (2.0 - A)).sqrt()
            }
            _ => g,
        };
        self.last = g;
        v
    }
}

/// Bars, ramps and a slanting dark band: something in every line that shows
/// a shift to a side.
struct Card(Mode);
impl Card {
    fn px(&self, x: usize, y: usize) -> [u8; 3] {
        let (w, h) = (self.0.width(), self.0.height());
        if (x * h / w).abs_diff(y) < h / 24 {
            return [40; 3];
        }
        [
            (x * 255 / (w - 1)) as u8,
            (y / 2 * 2 * 255 / (h - 1)) as u8,
            if (x * 8 / w).is_multiple_of(2) {
                40
            } else {
                215
            },
        ]
    }
}
impl Image for Card {
    fn line(&mut self, y: usize, rgb: &mut [u8]) {
        for (x, p) in rgb.chunks_exact_mut(3).enumerate() {
            p.copy_from_slice(&self.px(x, y));
        }
    }
}

const LEAD: usize = 6_000;
/// Where the picture begins: the lead, the header and the VIS.
const FROM: f64 = (LEAD + 10_920) as f64;

/// A picture as sent by a clock `ppm` slow, between `LEAD` samples of
/// nothing and a second and a half.
fn sent(mode: Mode, ppm: f64) -> Vec<f64> {
    let mut e = Encoder::new();
    assert!(e.start(mode, 12_000));
    let mut card = Card(mode);
    let mut x = vec![0.0; LEAD];
    while let Some(s) = e.next_sample(&mut card) {
        x.push(f64::from(s));
    }
    x.resize(x.len() + 18_000, 0.0);
    let r = 1.0 / (1.0 + ppm * 1e-6);
    (0..((x.len() - 2) as f64 / r.max(1.0)) as usize)
        .map(|i| {
            let t = i as f64 * r;
            let (k, f) = (t as usize, t.fract());
            x[k] * (1.0 - f) + x[k + 1] * f
        })
        .collect()
}

/// Seconds from, seconds to, and the SNR there.
type Fade = (f64, f64, f64);

/// `x` as received: SNR `db` (the tone's power over all the noise's) but in
/// the fades, which are noise in the signal's place, not silence, as an FM
/// receiver gives. Their edges take 0.2 s.
fn heard(x: &[f64], db: f64, fades: &[Fade], noise: &mut Noise) -> Vec<i16> {
    x.iter()
        .enumerate()
        .map(|(i, &v)| {
            let t = i as f64 / 12_000.0;
            let mut s = db;
            for &(a, b, fdb) in fades {
                let depth = ((t - a + 0.1).min(b + 0.1 - t) / 0.2).clamp(0.0, 1.0);
                s = s.min(db + (fdb - db) * depth);
            }
            let r = 10f64.powf(s / 10.0);
            (v * (r / (1.0 + r)).sqrt() + 5_657.0 * noise.next() / (1.0 + r).sqrt()) as i16
        })
        .collect()
}

/// The mean error of `got` against line `y` as sent, `shift` pixels aside.
fn line_error(card: &Card, got: &[u8], y: usize, shift: i32) -> f64 {
    let w = card.0.width() as i32;
    let m = w / 10;
    let (mut s, mut n) = (0, 0);
    for x in (m..w - m).step_by(2) {
        let want = card.px((x - shift) as usize, y);
        for (c, v) in want.iter().enumerate() {
            s += u32::from(v.abs_diff(got[x as usize * 3 + c]));
            n += 1;
        }
    }
    f64::from(s) / f64::from(n)
}

/// Lines looked at, right, and right but 3 pixels (of 320) or more aside.
#[derive(Default, Debug)]
struct Score {
    lines: usize,
    good: usize,
    shifted: usize,
}

/// The lines `range` as sent, found `down` lines lower in `got`.
fn judge(
    sc: &mut Score,
    mode: Mode,
    got: &[Option<Vec<u8>>],
    range: std::ops::Range<usize>,
    down: usize,
) {
    let card = Card(mode);
    let px = mode.width() as i32 / 320;
    for y in range {
        sc.lines += 1;
        let Some(Some(l)) = got.get(y - down) else {
            continue;
        };
        let here = line_error(&card, l, y, 0);
        let (best, at) = (-20..=20)
            .map(|s| (line_error(&card, l, y, s * px), s))
            .fold((1e9, 0), |a, b| if b.0 < a.0 { b } else { a });
        if best + 5.0 < here && best < 30.0 && at.abs() > 2 {
            sc.shifted += 1;
        } else if here < 30.0 {
            sc.good += 1;
        }
    }
}

/// True if line `y` (and its neighbours: pairs, Scottie's red) was sent
/// wholly outside the fades.
fn outside(mode: Mode, y: usize, fades: &[Fade]) -> bool {
    let per = if mode.name().starts_with("PD") { 2 } else { 1 };
    let line = mode.line_ns() as f64 / 1e9;
    let t0 = FROM / 12_000.0 + (y / 2 * 2 / per) as f64 * line;
    let t1 = t0 + 2.2 * line;
    fades.iter().all(|f| t1 < f.0 - 0.1 || t0 > f.1 + 0.1)
}

/// What came out: each picture's start, its lines, how it ended.
#[derive(Default)]
struct Got {
    starts: Vec<Mode>,
    ends: Vec<bool>,
    lines: Vec<Option<Vec<u8>>>,
    shape_ok: bool,
}
impl Got {
    fn take(&mut self, e: Event) {
        match e {
            Event::Start(m) => {
                self.starts.push(m);
                self.lines = vec![None; m.height()];
                self.shape_ok = self.starts.len() == self.ends.len() + 1;
            }
            Event::Line { y, rgb } => {
                let y = usize::from(y);
                // In order, each once.
                self.shape_ok &= self.lines[y].is_none() && (y == 0 || self.lines[y - 1].is_some());
                self.lines[y] = Some(rgb.to_vec());
            }
            Event::End => self.ends.push(false),
            Event::Lost => self.ends.push(true),
        }
    }
}

/// The audio decoded in the radio's 20 ms blocks.
fn decode(x: &[i16]) -> (Got, Box<Decoder>) {
    let mut d = Box::new(Decoder::new());
    let mut g = Got::default();
    for c in x.chunks(240) {
        d.push(c, |e| g.take(e));
    }
    (g, d)
}

fn judge_outside(mode: Mode, g: &Got, fades: &[Fade]) -> Score {
    let mut sc = Score::default();
    for y in (0..mode.height()).filter(|y| outside(mode, *y, fades)) {
        judge(&mut sc, mode, &g.lines, y..y + 1, 0);
    }
    sc
}

/// Lines of a mode's picture right at this SNR, all else well.
fn snr_for(mode: Mode) -> f64 {
    match mode {
        Mode::M1 | Mode::M2 | Mode::S1 | Mode::SDX => 18.0,
        _ => 27.0, // short pixels
    }
}

#[test]
fn a_picture_goes_on_after_a_deep_fade_with_every_line_in_its_place() {
    for (k, mode) in [
        Mode::M1,
        Mode::M2,
        Mode::S1,
        Mode::R36,
        Mode::R72,
        Mode::PD120,
    ]
    .into_iter()
    .enumerate()
    {
        for ppm in [-200.0, 200.0] {
            let a = 1.41 + 0.25 * f64::from(mode.picture_seconds());
            let fades = [(a, a + 12.0, -40.0)];
            let mut noise = Noise::new(5 + k as u64, k % 3);
            let x = heard(&sent(mode, ppm), snr_for(mode), &fades, &mut noise);
            let (g, d) = decode(&x);
            let name = mode.name();
            assert_eq!(g.starts, [mode], "{name}");
            assert_eq!(g.ends, [false], "{name}: END");
            assert!(g.shape_ok && g.lines.iter().all(Option::is_some), "{name}");
            assert!(d.resumed() && !d.joined() && !d.gone(), "{name}");
            let sc = judge_outside(mode, &g, &fades);
            assert!(
                sc.lines > mode.height() / 2 && sc.shifted == 0 && sc.good * 100 >= sc.lines * 99,
                "{name} {ppm} ppm: {sc:?}"
            );
        }
    }
}

#[test]
fn a_signal_that_never_returns_ends_with_lost_at_the_pictures_length() {
    let mode = Mode::M2;
    let x = heard(
        &sent(mode, 0.0),
        18.0,
        &[(25.0, 99.0, -40.0)],
        &mut Noise::new(8, 1),
    );
    let (g, d) = decode(&x);
    assert_eq!((g.starts.len(), &g.ends[..]), (1, &[true][..]));
    assert!(g.lines.iter().all(Option::is_some) && g.shape_ok);
    assert!(d.gone() && !d.resumed());
}

#[test]
fn a_header_alone_is_given_up_after_a_few_lines() {
    let mode = Mode::M1;
    let x = heard(
        &sent(mode, 0.0),
        18.0,
        &[(1.45, 999.0, -40.0)],
        &mut Noise::new(8, 1),
    );
    let (g, _) = decode(&x[..12_000 * 20]);
    assert_eq!(g.ends, [true]);
    assert!(g.lines.iter().filter(|l| l.is_some()).count() < 20);
}

#[test]
fn a_new_vis_in_the_fade_starts_the_new_picture() {
    // Half of a Martin M1, a fade, and from its noise a Robot 36 from its
    // header on.
    let first = sent(Mode::M1, 100.0);
    let second = sent(Mode::R36, -100.0);
    let cut = 12_000 * 50;
    let mut x = first[..cut].to_vec();
    x.extend(&second);
    let fades = [(50.0 - 6.0, 50.0 + 0.3, -40.0)];
    let (g, d) = decode(&heard(&x, 27.0, &fades, &mut Noise::new(4, 2)));
    assert_eq!(g.starts, [Mode::M1, Mode::R36]);
    assert_eq!(g.ends, [true, false]);
    assert!(g.shape_ok && !d.joined());
    let sc = judge_outside(Mode::R36, &g, &[]);
    assert!(sc.good * 100 >= sc.lines * 99 && sc.shifted == 0, "{sc:?}");
}

#[test]
fn a_picture_whose_start_was_missed_is_joined_in_its_own_mode() {
    // Not the 128-line modes: their syncs are their full-height sisters'.
    let modes = ALL_MODES
        .into_iter()
        .filter(|m| !matches!(m, Mode::M3 | Mode::M4 | Mode::S3 | Mode::S4));
    for (k, mode) in modes.enumerate() {
        let ppm = [-200.0, 0.0, 200.0][k % 3];
        let x = heard(
            &sent(mode, ppm),
            snr_for(mode),
            &[],
            &mut Noise::new(21 + k as u64, k % 3),
        );
        let name = mode.name();
        let cut = (FROM + (0.3 + 0.017 * k as f64) * mode.picture_ns() as f64 * 12e-6) as usize;
        // At once after the run of syncs it takes: seven or so lines at most.
        let soon = cut + 9 * mode.line_ns() as usize * 12 / 1_000_000;
        let mut d = Box::new(Decoder::new());
        let mut g = Got::default();
        for c in x[cut..soon].chunks(240) {
            d.push(c, |e| g.take(e));
        }
        assert_eq!(g.starts, [mode], "{name}");
        assert!(d.joined(), "{name}");
        for c in x[soon..].chunks(240) {
            d.push(c, |e| g.take(e));
        }
        assert_eq!(g.starts.len(), 1, "{name}");
        // Which line came first: the one that fits; then all after it.
        let card = Card(mode);
        let h = mode.height();
        let third = g.lines[2].as_ref().unwrap();
        let (_, down) = (h / 4..h / 2 + 24)
            .map(|y| (line_error(&card, third, y, 0), y - 2))
            .fold((1e9, 0), |a, b| if b.0 < a.0 { b } else { a });
        let down = down / 2 * 2; // the card's lines are alike two by two
        let mut sc = Score::default();
        judge(&mut sc, mode, &g.lines, down..h - 4, down);
        let near = sc.good * 100 >= sc.lines * 97 && sc.shifted * 100 <= sc.lines;
        assert!(near, "{name} from line {down}: {sc:?}");
    }
}

/// Sounds that are no picture, 1 about full.
fn no_picture(kind: usize, i: usize, s: &mut Noise, v: &mut Voice) -> f64 {
    let t = i as f64 / 12_000.0;
    match kind {
        0..=2 => 0.5 * s.next(),
        3 => v.next(&mut s.rng),
        4 => 0.8 * v.next(&mut s.rng) + 0.15 * s.next(),
        // A tone at the sync's frequency keyed as Morse dots, 12 a second.
        5 => (TAU * 1200.0 * t).sin() * f64::from(u8::from(((t * 24.0) as u64).is_multiple_of(2))),
        // 1200 and 2200 Hz by turns, as packet's flags.
        6 => v.tone(if (i / 10).is_multiple_of(8) {
            2200.0
        } else {
            1200.0
        }),
        // RTTY's two tones at random, 45 baud.
        _ => {
            if i.is_multiple_of(264) {
                v.pitch = if s.rng.next() < 0.5 { 1275.0 } else { 1445.0 };
            }
            v.tone(v.pitch)
        }
    }
}

/// Speech-like: a buzz or a hiss through three resonances that move from
/// one syllable to the next.
#[derive(Default)]
struct Voice {
    next: usize,
    i: usize,
    f: [f64; 3],
    to: [f64; 3],
    z: [[f64; 2]; 3],
    a: f64,
    a_to: f64,
    pitch: f64,
    phase: f64,
    buzz: bool,
}
impl Voice {
    fn tone(&mut self, hz: f64) -> f64 {
        self.phase = (self.phase + hz / 12_000.0).fract();
        0.7 * (TAU * self.phase).sin()
    }
    fn next(&mut self, r: &mut Rng) -> f64 {
        if self.i >= self.next {
            self.next = self.i + 600 + (2400.0 * r.next()) as usize;
            self.to = [
                250.0 + 600.0 * r.next(),
                800.0 + 1500.0 * r.next(),
                2200.0 + 800.0 * r.next(),
            ];
            self.a_to = if r.next() < 0.2 {
                0.0
            } else {
                0.3 + 0.7 * r.next()
            };
            self.buzz = r.next() < 0.7;
            self.pitch = 90.0 + 120.0 * r.next();
        }
        self.i += 1;
        self.a += 0.004 * (self.a_to - self.a);
        self.phase += self.pitch / 12_000.0;
        let e = if !self.buzz {
            0.7 * r.gauss()
        } else if self.phase >= 1.0 {
            self.phase -= 1.0;
            8.0
        } else {
            0.0
        };
        let mut out = 0.0;
        for k in 0..3 {
            self.f[k] += 0.002 * (self.to[k] - self.f[k]);
            let p = (-std::f64::consts::PI * [80.0, 100.0, 140.0][k] / 12_000.0).exp();
            let y = e * (1.0 - p) + 2.0 * p * (TAU * self.f[k] / 12_000.0).cos() * self.z[k][0]
                - p * p * self.z[k][1];
            self.z[k] = [y, self.z[k][0]];
            out += [1.0, 0.9, 0.6][k] * y;
        }
        2.0 * self.a * out
    }
}

fn false_starts(minutes: usize) -> usize {
    let mut all = 0;
    for kind in 0..8 {
        let mut noise = Noise::new(1000 + kind as u64, kind.min(2));
        let mut voice = Voice::default();
        let mut d = Box::new(Decoder::new());
        let mut n = 0;
        let mut b = [0i16; 240];
        for block in 0..minutes * 60 * 50 {
            for (k, v) in b.iter_mut().enumerate() {
                *v = (10_000.0 * no_picture(kind, block * 240 + k, &mut noise, &mut voice)) as i16;
            }
            d.push(&b, |e| n += usize::from(matches!(e, Event::Start(_))));
        }
        println!("sound {kind}: {n} false starts in {minutes} min");
        all += n;
    }
    all
}

#[test]
fn noise_speech_and_data_start_no_picture() {
    assert_eq!(false_starts(4), 0);
}

#[test]
#[ignore = "40 minutes of each sound: a minute or more to run"]
fn noise_speech_and_data_start_no_picture_long() {
    assert_eq!(false_starts(40), 0);
}

/// The numbers: `cargo test -p sstv --release --test fade sweep --
/// --ignored --nocapture`.
#[test]
#[ignore = "prints a table: minutes to run"]
fn sweep() {
    for mode in [Mode::M1, Mode::M2, Mode::S1, Mode::R36, Mode::PD120] {
        for db in [-40.0, -3.0, 3.0] {
            for len in [1.0, 3.0, 8.0, 15.0, 25.0] {
                let mut all = Score::default();
                let (mut starts, mut lost) = (0, 0);
                for k in 0..9 {
                    let part = 0.15 + 0.05 * f64::from(k);
                    let a = 1.41 + part * f64::from(mode.picture_seconds());
                    let fades = [(a, a + len, db)];
                    let ppm = f64::from(k / 3 - 1) * 200.0;
                    let mut noise = Noise::new(99 + k as u64, k as usize % 3);
                    let (g, _) =
                        decode(&heard(&sent(mode, ppm), snr_for(mode), &fades, &mut noise));
                    starts += g.starts.len();
                    lost += g.ends.iter().filter(|l| **l).count();
                    let sc = judge_outside(mode, &g, &fades);
                    all.lines += sc.lines;
                    all.good += sc.good;
                    all.shifted += sc.shifted;
                }
                println!(
                    "{:10} fade {len:2} s to {db:3} dB: {:5.1} % good, {:3.1} % shifted; {starts} starts, {lost} lost of 9",
                    mode.name(),
                    100.0 * all.good as f64 / all.lines as f64,
                    100.0 * all.shifted as f64 / all.lines as f64
                );
            }
        }
    }
}
