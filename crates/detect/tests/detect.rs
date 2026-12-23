//! The mode detector against synthetic signals made by the other crates'
//! transmitters (and, for FT8, an independent tone synthesiser), at a range of
//! signal to noise ratios. The sweep prints the confusion matrix; the tests
//! assert what it showed.
use detect::{Detection, Detector, Mode, WINDOW};

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> f32 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (self.0 >> 40) as f32 / (1u64 << 24) as f32
    }
    fn gauss(&mut self) -> f32 {
        let mut s = 0.0;
        for _ in 0..12 {
            s += self.next();
        }
        s - 6.0
    }
}

const FS: f64 = 12_000.0;
const LEN: usize = 12_000 * 14;

// ---- signal makers: each returns about 14 s of 12 kHz audio at amplitude ~6000

fn tone_audio(freqs: impl Iterator<Item = f64>, amp: f64) -> Vec<i16> {
    let mut ph = 0.0f64;
    freqs
        .map(|f| {
            ph += 2.0 * std::f64::consts::PI * f / FS;
            (amp * ph.sin()) as i16
        })
        .collect()
}

fn cw(freq: f64, wpm: f32) -> Vec<i16> {
    let mut k = cw::keyer::Keyer::new(1000);
    k.set_speed(wpm, wpm, 50);
    k.send("CQ CQ CQ DE W1BAW W1BAW PSE K CQ CQ DE W1BAW K ");
    let mut env = 0.0f64;
    let mut out = Vec::new();
    let mut ph = 0.0f64;
    'a: loop {
        let on = k.tick();
        for _ in 0..12 {
            env += ((on as u8 as f64) - env) * 0.04; // ~2 ms edges
            ph += 2.0 * std::f64::consts::PI * freq / FS;
            out.push((6000.0 * env * ph.sin()) as i16);
        }
        if !k.busy() && out.len() > 12_000 * 4 {
            break 'a;
        }
        if out.len() > LEN {
            break;
        }
    }
    out
}

fn rtty(mark: f64, shift: f64) -> Vec<i16> {
    let mut m = rtty::modulator::Modulator::new();
    m.configure(
        rtty::Baud::B45_45,
        (mark - 1000.0) as i32,
        shift as i32,
        false,
    );
    m.send(b"RYRYRY CQ CQ CQ DE W1BAW W1BAW K THE QUICK BROWN FOX 0123456789\r\n");
    m.start();
    m.stop();
    let mut ph = 0.0f64;
    let mut out = Vec::new();
    let mut n = 0u32;
    while let Some(q) = m.next_sample() {
        ph += 2.0 * std::f64::consts::PI * (1000.0 + q as f64 * 4000.0 / 32768.0) / 24_000.0;
        if n.is_multiple_of(2) {
            out.push((6000.0 * ph.sin()) as i16);
        }
        n += 1;
    }
    out
}

fn hell(freq: f64) -> Vec<i16> {
    let mut m = hell::modulator::Modulator::new();
    m.set_tone(freq as f32);
    m.send(b"CQ CQ CQ DE W1BAW W1BAW K THE QUICK BROWN FOX 73");
    m.start();
    m.stop();
    let mut out = Vec::new();
    let mut n = 0u32;
    while let Some(v) = m.next_sample() {
        if n.is_multiple_of(2) {
            out.push(v);
        }
        n += 1;
    }
    out
}

fn afsk() -> Vec<i16> {
    let mut m = aprs::afsk::Modulator::new();
    m.init();
    let mut out = Vec::new();
    let mut frame = Vec::new();
    // A plausible frame body: addresses, control, PID, text.
    frame.extend_from_slice(b"APRS  W1BAW \x03\xf0>test packet for the detector");
    for _ in 0..8 {
        m.send(&frame);
        let mut n = 0u32;
        while !m.done() {
            let v = m.next_sample();
            if n.is_multiple_of(2) {
                out.push(v);
            }
            n += 1;
        }
        m.clear_done();
    }
    out
}

fn ft8(base: f64) -> Vec<i16> {
    let payload = ft8::message::pack("CQ W1BAW FN42").unwrap();
    let sym = ft8::symbols(&payload);
    let f = sym
        .iter()
        .flat_map(|&s| std::iter::repeat_n(base + 6.25 * s as f64, (0.16 * FS) as usize));
    tone_audio(f, 6000.0)
}

/// BPSK at 31.25 baud: a phase reversal for each zero bit, amplitude following
/// a raised cosine through every reversal (so the level dips to nothing).
fn psk31(freq: f64, idle: bool) -> Vec<i16> {
    psk(freq, 31.25, idle)
}

