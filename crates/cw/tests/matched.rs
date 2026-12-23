//! The matched-filter decoder on keyer audio: clean, several speeds,
//! Farnsworth, hand-sent, noise alone, and weak-signal copy, plus a sweep
//! (ignored) that compares it with the plain decoder on identical audio.
use cw::decoder::Decoder;
use cw::keyer::Keyer;
use cw::matched::MatchedDecoder;

const FS: u32 = 8000;
const PITCH: f32 = 600.0;

struct Rng(u64);
impl Rng {
    fn u(&mut self) -> f64 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        ((x >> 11) as f64 + 0.5) / (1u64 << 53) as f64
    }
    fn gauss(&mut self) -> f64 {
        let (a, b) = (self.u(), self.u());
        (-2.0 * a.ln()).sqrt() * (2.0 * std::f64::consts::PI * b).cos()
    }
}

/// Key states from the keyer at the audio rate. With `jitter`, each run of
/// marks or gaps is stretched or squeezed by up to that fraction.
fn keying(text: &str, wpm: f32, char_wpm: f32, jitter: f64, rng: &mut Rng) -> Vec<bool> {
    let mut k = Keyer::new(FS);
    k.set_speed(wpm, char_wpm, 50);
    k.send(text);
    let mut runs: Vec<(bool, usize)> = vec![(false, FS as usize / 2)];
    while k.busy() {
        let s = k.tick();
        match runs.last_mut() {
            Some((st, n)) if *st == s => *n += 1,
            _ => runs.push((s, 1)),
        }
    }
    runs.push((false, FS as usize));
    let mut v = Vec::new();
    for (s, n) in runs {
        let f = 1.0 + jitter * (2.0 * rng.u() - 1.0);
        v.extend(std::iter::repeat_n(s, (n as f64 * f) as usize));
    }
    v
}

/// Keyed tone with 5 ms raised-cosine edges (as Open705's tx.c), plus noise.
fn audio_at(pitch: f32, key: &[bool], amp: f64, noise: f64, rng: &mut Rng) -> Vec<i16> {
    let ramp = (0.005 * FS as f64) as i32;
    let mut env = 0i32;
    key.iter()
        .enumerate()
        .map(|(i, &k)| {
            env = if k {
                (env + 1).min(ramp)
            } else {
                (env - 1).max(0)
            };
            let e = 0.5 - 0.5 * (std::f64::consts::PI * env as f64 / ramp as f64).cos();
            let t = i as f64 / FS as f64;
            let v = amp * e * (2.0 * std::f64::consts::PI * pitch as f64 * t).sin()
                + noise * rng.gauss();
            v.clamp(-32767.0, 32767.0) as i16
        })
        .collect()
}

fn audio(key: &[bool], amp: f64, noise: f64, rng: &mut Rng) -> Vec<i16> {
    audio_at(PITCH, key, amp, noise, rng)
}

/// Keyed tone with a slow amplitude fade (QSB): the tone amplitude is
/// multiplied by a sine at `fade_hz` going from `depth` to 1.0.
fn audio_qsb(
    key: &[bool],
    amp: f64,
    noise: f64,
    fade_hz: f64,
    depth: f64,
    rng: &mut Rng,
) -> Vec<i16> {
    let ramp = (0.005 * FS as f64) as i32;
    let mut env = 0i32;
    key.iter()
        .enumerate()
        .map(|(i, &k)| {
            env = if k {
                (env + 1).min(ramp)
            } else {
                (env - 1).max(0)
            };
            let e = 0.5 - 0.5 * (std::f64::consts::PI * env as f64 / ramp as f64).cos();
            let t = i as f64 / FS as f64;
            let fade = depth
                + (1.0 - depth) * 0.5 * (1.0 + (2.0 * std::f64::consts::PI * fade_hz * t).sin());
            let v = amp * fade * e * (2.0 * std::f64::consts::PI * PITCH as f64 * t).sin()
                + noise * rng.gauss();
            v.clamp(-32767.0, 32767.0) as i16
        })
        .collect()
}

fn decode_matched(samples: &[i16]) -> (String, f32) {
    decode_matched_at(PITCH, samples)
}
fn decode_matched_at(pitch: f32, samples: &[i16]) -> (String, f32) {
    let mut d = MatchedDecoder::new(FS, pitch);
    let mut s = String::new();
    for c in samples.chunks(160) {
        d.push(c, &mut |t| s.push_str(t));
    }
    (s.trim().to_string(), d.wpm())
}

