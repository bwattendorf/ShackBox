//! The decoder against audio made by the keyer: clean, noisy, at several
//! speeds, and hand-sent (element and gap lengths jittered).
use cw::decoder::Decoder;
use cw::keyer::Keyer;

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
fn audio(key: &[bool], amp: f64, noise: f64, rng: &mut Rng) -> Vec<i16> {
    audio_at(PITCH, key, amp, noise, rng)
}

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

fn decode(samples: &[i16]) -> (String, f32) {
    decode_at(PITCH, samples)
}

fn decode_at(pitch: f32, samples: &[i16]) -> (String, f32) {
    let mut d = Decoder::new(FS, pitch);
    let mut s = String::new();
    for c in samples.chunks(160) {
        d.push(c, &mut |t| s.push_str(t));
    }
    (s.trim().to_string(), d.wpm())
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

/// The decoder starts out expecting 20 WPM, so at very different speeds it
/// may lose the first word while it locks on; after that, every character.
#[test]
fn clean_at_several_speeds() {
    for wpm in [12.0, 20.0, 30.0, 40.0] {
        let mut r = Rng(7);
        let (got, est) = decode(&audio(
            &keying(TEXT, wpm, wpm, 0.0, &mut r),
            8000.0,
            0.0,
            &mut r,
        ));
        if (wpm - 20.0f32).abs() <= 10.0 {
            assert_eq!(got, TEXT, "at {wpm} WPM");
        } else {
            assert!(
                got.ends_with("POTA DE W1BAW W1BAW K"),
                "at {wpm} WPM: {got}"
            );
        }
        assert!((est - wpm).abs() / wpm < 0.15, "speed {est} vs {wpm}");
    }
}

#[test]
fn speed_change_mid_stream() {
    let mut r = Rng(3);
    let mut k = keying("VVV VVV ", 15.0, 15.0, 0.0, &mut r);
    k.extend(keying(TEXT, 30.0, 30.0, 0.0, &mut r));
    let (got, _) = decode(&audio(&k, 8000.0, 0.0, &mut r));
    // Locks on to the new speed within the first word.
    assert!(
        got.starts_with("VVV VVV") && got.ends_with("POTA DE W1BAW W1BAW K"),
        "{got}"
    );
}

#[test]
fn farnsworth() {
    let mut r = Rng(5);
    let (got, _) = decode(&audio(
        &keying(TEXT, 10.0, 20.0, 0.0, &mut r),
        8000.0,
        0.0,
        &mut r,
    ));
    // The stretched gaps can read as a word gap until a few have been
    // heard (one stray space at most), then they are learned.
    assert!(errors(&got, TEXT) <= 1, "{got}");
    assert!(got.ends_with("POTA DE W1BAW W1BAW K"), "{got}");
}

#[test]
fn noisy() {
    // Tone amplitude 2000, noise 1500 rms over the 4 kHz audio band: the
    // tone stands well clear in a 250 Hz filter but is hard to see raw.
    let mut bad = 0;
    for seed in 0..10 {
        let mut r = Rng(100 + seed);
        let (got, _) = decode(&audio(
            &keying(TEXT, 20.0, 20.0, 0.0, &mut r),
            2000.0,
            1500.0,
            &mut r,
        ));
        bad += errors(&got, TEXT);
    }
    assert!(
        bad <= 5,
        "{bad} character errors in 10 runs of {} characters",
        TEXT.len()
    );
}

#[test]
fn noise_alone_prints_nothing() {
    // No signal at all, at noise levels from a quiet band to a loud one.
    // Without a squelch the decoder reads the noise as a stream of
    // characters (about 100 in 30 s).
    for noise in [20.0, 300.0, 1500.0, 3000.0, 8000.0] {
        let mut junk = 0;
        for seed in 0..10 {
            let mut r = Rng(500 + seed);
            let quiet = vec![false; 30 * FS as usize];
            junk += decode(&audio(&quiet, 0.0, noise, &mut r)).0.len();
        }
        assert!(
            junk <= 10,
            "{junk} characters from 300 s of noise at {noise}"
        );
    }
}

#[test]
fn a_signal_too_weak_to_read_gives_few_characters_not_a_flood() {
    // 4 dB down to below 0 dB in 250 Hz: not copyable, and the decoder must
    // say little rather than make up text.
    for noise in [3500.0, 4500.0, 6000.0] {
        for seed in 0..10 {
            let mut r = Rng(600 + seed);
            let (got, _) = decode(&audio(
                &keying(TEXT, 20.0, 20.0, 0.0, &mut r),
                2000.0,
                noise,
                &mut r,
            ));
            assert!(
                got.len() <= TEXT.len() + 4,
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
        let (got, _) = decode(&audio(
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
fn sensitivity_does_not_depend_on_where_the_pitch_falls_between_filter_bins() {
    // The 4 ms blocks have bins 250 Hz apart; 500 and 750 are bin centres
    // and 600 is not. Rounding the filter to the nearest bin costs a tone
    // between bins several dB. Each pitch gets the same message and noise.
    let mut results = Vec::new();
    for pitch in [500.0f32, 550.0, 600.0, 650.0, 700.0, 750.0] {
        let mut bad = 0;
        for seed in 0..20 {
            let mut r = Rng(300 + seed);
            let k = keying(TEXT, 20.0, 20.0, 0.0, &mut r);
            let (got, _) = decode_at(pitch, &audio_at(pitch, &k, 2000.0, 1800.0, &mut r));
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

#[test]
fn hand_sent() {
    // Every mark and gap off by up to 20%.
    let mut bad = 0;
    for seed in 0..10 {
        let mut r = Rng(200 + seed);
        let (got, _) = decode(&audio(
            &keying(TEXT, 18.0, 18.0, 0.2, &mut r),
            8000.0,
            100.0,
            &mut r,
        ));
        bad += errors(&got, TEXT);
    }
    assert!(bad <= 5, "{bad} character errors in 10 runs");
}

/// `cargo test -p cw --release --test decode -- --ignored --nocapture cw_noise_sweep`
#[test]
#[ignore]
fn cw_noise_sweep() {
    for noise in [1500.0, 2000.0, 2500.0, 3000.0, 3500.0, 4500.0, 6000.0] {
        let mut bad = 0;
        let mut junk = 0;
        for seed in 0..20 {
            let mut r = Rng(300 + seed);
            let (got, _) = decode(&audio(
                &keying(TEXT, 20.0, 20.0, 0.0, &mut r),
                2000.0,
                noise,
                &mut r,
            ));
            bad += errors(&got, TEXT);
            // The same noise with no signal at all: anything printed is junk.
            let quiet = vec![false; 30 * FS as usize];
            let (g, _) = decode(&audio(&quiet, 0.0, noise, &mut r));
            junk += g.len();
        }
        // Tone power is amp^2/2; noise power in 250 Hz is sigma^2 * 250/4000.
        let snr = 10.0 * (2000.0f64.powi(2) / 2.0 / (noise * noise * 250.0 / 4000.0)).log10();
        println!(
            "noise {noise:>5} ({snr:>4.1} dB in 250 Hz): {:>5.1}% wrong, {:>4.1} junk chars per 30 s of noise alone",
            100.0 * bad as f64 / (20 * TEXT.len()) as f64,
            junk as f64 / 20.0
        );
    }
}