/// The same at any baud rate (PSK63 is 62.5).
fn psk(freq: f64, baud: f64, idle: bool) -> Vec<i16> {
    let mut rng = Rng(99);
    let sym = (FS / baud) as usize; // 384 at 31.25
    let mut out = Vec::new();
    let mut ph = 0.0f64;
    let mut sign = 1.0f64;
    let mut prev = 1.0f64;
    while out.len() < LEN {
        // A zero bit reverses the phase; idle is all zeros.
        let zero = idle || rng.next() < 0.5;
        let next = if zero { -sign } else { sign };
        for i in 0..sym {
            let t = i as f64 / sym as f64;
            let amp = if zero {
                (std::f64::consts::PI * t).cos() * 0.5 + 0.5
            } else {
                1.0
            };
            // Reversal: the amplitude comes down to zero at the symbol edge
            // and goes up with the new sign.
            let level = if zero {
                if t < 0.5 {
                    sign * (std::f64::consts::PI * t).cos()
                } else {
                    next * -(std::f64::consts::PI * t).cos()
                }
            } else {
                sign
            };
            let _ = (amp, prev);
            ph += 2.0 * std::f64::consts::PI * freq / FS;
            out.push((6000.0 * level * ph.sin()) as i16);
        }
        prev = sign;
        sign = next;
    }
    out
}

fn wspr(base: f64) -> Vec<i16> {
    let p = wspr::pack("W1BAW", "FN42", 30).unwrap();
    let sym = wspr::encode(p);
    let n = (0.6827 * FS) as usize;
    let f = sym
        .iter()
        .flat_map(|&s| std::iter::repeat_n(base + 1.4648 * s as f64, n));
    tone_audio(f, 6000.0)
}

fn carrier(freq: f64) -> Vec<i16> {
    tone_audio(std::iter::repeat_n(freq, LEN), 6000.0)
}

/// Add white noise so that the signal's power over 2500 Hz sits `snr_db` above
/// the noise's, then cut a six second window starting `skip` samples in.
fn at_snr(sig: &[i16], snr_db: f64, seed: u64, skip: usize) -> Vec<i16> {
    let p: f64 = sig.iter().map(|&v| (v as f64) * (v as f64)).sum::<f64>() / sig.len() as f64;
    // Noise power per sample is sigma^2 over 6000 Hz; in 2500 Hz it is scaled.
    let sigma = (p / 10f64.powf(snr_db / 10.0) * 6000.0 / 2500.0).sqrt();
    let mut rng = Rng(seed);
    let mut v: Vec<i16> = sig
        .iter()
        .cycle()
        .skip(skip)
        .take(WINDOW)
        .map(|&x| (x as f64 + sigma * rng.gauss() as f64) as i16)
        .collect();
    v.truncate(WINDOW);
    v
}

fn run(audio: &[i16]) -> Detection {
    let mut d = Detector::new();
    let mut got = None;
    for c in audio.chunks(997) {
        if let Some(r) = d.push(c) {
            got = Some(r);
        }
    }
    got.expect("six seconds in, one answer out")
}

fn noise_only(seed: u64, sigma: f32) -> Vec<i16> {
    let mut rng = Rng(seed);
    (0..WINDOW).map(|_| (sigma * rng.gauss()) as i16).collect()
}

fn signals() -> Vec<(&'static str, Mode, Vec<i16>)> {
    vec![
        ("cw 15 wpm", Mode::Cw, cw(700.0, 15.0)),
        ("cw 25 wpm", Mode::Cw, cw(900.0, 25.0)),
        ("cw 35 wpm", Mode::Cw, cw(600.0, 35.0)),
        ("rtty 170", Mode::Rtty, rtty(2125.0, 170.0)),
        ("rtty 425", Mode::Rtty, rtty(1500.0, 425.0)),
        ("afsk 1200", Mode::Afsk1200, afsk()),
        ("hell", Mode::Hell, hell(980.0)),
        ("ft8", Mode::Ft8, ft8(1500.0)),
        ("carrier", Mode::Carrier, carrier(1000.0)),
        ("psk31 idle", Mode::Psk31, psk31(1000.0, true)),
        ("psk31 data", Mode::Psk31, psk31(1400.0, false)),
        ("psk63 data", Mode::Psk63, psk(1300.0, 62.5, false)),
        ("psk63 idle", Mode::Psk63, psk(1700.0, 62.5, true)),
        ("wspr", Mode::Wspr, wspr(1500.0)),
    ]
}