fn decode_plain(samples: &[i16]) -> String {
    let mut d = Decoder::new(FS, PITCH);
    let mut s = String::new();
    for c in samples.chunks(160) {
        d.push(c, &mut |t| s.push_str(t));
    }
    s.trim().to_string()
}

/// Characters wrong, by edit distance.
fn errors(a: &str, b: &str) -> usize {
    let (a, b): (Vec<char>, Vec<char>) = (a.chars().collect(), b.chars().collect());
    let mut d: Vec<usize> = (0..=b.len()).collect();
    for i in 1..=a.len() {
        let mut prev = d[0];
        d[0] = i;
        for j in 1..=b.len() {
            let cur = d[j];
            d[j] = (d[j] + 1)
                .min(d[j - 1] + 1)
                .min(prev + (a[i - 1] != b[j - 1]) as usize);
            prev = cur;
        }
    }
    d[b.len()]
}

const TEXT: &str = "CQ POTA DE W1BAW W1BAW K";

#[test]
fn clean_at_several_speeds() {
    // The matched filter integrates over a dot, so its squelch has to wait
    // out a noise burst (about a dot) before it opens; well above the 20 WPM
    // it starts from, that costs the opening character while it locks, but
    // the rest copies exactly.
    for wpm in [12.0, 20.0, 30.0, 40.0] {
        let mut r = Rng(7);
        let (got, est) = decode_matched(&audio(
            &keying(TEXT, wpm, wpm, 0.0, &mut r),
            8000.0,
            0.0,
            &mut r,
        ));
        if wpm <= 20.0 {
            assert_eq!(got, TEXT, "at {wpm} WPM");
        } else {
            // The opening character may be lost; everything after it is exact.
            assert!(
                got.ends_with("Q POTA DE W1BAW W1BAW K"),
                "at {wpm} WPM: {got}"
            );
        }
        assert!((est - wpm).abs() / wpm < 0.15, "speed {est} vs {wpm}");
    }
}

#[test]
fn farnsworth() {
    let mut r = Rng(5);
    let (got, _) = decode_matched(&audio(
        &keying(TEXT, 10.0, 20.0, 0.0, &mut r),
        8000.0,
        0.0,
        &mut r,
    ));
    assert!(errors(&got, TEXT) <= 1, "{got}");
    assert!(got.ends_with("POTA DE W1BAW W1BAW K"), "{got}");
}

#[test]
fn noise_alone_prints_nothing() {
    for noise in [20.0, 300.0, 1500.0, 3000.0, 8000.0] {
        let mut junk = 0;
        for seed in 0..10 {
            let mut r = Rng(500 + seed);
            let quiet = vec![false; 30 * FS as usize];
            junk += decode_matched(&audio(&quiet, 0.0, noise, &mut r)).0.len();
        }
        assert!(
            junk <= 10,
            "{junk} characters from 300 s of noise at {noise}"
        );
    }
}

#[test]
fn a_signal_too_weak_to_read_stays_bounded_not_a_flood() {
    // Below about 4 dB the matched filter still hears the signal (that is the
    // point of it), so unlike the plain decoder it keeps trying to copy
    // rather than falling silent, and the copy is corrupted. It must stay
    // bounded, though — roughly the length of the message, never a runaway
    // stream of invented characters (pure noise with no signal is silent;
    // see `noise_alone_prints_nothing`).
    for noise in [3500.0, 4500.0, 6000.0] {
        for seed in 0..10 {
            let mut r = Rng(600 + seed);
            let (got, _) = decode_matched(&audio(
                &keying(TEXT, 20.0, 20.0, 0.0, &mut r),
                2000.0,
                noise,
                &mut r,
            ));
            assert!(
                got.len() <= 3 * TEXT.len(),
                "{} characters from a {}-character message at noise {noise}: {got}",
                got.len(),
                TEXT.len()
            );
        }
    }
}

#[test]
fn copy_at_nine_db_in_250_hz() {
    // Tone 2000, noise 2000 rms over 4 kHz is 9 dB in 250 Hz.
    let mut bad = 0;
    for seed in 0..20 {
        let mut r = Rng(300 + seed);
        let (got, _) = decode_matched(&audio(
            &keying(TEXT, 20.0, 20.0, 0.0, &mut r),
            2000.0,
            2000.0,
            &mut r,
        ));
        bad += errors(&got, TEXT);
    }
    let pct = 100.0 * bad as f64 / (20 * TEXT.len()) as f64;
    assert!(pct <= 5.0, "{pct:.1}% of characters wrong");
}

