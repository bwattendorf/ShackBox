//! End-to-end receive tests on synthetic 12 kHz audio.
use ft8::rx::{Receiver, Spot, MAX_SPOTS};

const RATE: f32 = 12_000.0;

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

/// Add one transmission to `a`: tones at `f0 + 6.25 t`, phase continuous,
/// starting `start_s` into the slot. `amp` is the peak amplitude.
fn add(a: &mut [f32], text: &str, f0: f32, start_s: f32, amp: f32) {
    let p = ft8::message::pack(text).unwrap();
    let syms = ft8::symbols(&p);
    let mut phase = 0.0f32;
    let first = (start_s * RATE) as usize;
    for (k, &t) in syms.iter().enumerate() {
        let f = f0 + 6.25 * t as f32;
        let w = 2.0 * core::f32::consts::PI * f / RATE;
        for i in 0..1920 {
            let n = first + k * 1920 + i;
            if n < a.len() {
                a[n] += amp * libm::sinf(phase);
            }
            phase += w;
            if phase > 6.2831855 {
                phase -= 6.2831855;
            }
        }
    }
}

/// White noise of unit variance per sample scaled so that a tone of amplitude
/// `amp` has `snr_db` in 2500 Hz: noise power in 2500 Hz = sigma^2*2500/6000.
fn sigma_for(amp: f32, snr_db: f32) -> f32 {
    let sig = amp * amp / 2.0;
    let n2500 = sig / libm::powf(10.0, snr_db / 10.0);
    libm::sqrtf(n2500 * 6000.0 / 2500.0)
}

fn receive(a: Vec<f32>) -> Vec<Spot> {
    receive_passes(a, None)
}

/// `passes` of None is the full decode.
fn receive_passes(a: Vec<f32>, passes: Option<usize>) -> Vec<Spot> {
    std::thread::Builder::new()
        .stack_size(16 << 20)
        .spawn(move || {
            let mut rx = Box::new(Receiver::new());
            rx.start();
            let i: Vec<i16> = a
                .iter()
                .map(|&x| x.clamp(-32000.0, 32000.0) as i16)
                .collect();
            for c in i.chunks(960) {
                rx.push(c);
            }
            let mut out = [None; MAX_SPOTS];
            let n = match passes {
                Some(p) => rx.finish_passes(&mut out, p),
                None => rx.finish(&mut out),
            };
            out.iter().take(n).flatten().copied().collect()
        })
        .unwrap()
        .join()
        .unwrap()
}

fn slot(signals: &[(&str, f32, f32, f32)], snr_ref: f32, seed: u64) -> Vec<f32> {
    let mut a = vec![0.0f32; 15 * 12_000];
    let amp = 3000.0;
    for (t, f, s, db) in signals {
        // weaker signals are scaled down relative to the reference one
        add(
            &mut a,
            t,
            *f,
            *s,
            amp * libm::powf(10.0, (db - snr_ref) / 20.0),
        );
    }
    let sg = sigma_for(amp, snr_ref);
    let mut r = Rng(seed);
    for x in a.iter_mut() {
        *x += sg * r.gauss();
    }
    a
}

#[test]
fn a_clean_signal_decodes_with_its_frequency_and_timing() {
    let a = slot(&[("CQ W1BAW FN42", 1234.0, 0.5, 0.0)], 0.0, 1);
    let r = receive(a);
    let s = r
        .iter()
        .find(|s| s.text.as_str() == "CQ W1BAW FN42")
        .expect("decoded");
    assert!((s.freq_hz - 1234.0).abs() < 3.5, "freq {}", s.freq_hz);
    assert!(s.dt_s.abs() < 0.1, "dt {}", s.dt_s);
}