/// `cargo test -p detect --release --test detect -- --ignored --nocapture sweep`
#[test]
#[ignore]
fn sweep() {
    for snr in [20.0, 10.0, 0.0, -5.0, -10.0, -15.0] {
        println!("--- {snr} dB in 2500 Hz");
        for (name, want, sig) in signals() {
            let mut line = String::new();
            for k in 0..6 {
                let skip = (k * 13_001) % sig.len().saturating_sub(WINDOW).max(1);
                let r = run(&at_snr(&sig, snr, 10 + k as u64, skip));
                line += &format!("{:?}({}) ", r.mode, r.confidence);
            }
            println!("{name:<10} want {want:?}: {line}");
        }
    }
    println!("--- noise only");
    for sigma in [100.0f32, 1000.0, 5000.0] {
        let r: Vec<_> = (0..6).map(|s| run(&noise_only(s, sigma)).mode).collect();
        println!("sigma {sigma}: {r:?}");
    }
}

// ---- tests ------------------------------------------------------------

fn windows(sig: &[i16], snr: f64) -> Vec<Detection> {
    (0..6)
        .map(|k| {
            let skip = (k * 13_001) % sig.len().saturating_sub(WINDOW).max(1);
            run(&at_snr(sig, snr, 10 + k as u64, skip))
        })
        .collect()
}

#[test]
fn every_mode_is_named_right_at_ten_db_and_zero_db() {
    for snr in [20.0, 10.0, 0.0] {
        for (name, want, sig) in signals() {
            let rs = windows(&sig, snr);
            if want == Mode::Wspr {
                // Some six second stretches of WSPR use only a couple of
                // neighbouring tones and look like a carrier: those may be
                // "carrier" or "unknown", but most are named.
                let named = rs.iter().filter(|r| r.mode == Mode::Wspr).count();
                assert!(
                    named * 2 >= rs.len(),
                    "{name} at {snr} dB named in {named} of {}: {rs:?}",
                    rs.len()
                );
                for r in &rs {
                    assert!(
                        matches!(r.mode, Mode::Wspr | Mode::Carrier | Mode::Unknown),
                        "{name} at {snr} dB: {r:?}"
                    );
                }
                continue;
            }
            for r in rs {
                assert_eq!(r.mode, want, "{name} at {snr} dB: {r:?}");
                assert!(r.confidence >= 50, "{name} at {snr} dB: {r:?}");
            }
        }
    }
}

#[test]
fn a_weak_signal_is_never_called_another_mode() {
    // Down where the rules cannot tell, the answer is "unknown" or "noise",
    // not a different mode.
    for snr in [-5.0, -10.0, -15.0, -20.0] {
        for (name, want, sig) in signals() {
            for r in windows(&sig, snr) {
                let ok = r.mode == want
                    || matches!(r.mode, Mode::Unknown | Mode::Noise)
                    || (want == Mode::Wspr && r.mode == Mode::Carrier);
                assert!(ok, "{name} at {snr} dB read as {r:?}");
            }
        }
    }
}

#[test]
fn it_reports_where_the_signal_is() {
    let near = |a: u16, b: f64, tol: f64| (a as f64 - b).abs() <= tol;
    let r = run(&at_snr(&cw(900.0, 25.0), 20.0, 1, 0));
    assert!(near(r.freq_hz, 900.0, 12.0), "{r:?}");
    let r = run(&at_snr(&rtty(2125.0, 170.0), 20.0, 1, 0));
    assert!(
        near(r.freq_hz, 2125.0, 12.0) && near(r.shift_hz, 170.0, 14.0),
        "{r:?}"
    );
    let r = run(&at_snr(&rtty(1500.0, 425.0), 20.0, 1, 0));
    assert!(
        near(r.freq_hz, 1500.0, 12.0) && near(r.shift_hz, 425.0, 14.0),
        "{r:?}"
    );
    let r = run(&at_snr(&afsk(), 20.0, 1, 0));
    assert!(
        near(r.freq_hz, 1200.0, 60.0) && near(r.shift_hz, 1000.0, 60.0),
        "{r:?}"
    );
    let r = run(&at_snr(&ft8(1500.0), 20.0, 1, 0));
    assert!(near(r.freq_hz, 1520.0, 40.0), "{r:?}");
    // And the same signals moved elsewhere in the passband.
    let r = run(&at_snr(&hell(1800.0), 20.0, 1, 0));
    assert!(
        r.mode == Mode::Hell && near(r.freq_hz, 1800.0, 15.0),
        "{r:?}"
    );
    let r = run(&at_snr(&rtty(1300.0, 200.0), 20.0, 1, 0));
    assert!(
        r.mode == Mode::Rtty && near(r.shift_hz, 200.0, 14.0),
        "{r:?}"
    );
}