#[test]
fn copy_at_seven_db_in_250_hz() {
    // Tone 2000, noise 2500 rms is 7.1 dB in 250 Hz: the plain decoder's
    // weak spot (about 25% wrong). The matched filter must not regress it.
    let mut bad = 0;
    for seed in 0..20 {
        let mut r = Rng(400 + seed);
        let (got, _) = decode_matched(&audio(
            &keying(TEXT, 20.0, 20.0, 0.0, &mut r),
            2000.0,
            2500.0,
            &mut r,
        ));
        bad += errors(&got, TEXT);
    }
    let pct = 100.0 * bad as f64 / (20 * TEXT.len()) as f64;
    assert!(pct <= 20.0, "{pct:.1}% of characters wrong");
}

#[test]
fn hand_sent() {
    // Every mark and gap off by up to 20%.
    let mut bad = 0;
    for seed in 0..10 {
        let mut r = Rng(200 + seed);
        let (got, _) = decode_matched(&audio(
            &keying(TEXT, 18.0, 18.0, 0.2, &mut r),
            8000.0,
            100.0,
            &mut r,
        ));
        bad += errors(&got, TEXT);
    }
    assert!(bad <= 5, "{bad} character errors in 10 runs");
}

#[test]
fn sensitivity_does_not_depend_on_where_the_pitch_falls_between_bins() {
    let mut results = Vec::new();
    for pitch in [500.0f32, 550.0, 600.0, 650.0, 700.0, 750.0] {
        let mut bad = 0;
        for seed in 0..20 {
            let mut r = Rng(300 + seed);
            let k = keying(TEXT, 20.0, 20.0, 0.0, &mut r);
            let (got, _) = decode_matched_at(pitch, &audio_at(pitch, &k, 2000.0, 1800.0, &mut r));
            bad += errors(&got, TEXT);
        }
        results.push((pitch, bad));
    }
    let (min, max) = results
        .iter()
        .fold((usize::MAX, 0), |(lo, hi), &(_, b)| (lo.min(b), hi.max(b)));
    assert!(
        max <= min + 20,
        "errors by pitch differ too much: {results:?}"
    );
}

/// `cargo test -p cw --release --test matched -- --ignored --nocapture compare`
#[test]
#[ignore]
fn compare_matched_vs_plain() {
    println!("\n  SNR sweep (20 WPM, CER %), matched filter vs plain decoder:");
    println!(
        "  {:>6}  {:>8}  {:>8}  {:>8}",
        "noise", "dB/250Hz", "matched", "plain"
    );
    for noise in [1500.0, 2000.0, 2500.0, 3000.0, 3500.0, 4500.0, 6000.0] {
        let (mut bad_m, mut bad_p) = (0, 0);
        for seed in 0..20 {
            let mut r = Rng(300 + seed);
            let k = keying(TEXT, 20.0, 20.0, 0.0, &mut r);
            let a = audio(&k, 2000.0, noise, &mut r);
            bad_m += errors(&decode_matched(&a).0, TEXT);
            bad_p += errors(&decode_plain(&a), TEXT);
        }
        let snr = 10.0 * (2000.0f64.powi(2) / 2.0 / (noise * noise * 250.0 / 4000.0)).log10();
        let n = (20 * TEXT.len()) as f64;
        println!(
            "  {noise:>6}  {snr:>8.1}  {:>7.1}%  {:>7.1}%",
            100.0 * bad_m as f64 / n,
            100.0 * bad_p as f64 / n
        );
    }
    // 5 / 7 / 9 / 11 dB points called out, exactly as in the report.
    println!("\n  named SNR points (noise rms for each, in a 250 Hz band):");
    for (db, noise) in [(11.0, 1550.0), (9.0, 2000.0), (7.0, 2520.0), (5.0, 3170.0)] {
        let (mut bad_m, mut bad_p) = (0, 0);
        for seed in 0..20 {
            let mut r = Rng(700 + seed);
            let k = keying(TEXT, 20.0, 20.0, 0.0, &mut r);
            let a = audio(&k, 2000.0, noise, &mut r);
            bad_m += errors(&decode_matched(&a).0, TEXT);
            bad_p += errors(&decode_plain(&a), TEXT);
        }
        let n = (20 * TEXT.len()) as f64;
        println!(
            "  {db:>4} dB (noise {noise:>6}): matched {:>6.1}%  plain {:>6.1}%",
            100.0 * bad_m as f64 / n,
            100.0 * bad_p as f64 / n
        );
    }
    // Hand-sent timing (18 WPM, 20% jitter, light noise).
    let (mut hm, mut hp) = (0, 0);
    for seed in 0..10 {
        let mut r = Rng(200 + seed);
        let k = keying(TEXT, 18.0, 18.0, 0.2, &mut r);
        let a = audio(&k, 8000.0, 100.0, &mut r);
        hm += errors(&decode_matched(&a).0, TEXT);
        hp += errors(&decode_plain(&a), TEXT);
    }
    println!(
        "\n  hand-sent (18 WPM, 20% jitter): matched {hm} errors, plain {hp} errors (10 runs)"
    );
    // QSB: a slow fade (0.3 Hz) at moderate noise (1500), peak tone 2200,
    // swept by fade depth (the fraction the tone drops to at the bottom).
    println!("\n  QSB fade (0.3 Hz, peak tone 2200, noise 1500, 20 WPM):");
    println!("  {:>10}  {:>8}  {:>8}", "fade depth", "matched", "plain");
    for depth in [0.6, 0.4, 0.25] {
        let (mut qm, mut qp) = (0, 0);
        for seed in 0..20 {
            let mut r = Rng(900 + seed);
            let k = keying(TEXT, 20.0, 20.0, 0.0, &mut r);
            let a = audio_qsb(&k, 2200.0, 1500.0, 0.3, depth, &mut r);
            qm += errors(&decode_matched(&a).0, TEXT);
            qp += errors(&decode_plain(&a), TEXT);
        }
        let n = (20 * TEXT.len()) as f64;
        println!(
            "  {depth:>10.2}  {:>7.1}%  {:>7.1}%",
            100.0 * qm as f64 / n,
            100.0 * qp as f64 / n
        );
    }
}