#[test]
fn timing_offsets_in_both_directions_are_found() {
    for (start, want_dt) in [(0.0f32, -0.5f32), (1.3, 0.8), (2.4, 1.9)] {
        let a = slot(&[("W1BAW K1ABC -10", 900.0, start, -5.0)], -5.0, 2);
        let r = receive(a);
        let s = r
            .iter()
            .find(|s| s.text.as_str() == "W1BAW K1ABC -10")
            .unwrap_or_else(|| panic!("start {start}"));
        assert!(
            (s.dt_s - want_dt).abs() < 0.1,
            "start {start} dt {}",
            s.dt_s
        );
    }
}

#[test]
fn weak_signals_decode_and_report_a_plausible_snr() {
    let a = slot(&[("CQ K1ABC FN42", 1500.0, 0.5, -16.0)], -16.0, 3);
    let r = receive(a);
    let s = r
        .iter()
        .find(|s| s.text.as_str() == "CQ K1ABC FN42")
        .expect("decoded at -16 dB");
    assert!((s.snr_db + 16.0).abs() < 3.5, "snr {}", s.snr_db);
}

#[test]
fn several_signals_at_once_all_decode() {
    let sigs = [
        ("CQ W1BAW FN42", 500.0, 0.5, -8.0),
        ("W1BAW K1ABC R-12", 1100.0, 0.7, -10.0),
        ("K9XYZ W1BAW 73", 1800.0, 0.4, -12.0),
        ("CQ DX JA1ZZZ PM95", 2400.0, 0.9, -9.0),
    ];
    let a = slot(&sigs, -8.0, 4);
    let r = receive(a);
    for (t, ..) in sigs {
        assert!(
            r.iter().any(|s| s.text.as_str() == t),
            "missing {t}: {:?}",
            r.iter().map(|s| s.text.as_str()).collect::<Vec<_>>()
        );
    }
}

/// Push `early_s` seconds of audio, take an early decode, then push the rest
/// and take the full decode. Returns (early texts, full texts).
fn receive_early_then_full(a: Vec<f32>, early_s: f32) -> (Vec<String>, Vec<String>) {
    std::thread::Builder::new()
        .stack_size(16 << 20)
        .spawn(move || {
            let mut rx = Box::new(Receiver::new());
            rx.start();
            let i: Vec<i16> = a
                .iter()
                .map(|&x| x.clamp(-32000.0, 32000.0) as i16)
                .collect();
            let split = (early_s * RATE) as usize;
            for c in i[..split].chunks(960) {
                rx.push(c);
            }
            let mut out = [None; MAX_SPOTS];
            let n = rx.finish_early(&mut out);
            let early: Vec<String> = out
                .iter()
                .take(n)
                .flatten()
                .map(|s| s.text.as_str().to_string())
                .collect();
            for c in i[split..].chunks(960) {
                rx.push(c);
            }
            let n = rx.finish(&mut out);
            let full: Vec<String> = out
                .iter()
                .take(n)
                .flatten()
                .map(|s| s.text.as_str().to_string())
                .collect();
            (early, full)
        })
        .unwrap()
        .join()
        .unwrap()
}

#[test]
fn an_early_pass_part_way_through_the_slot_decodes_and_does_not_weaken_the_full_decode() {
    // On-time signals at a range of strengths.
    let sigs = [
        ("CQ W1BAW FN42", 500.0, 0.5, -3.0),
        ("W1BAW K1ABC R-12", 1100.0, 0.5, -7.0),
        ("K9XYZ W1BAW 73", 1800.0, 0.5, -11.0),
        ("CQ DX JA1ZZZ PM95", 2400.0, 0.5, -14.0),
    ];
    let a = slot(&sigs, -3.0, 9);
    let (early, with_early) = receive_early_then_full(a.clone(), 11.8);
    // The early look (11.8 s in, ~8 symbols short) gets at least the
    // strongest signal, well before the slot ends.
    assert!(
        early.contains(&"CQ W1BAW FN42".to_string()),
        "early got {early:?}"
    );
    // The full decode after an early call finds everything, as it would with
    // no early call: the early pass must not take anything out of the audio.
    let full_only: Vec<String> = receive(a)
        .iter()
        .map(|s| s.text.as_str().to_string())
        .collect();
    let mut a1 = with_early.clone();
    let mut a2 = full_only.clone();
    a1.sort();
    a2.sort();
    assert_eq!(
        a1, a2,
        "full decode changed by the early pass: with {with_early:?} vs without {full_only:?}"
    );
    for (t, ..) in sigs {
        assert!(
            with_early.contains(&t.to_string()),
            "full decode missing {t}: {with_early:?}"
        );
    }
}