#[test]
fn noise_alone_is_noise_at_any_level() {
    for sigma in [10.0f32, 100.0, 1000.0, 5000.0, 12000.0] {
        for seed in 0..8 {
            let r = run(&noise_only(seed, sigma));
            assert_eq!(r.mode, Mode::Noise, "sigma {sigma} seed {seed}: {r:?}");
        }
    }
    assert_eq!(run(&vec![0i16; WINDOW]).mode, Mode::Noise);
}

#[test]
fn voice_like_sound_is_not_taken_for_a_digital_mode() {
    // Harmonics of a 200 Hz voice (the spacing of 200 Hz shift RTTY) and of a
    // 170 Hz voice, all rising and falling together with the syllables, over
    // noise. Common level changes mean the harmonics do not alternate.
    for pitch in [170.0f64, 200.0, 120.0] {
        let mut rng = Rng(77);
        let sig: Vec<i16> = (0..WINDOW)
            .map(|n| {
                let t = n as f64 / FS;
                let syll = (0.5 + 0.5 * (2.0 * std::f64::consts::PI * 3.3 * t).sin()).powi(2);
                let mut v = 0.0;
                for h in 3..9 {
                    v += (2.0 * std::f64::consts::PI * pitch * h as f64 * t).sin() / h as f64;
                }
                (2500.0 * syll * v + 300.0 * rng.gauss() as f64) as i16
            })
            .collect();
        let r = run(&sig);
        assert!(
            !matches!(
                r.mode,
                Mode::Rtty
                    | Mode::Cw
                    | Mode::Ft8
                    | Mode::Afsk1200
                    | Mode::Hell
                    | Mode::Psk31
                    | Mode::Wspr
            ),
            "pitch {pitch}: {r:?}"
        );
    }
}

#[test]
fn the_answer_comes_once_every_six_seconds_and_not_before() {
    let sig = cw(800.0, 20.0);
    let mut d = Detector::new();
    let mut answers = 0;
    for (i, c) in sig
        .iter()
        .cycle()
        .take(WINDOW * 2 + 5000)
        .collect::<Vec<_>>()
        .chunks(1000)
        .enumerate()
    {
        let chunk: Vec<i16> = c.iter().map(|&&v| v).collect();
        if d.push(&chunk).is_some() {
            answers += 1;
            assert!(
                (i + 1) * 1000 >= WINDOW * answers,
                "answered early at chunk {i}"
            );
        }
    }
    assert_eq!(answers, 2);
    // reset() starts the six seconds over.
    let mut d = Detector::new();
    d.push(&sig[..WINDOW - 1]);
    d.reset();
    assert!(d.push(&sig[..WINDOW - 1]).is_none());
    assert!(d.push(&sig[..1]).is_some());
}

#[test]
fn a_plain_carrier_is_never_called_wspr_and_wspr_is_never_called_a_data_mode() {
    // At every offset into the signal and several levels.
    let c = carrier(1000.0);
    for snr in [30.0, 10.0, 0.0] {
        for k in 0..10 {
            let r = run(&at_snr(&c, snr, k, k as usize * 7919));
            assert_eq!(r.mode, Mode::Carrier, "{snr} dB offset {k}: {r:?}");
        }
    }
    let w = wspr(1500.0);
    let mut named = 0;
    for k in 0..12 {
        let r = run(&at_snr(&w, 10.0, k, k as usize * 71_993));
        assert!(
            matches!(r.mode, Mode::Wspr | Mode::Carrier | Mode::Unknown),
            "offset {k}: {r:?}"
        );
        named += (r.mode == Mode::Wspr) as usize;
    }
    assert!(named >= 4, "named WSPR in only {named} of 12 windows");
}

#[test]
fn psk31_is_found_with_and_without_data_and_not_confused_with_cw() {
    for idle in [true, false] {
        for f in [700.0, 1400.0, 2300.0] {
            let r = run(&at_snr(&psk31(f, idle), 15.0, 3, 5000));
            assert_eq!(r.mode, Mode::Psk31, "idle {idle} at {f}: {r:?}");
        }
    }
    // CW at the speed whose dot rate has a harmonic on 31.25 Hz is still CW.
    let r = run(&at_snr(&cw(900.0, 25.0), 15.0, 3, 5000));
    assert_eq!(r.mode, Mode::Cw, "{r:?}");
}