/// `cargo test -p cw --release --test matched -- --ignored --nocapture highsnr_strings`
#[test]
#[ignore]
fn highsnr_strings() {
    for noise in [1500.0, 1550.0] {
        println!("noise {noise}:");
        for seed in 0..20 {
            let mut r = Rng(300 + seed);
            let k = keying(TEXT, 20.0, 20.0, 0.0, &mut r);
            let a = audio(&k, 2000.0, noise, &mut r);
            let (gm, _) = decode_matched(&a);
            if gm != TEXT {
                println!("  seed {seed:3} M: {gm:?}");
            }
        }
    }
}

/// `cargo test -p cw --release --test matched -- --ignored --nocapture noisestats`
#[test]
#[ignore]
fn noisestats() {
    use cw::matched::MatchedDecoder;
    for noise in [20.0, 300.0, 1500.0, 3000.0, 8000.0] {
        let mut maxratio = 0.0f32;
        let mut opens = 0u32;
        for seed in 0..10 {
            let mut r = Rng(500 + seed);
            let quiet = vec![false; 30 * FS as usize];
            let a = audio(&quiet, 0.0, noise, &mut r);
            let mut d = MatchedDecoder::new(FS, PITCH);
            let mut was = false;
            for c in a.chunks(160) {
                d.push(c, &mut |_t| {});
                let (hi, lo, open) = d.levels();
                maxratio = maxratio.max(hi / lo);
                if open && !was {
                    opens += 1;
                }
                was = open;
            }
        }
        println!("noise {noise:>6}: opens {opens:>3}, maxratio {maxratio:>5.2}");
    }
}

/// `cargo test -p cw --release --test matched -- --ignored --nocapture noisejunk`
#[test]
#[ignore]
fn noisejunk() {
    for noise in [20.0, 300.0, 1500.0, 3000.0, 8000.0] {
        let mut junk = 0;
        let mut worst = 0;
        for seed in 0..10 {
            let mut r = Rng(500 + seed);
            let quiet = vec![false; 30 * FS as usize];
            let c = decode_matched(&audio(&quiet, 0.0, noise, &mut r)).0.len();
            junk += c;
            worst = worst.max(c);
        }
        println!("noise {noise:>6}: {junk} chars total (worst seed {worst}) in 10x30s");
    }
}

/// `cargo test -p cw --release --test matched -- --ignored --nocapture cleanout`
#[test]
#[ignore]
fn cleanout() {
    for wpm in [12.0, 20.0, 30.0, 40.0] {
        let mut r = Rng(7);
        let (got, est) = decode_matched(&audio(
            &keying(TEXT, wpm, wpm, 0.0, &mut r),
            8000.0,
            0.0,
            &mut r,
        ));
        println!("{wpm:>4} WPM (est {est:>4.1}): {got:?}");
    }
}