/// How many on-time signals the early look (11.8 s) gets against the full
/// decode (15 s), by SNR. `cargo test --release -p ft8 --test rx -- --ignored
/// --nocapture early_decode_rate`
#[test]
#[ignore]
fn early_decode_rate() {
    for snr in [-3.0f32, -6.0, -9.0, -12.0, -15.0, -18.0] {
        let (mut early_hits, mut full_hits) = (0, 0);
        for seed in 0..10u64 {
            let text = "CQ W1BAW FN42";
            let a = slot(
                &[(text, 700.0 + seed as f32 * 90.0, 0.5, snr)],
                snr,
                500 + seed,
            );
            let (early, full) = receive_early_then_full(a, 11.8);
            early_hits += early.iter().any(|t| t == text) as i32;
            full_hits += full.iter().any(|t| t == text) as i32;
        }
        println!("{snr:>5} dB: early {early_hits}/10, full {full_hits}/10");
    }
}

#[test]
fn noise_alone_decodes_nothing() {
    for seed in 10..16 {
        let mut a = vec![0.0f32; 15 * 12_000];
        let mut r = Rng(seed);
        for x in a.iter_mut() {
            *x = 800.0 * r.gauss();
        }
        assert!(receive(a).is_empty(), "seed {seed}");
    }
}

#[test]
fn a_weak_signal_beside_a_stronger_one_decodes_once_the_strong_one_is_taken_out() {
    // 15 dB apart, 25 Hz (four tones) from each other and overlapping in
    // time: the strong signal's tones fall in the weak one's bins and drown
    // them until the strong one has been decoded and blanked out.
    for seed in 0..4 {
        let mut a = vec![0.0f32; 15 * 12_000];
        add(&mut a, "CQ W1BAW FN42", 1000.0, 0.5, 6000.0);
        add(
            &mut a,
            "K1ABC N2XYZ -11",
            1025.0,
            0.7,
            6000.0 * libm::powf(10.0, -15.0 / 20.0),
        );
        let mut r = Rng(77 + seed);
        for x in a.iter_mut() {
            *x += 40.0 * r.gauss();
        }
        let r = receive(a);
        let texts: Vec<&str> = r.iter().map(|s| s.text.as_str()).collect();
        assert!(texts.contains(&"CQ W1BAW FN42"), "{texts:?}");
        assert!(texts.contains(&"K1ABC N2XYZ -11"), "{texts:?}");
    }
}

#[test]
fn the_quick_look_finds_what_a_clean_slot_holds_and_the_full_decode_finds_more() {
    // Four separate signals: one round gets all of them.
    let sigs = [
        ("CQ W1BAW FN42", 500.0, 0.5, -8.0),
        ("W1BAW K1ABC R-12", 1100.0, 0.7, -10.0),
        ("K9XYZ W1BAW 73", 1800.0, 0.4, -12.0),
        ("CQ DX JA1ZZZ PM95", 2400.0, 0.9, -9.0),
    ];
    let quick = receive_passes(slot(&sigs, -8.0, 4), Some(1));
    for (t, ..) in sigs {
        assert!(
            quick.iter().any(|s| s.text.as_str() == t),
            "quick look missed {t}"
        );
    }
    // A weak signal under a strong one's tones: only after the strong one is
    // taken out does it come, so the full decode finds one more.
    let mut a = vec![0.0f32; 15 * 12_000];
    add(&mut a, "CQ W1BAW FN42", 1000.0, 0.5, 6000.0);
    add(
        &mut a,
        "K1ABC N2XYZ -11",
        1025.0,
        0.7,
        6000.0 * libm::powf(10.0, -15.0 / 20.0),
    );
    let mut r = Rng(77);
    for x in a.iter_mut() {
        *x += 40.0 * r.gauss();
    }
    let (quick, full) = (receive_passes(a.clone(), Some(1)), receive(a));
    assert!(
        full.len() > quick.len(),
        "quick {} full {}",
        quick.len(),
        full.len()
    );
    // Everything the quick look found, the full decode finds too.
    for q in &quick {
        assert!(full.iter().any(|f| f.text == q.text));
    }
}