#[test]
fn mains_hum_below_the_passband_does_not_hide_the_signal() {
    // A real CW recording had a hum tone 8 dB under the keyed tone, near
    // 120 Hz; below an SSB passband it is not a second signal.
    let cwa = cw(600.0, 20.0);
    for hum in [100.0, 120.0, 180.0] {
        let h = tone_audio(std::iter::repeat_n(hum, cwa.len()), 3800.0);
        let mixed: Vec<i16> = cwa
            .iter()
            .zip(&h)
            .map(|(&a, &b)| a.saturating_add(b))
            .collect();
        let r = run(&mixed[..WINDOW]);
        assert_eq!(r.mode, Mode::Cw, "hum at {hum} Hz: {r:?}");
    }
}

#[test]
fn narrow_lines_among_other_stations_and_noise_are_not_called_hell_or_cw() {
    // A busy WSPR band: three stations within 150 Hz and noise. Their sum
    // looks keyed through an ordinary envelope; it is the narrow four-tone
    // line that says WSPR.
    // (Not 62.5 Hz apart: two equal lines that far apart are what an idling
    // PSK63 looks like, and would be called that.)
    let a = wspr(1440.0);
    let b = wspr(1510.0);
    let c = wspr(1590.0);
    let n = a.len().min(b.len()).min(c.len());
    let sum: Vec<i16> = (0..n)
        .map(|i| (a[i] as i32 / 2 + b[i] as i32 / 2 + c[i] as i32 / 3) as i16)
        .collect();
    let mut steady = 0;
    for seed in 0..6 {
        let r = run(&at_snr(&sum, 5.0, seed, 12_000 * seed as usize));
        assert!(
            matches!(
                r.mode,
                Mode::Wspr | Mode::Carrier | Mode::Unknown | Mode::Noise
            ),
            "never a keyed or data mode: {r:?}"
        );
        if matches!(r.mode, Mode::Wspr | Mode::Carrier) {
            steady += 1;
        }
    }
    assert!(
        steady >= 4,
        "{steady} of 6 windows named as a steady signal"
    );
}

#[test]
fn psk63_is_named_with_and_without_data_and_psk31_is_not_called_psk63() {
    for (name, sig, want) in [
        ("psk63 data", psk(1300.0, 62.5, false), Mode::Psk63),
        ("psk63 idle", psk(1700.0, 62.5, true), Mode::Psk63),
        ("psk31 data", psk(1300.0, 31.25, false), Mode::Psk31),
        ("psk31 idle", psk(1700.0, 31.25, true), Mode::Psk31),
    ] {
        for (snr, seed) in [(20.0, 1), (10.0, 2), (5.0, 3)] {
            let r = run(&at_snr(&sig, snr, seed, 0));
            assert_eq!(r.mode, want, "{name} at {snr} dB: {r:?}");
        }
    }
}

/// A Martin-M1-shaped picture: per line a 4.862 ms sync at 1200 Hz, a porch,
/// then three colour scans of 320 pixels of 0.4576 ms, each a tone in
/// 1500..2300 Hz (random pixels: the worst case for a spectrum rule).
fn sstv(seed: u64) -> Vec<i16> {
    let mut rng = Rng(seed);
    let mut ph = 0.0f64;
    let mut out = Vec::new();
    let mut emit = |f: f64, secs: f64, out: &mut Vec<i16>| {
        for _ in 0..(secs * FS) as usize {
            ph += 2.0 * std::f64::consts::PI * f / FS;
            out.push((6000.0 * ph.sin()) as i16);
        }
    };
    while out.len() < LEN {
        emit(1200.0, 0.004862, &mut out);
        emit(1500.0, 0.000572, &mut out);
        for _ in 0..3 * 320 {
            let f = 1500.0 + 800.0 * (0.5 + 0.5 * rng.gauss() as f64 / 2.0).clamp(0.0, 1.0);
            emit(f, 0.0004576, &mut out);
        }
    }
    out
}

#[test]
fn sstv_is_named_and_other_wide_or_tonal_signals_are_not() {
    for (snr, seed) in [(20.0, 1), (10.0, 2)] {
        let r = run(&at_snr(&sstv(seed), snr, seed, 0));
        assert_eq!(r.mode, Mode::Sstv, "sstv at {snr} dB: {r:?}");
    }
    // Weak: never another mode.
    for snr in [0.0, -5.0, -10.0, -20.0] {
        let r = run(&at_snr(&sstv(9), snr, 4, 0));
        assert!(
            matches!(r.mode, Mode::Sstv | Mode::Unknown | Mode::Noise),
            "sstv at {snr} dB: {r:?}"
        );
    }
    // The other modes are not SSTV (also covered by every_mode_...).
    for (name, _, sig) in signals() {
        assert_ne!(run(&at_snr(&sig, 20.0, 5, 0)).mode, Mode::Sstv, "{name}");
    }
}