/// A busy slot: strong signals, each with a weak one 25 Hz above it that
/// only a later round finds.
fn busy() -> Vec<f32> {
    let mut a = vec![0.0f32; 15 * 12_000];
    for (i, c) in ["K1ABC", "W9XYZ", "N1CAL", "K2DEF", "W3GHI", "N4JKL"]
        .iter()
        .enumerate()
    {
        let f = 500.0 + 300.0 * i as f32;
        let db = |d: f32| 3000.0 * libm::powf(10.0, d / 20.0);
        add(&mut a, &format!("CQ {c} FN42"), f, 0.5, db(0.0));
        add(&mut a, &format!("K8AAA {c} -11"), f + 25.0, 0.7, db(-15.0));
    }
    let mut r = Rng(77);
    for x in a.iter_mut() {
        *x += 20.0 * r.gauss();
    }
    a
}

/// `finish_while` stopping at call number `stop`: the spots, and the rounds
/// done at each call.
fn receive_while(a: Vec<f32>, stop: usize) -> (Vec<String>, Vec<usize>, Vec<String>) {
    std::thread::Builder::new()
        .stack_size(16 << 20)
        .spawn(move || {
            let mut rx = Box::new(Receiver::new());
            rx.start();
            let x: Vec<i16> = a
                .iter()
                .map(|v| v.clamp(-32768.0, 32767.0) as i16)
                .collect();
            rx.push(&x);
            let mut out = [None; MAX_SPOTS];
            let (mut rounds, mut shown) = (vec![], vec![]);
            let n = rx.finish_while(&mut out, 3, &mut |s, pass| {
                assert!(s.iter().all(|x| x.is_some()) && s.len() >= shown.len());
                for x in &s[shown.len()..] {
                    shown.push(x.as_ref().unwrap().text.as_str().to_string());
                }
                rounds.push(pass);
                rounds.len() < stop
            });
            let t = out[..n]
                .iter()
                .flatten()
                .map(|s| s.text.as_str().to_string())
                .collect();
            (t, rounds, shown)
        })
        .unwrap()
        .join()
        .unwrap()
}

#[test]
fn a_decode_stopped_keeps_what_it_found_and_always_ends_its_first_round() {
    let t =
        |v: Vec<Spot>| -> Vec<String> { v.iter().map(|s| s.text.as_str().to_string()).collect() };
    let one = t(receive_passes(busy(), Some(1)));
    let all = t(receive(busy()));
    assert!(one.len() >= 6 && all.len() > one.len(), "{one:?} {all:?}");
    // Never stopped: the full decode, each spot shown once and in order.
    let (got, rounds, shown) = receive_while(busy(), usize::MAX);
    assert_eq!(got, all);
    assert_eq!(shown, all);
    assert!(rounds.windows(2).all(|w| w[0] <= w[1]));
    // Stopped from the first call: the first round, whole.
    let (got, _, shown) = receive_while(busy(), 1);
    assert_eq!(got, one);
    assert_eq!(shown, one);
    // Stopped anywhere: what it had, and no more than one call later.
    for stop in [
        one.len() + 1,
        rounds.len() / 4,
        rounds.len() / 2,
        rounds.len() - 1,
    ] {
        let (got, r, _) = receive_while(busy(), stop);
        assert!(
            got.len() >= one.len() && all.starts_with(&got),
            "{stop}: {got:?}"
        );
        assert_eq!(r.len(), stop.max(one.len() + 1));
    }
}
