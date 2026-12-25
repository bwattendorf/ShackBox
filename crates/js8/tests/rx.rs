//! The receiver on synthetic slots: every submode, several signals,
//! timing and frequency, noise alone, the buffers, and an SNR sweep.

#[path = "common/sim.rs"]
mod sim;

use js8::rx::{Bufs, Config, Layout, Rx};
use js8::Submode;
use sim::{decode, frame, slot, Rng, Sig};

/// Three signals at different frequencies and starts, -10 dB: all decode,
/// with the right frequency and start.
#[test]
fn every_submode_decodes_three_signals() {
    for sub in Submode::ALL {
        let tone = 12_000.0 / sub.symbol_samples() as f32;
        let sigs = [
            Sig {
                frame: frame(0),
                hz: 600.0 + 0.3 * tone,
                dt: 0.0,
                snr: -10.0,
            },
            Sig {
                frame: frame(1),
                hz: 1400.0,
                dt: 0.4,
                snr: -8.0,
            },
            Sig {
                frame: frame(2),
                hz: 2200.0 - 0.2 * tone,
                dt: -0.1,
                snr: -6.0,
            },
        ];
        let mut rng = Rng::new(7 + sub as u64);
        let audio = slot(sub, &sigs, true, &mut rng);
        let got = decode(sub, &Config::FULL, &audio, 3);
        for s in &sigs {
            let d = got.iter().find(|d| d.frame == s.frame);
            let d = d.unwrap_or_else(|| {
                panic!(
                    "{}: {:?} at {} Hz not decoded: {got:?}",
                    sub.name(),
                    s.frame.text(),
                    s.hz
                )
            });
            assert!(
                (d.freq_hz - s.hz).abs() <= 0.5 * tone + 0.01,
                "{}: {} Hz for {}",
                sub.name(),
                d.freq_hz,
                s.hz
            );
            let sym_s = sub.symbol_samples() as f32 / 12_000.0;
            assert!(
                (d.dt_s - s.dt).abs() <= 0.25 * sym_s + 0.01,
                "{}: dt {} for {}",
                sub.name(),
                d.dt_s,
                s.dt
            );
        }
        assert_eq!(got.len(), sigs.len(), "{}: {got:?}", sub.name());
    }
}

#[test]
fn noise_alone_decodes_nothing() {
    for sub in Submode::ALL {
        for seed in 0..3 {
            let mut rng = Rng::new(1000 + seed);
            let audio = slot(sub, &[], true, &mut rng);
            let got = decode(sub, &Config::FULL, &audio, 3);
            assert!(got.is_empty(), "{} seed {seed}: {got:?}", sub.name());
        }
    }
}

#[test]
fn silence_decodes_nothing() {
    let audio = vec![0i16; Submode::Normal.slot_samples()];
    assert!(decode(Submode::Normal, &Config::FULL, &audio, 3).is_empty());
}

/// A signal 30 dB under a strong one next to it comes out once the strong
/// one is subtracted (audio kept), and not without the audio.
#[test]
fn subtraction_digs_out_a_weak_neighbour() {
    let sub = Submode::Normal;
    let sigs = [
        Sig {
            frame: frame(0),
            hz: 1000.0,
            dt: 0.0,
            snr: 10.0,
        },
        Sig {
            frame: frame(3),
            hz: 1000.0 + 5.0 * 6.25,
            dt: 0.08,
            snr: -14.0,
        },
    ];
    let mut rng = Rng::new(3);
    let audio = slot(sub, &sigs, true, &mut rng);
    let kept = decode(sub, &Config::FULL, &audio, 3);
    assert!(kept.iter().any(|d| d.frame == sigs[1].frame), "{kept:?}");
    let one_pass = Config {
        keep_audio: false,
        ..Config::FULL
    };
    let single = decode(sub, &one_pass, &audio, 3);
    assert!(single.iter().any(|d| d.frame == sigs[0].frame));
    assert!(kept.len() >= single.len());
}

#[test]
fn a_narrow_band_hears_only_inside_it() {
    let sub = Submode::Fast;
    let sigs = [
        Sig {
            frame: frame(0),
            hz: 800.0,
            dt: 0.0,
            snr: -5.0,
        },
        Sig {
            frame: frame(1),
            hz: 2000.0,
            dt: 0.0,
            snr: -5.0,
        },
    ];
    let mut rng = Rng::new(11);
    let audio = slot(sub, &sigs, true, &mut rng);
    let cfg = Config {
        f_lo_hz: 1500,
        f_hi_hz: 2500,
        keep_audio: false,
    };
    let got = decode(sub, &cfg, &audio, 1);
    assert_eq!(got.len(), 1, "{got:?}");
    assert_eq!(got[0].frame, sigs[1].frame);
    let small = Layout::new(sub, &cfg).unwrap();
    let full = Layout::new(sub, &Config::FULL).unwrap();
    assert!(small.bytes() * 3 < full.bytes());
}

#[test]
fn short_buffers_are_refused_and_hear_nothing() {
    let sub = Submode::Normal;
    let lay = Layout::new(sub, &Config::FULL).unwrap();
    let mut a = vec![0i16; lay.audio - 1];
    let mut w = vec![0u8; lay.wf];
    let mut f = vec![0.0f32; lay.fft];
    let mut b = Bufs {
        audio: &mut a,
        wf: &mut w,
        fft: &mut f,
    };
    let mut rx = Rx::new(sub, &Config::FULL).unwrap();
    assert!(!rx.start(&mut b));
    let mut rng = Rng::new(1);
    let audio = slot(
        sub,
        &[Sig {
            frame: frame(0),
            hz: 1000.0,
            dt: 0.0,
            snr: 0.0,
        }],
        true,
        &mut rng,
    );
    rx.push(&mut b, &audio);
    assert_eq!(rx.ms(), 0);
    let mut out = [js8::rx::Decode {
        frame: Default::default(),
        freq_hz: 0.0,
        dt_s: 0.0,
        snr_db: 0.0,
    }; 4];
    assert_eq!(rx.finish(&mut b, &mut out, 1), 0);
}

/// The memory each submode lends the receiver over 100..3100 Hz, with and
/// without the slot's audio (printed with --nocapture; docs/JS8.md).
#[test]
fn memory_per_submode() {
    let state = std::mem::size_of::<Rx>();
    for sub in Submode::ALL {
        let kept = Layout::new(sub, &Config::FULL).unwrap();
        let ring = Layout::new(
            sub,
            &Config {
                keep_audio: false,
                ..Config::FULL
            },
        )
        .unwrap();
        println!(
            "{:<7} audio kept {:>8} B (audio {} + spectrogram {} + transform {}), not kept {:>8} B; state {state} B",
            sub.name(),
            kept.bytes(),
            2 * kept.audio,
            kept.wf,
            4 * kept.fft,
            ring.bytes()
        );
        assert_eq!(kept.bytes(), 2 * kept.audio + kept.wf + 4 * kept.fft);
        assert!(ring.bytes() < kept.bytes());
        assert_eq!(ring.audio, sub.symbol_samples());
        assert!(kept.audio >= sub.slot_samples());
        assert!(kept.bytes() < 1_700_000, "{}", sub.name());
    }
    assert!(state < 512);
}

#[test]
fn bands_outside_the_audio_are_refused() {
    let bad = [(3000, 1000), (100, 7000), (1000, 1010)];
    for (lo, hi) in bad {
        let cfg = Config {
            f_lo_hz: lo,
            f_hi_hz: hi,
            keep_audio: true,
        };
        assert!(Rx::new(Submode::Normal, &cfg).is_none(), "{lo}..{hi}");
    }
}

/// Decodes out of `trials` at an SNR, with the slot's audio kept (three
/// passes) or not (one).
fn rate(sub: Submode, snr: f32, trials: u64, seed: u64, keep: bool) -> u64 {
    let tone = 12_000.0 / sub.symbol_samples() as f32;
    let mut ok = 0;
    for t in 0..trials {
        let mut rng = Rng::new(seed + 977 * t);
        let s = Sig {
            frame: frame(t as usize),
            hz: 900.0 + (rng.uniform() as f32) * 1200.0 + 0.37 * tone,
            dt: (rng.uniform() as f32 - 0.5) * 0.8,
            snr,
        };
        let audio = slot(sub, &[s], true, &mut rng);
        let cfg = Config {
            keep_audio: keep,
            ..Config::FULL
        };
        let got = decode(sub, &cfg, &audio, if keep { 3 } else { 1 });
        ok += got.iter().any(|d| d.frame == s.frame) as u64;
        assert!(
            got.iter().all(|d| d.frame == s.frame),
            "{}: false decode {got:?}",
            sub.name()
        );
    }
    ok
}

/// Every submode decodes all of a few frames 2 dB above the weakest level
/// where the sweep below decoded 20 of 20 (dB in 2500 Hz; shorter symbols
/// need more), with the audio kept and without.
#[test]
fn every_submode_decodes_near_its_threshold() {
    let at = [
        (Submode::Normal, -16.0, -14.0),
        (Submode::Fast, -14.0, -12.0),
        (Submode::Turbo, -12.0, -10.0),
        (Submode::Slow, -20.0, -16.0),
        (Submode::Ultra, -10.0, -8.0),
    ];
    for (sub, kept, ring) in at {
        assert_eq!(rate(sub, kept, 4, 50, true), 4, "{} kept", sub.name());
        assert_eq!(rate(sub, ring, 4, 50, false), 4, "{} ring", sub.name());
    }
}

#[test]
#[ignore = "several minutes: run with --release -- --ignored --nocapture for the table"]
fn snr_sweep() {
    let trials = 20;
    println!(
        "submode       {}",
        (-26..=-10)
            .step_by(2)
            .map(|s| format!("{s:>4}"))
            .collect::<String>()
    );
    for sub in Submode::ALL {
        for keep in [true, false] {
            let mut row = format!("{:<7}{}", sub.name(), if keep { "kept " } else { "ring " });
            for snr in (-26..=-10).step_by(2) {
                row += &format!("{:>4}", rate(sub, snr as f32, trials, 9000, keep));
            }
            println!("{row}   (of {trials})");
        }
    }
}

/// The same slots through JS8Core (its decoder as a black box: our
/// `tools/js8ref` driver built against JS8Core, path in `JS8REF`) and
/// through ours, Normal, Fast and Slow (JS8Core has no Turbo or Ultra).
#[test]
#[ignore = "needs tools/js8ref built against JS8Core (JS8REF); several minutes"]
fn against_js8core() {
    let exe = std::env::var("JS8REF").expect("JS8REF: the js8ref binary");
    let dir = std::env::temp_dir().join(format!("js8cmp{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let trials = 20;
    println!("submode  SNR  ours(1 pass) ours(3 passes) js8core   (of {trials})");
    for (sub, letter) in [
        (Submode::Normal, "A"),
        (Submode::Fast, "B"),
        (Submode::Slow, "E"),
    ] {
        let tone = 12_000.0 / sub.symbol_samples() as f32;
        for snr in (-26..=-14).step_by(2) {
            let (mut one, mut three, mut js) = (0, 0, 0);
            for t in 0..trials {
                let mut rng = Rng::new(5000 + 977 * t);
                let s = Sig {
                    frame: frame(t as usize),
                    hz: 900.0 + (rng.uniform() as f32) * 1200.0 + 0.37 * tone,
                    dt: (rng.uniform() as f32 - 0.5) * 0.8,
                    snr: snr as f32,
                };
                let audio = slot(sub, &[s], true, &mut rng);
                let one_pass = Config {
                    keep_audio: false,
                    ..Config::FULL
                };
                one += decode(sub, &one_pass, &audio, 1)
                    .iter()
                    .any(|d| d.frame == s.frame) as u32;
                three += decode(sub, &Config::FULL, &audio, 3)
                    .iter()
                    .any(|d| d.frame == s.frame) as u32;
                let path = dir.join("slot.raw");
                let bytes: Vec<u8> = audio.iter().flat_map(|v| v.to_le_bytes()).collect();
                std::fs::write(&path, bytes).unwrap();
                let out = std::process::Command::new(&exe)
                    .args(["decode", letter, "100", "3100", path.to_str().unwrap()])
                    .output()
                    .unwrap();
                let text = String::from_utf8_lossy(&out.stdout).to_string();
                let want = String::from_utf8(s.frame.text().to_vec()).unwrap();
                js += text
                    .lines()
                    .any(|l| l.split(' ').next() == Some(want.as_str()))
                    as u32;
            }
            println!("{:<8} {snr:>4} {one:>8} {three:>12} {js:>12}", sub.name());
        }
    }
    std::fs::remove_dir_all(&dir).ok();
}

/// Time to decode a slot of noise alone (every candidate fails, so every
/// stage runs) on this computer, audio kept, three passes; printed.
#[test]
#[ignore = "a timing, not a check: run with --release -- --ignored --nocapture"]
fn time_per_slot() {
    for sub in Submode::ALL {
        let mut rng = Rng::new(77);
        let audio = slot(sub, &[], true, &mut rng);
        let t = std::time::Instant::now();
        let got = decode(sub, &Config::FULL, &audio, 3);
        println!(
            "{:<7} {:>6} ms (push and finish, 100..3100 Hz)",
            sub.name(),
            t.elapsed().as_millis()
        );
        assert!(got.is_empty());
    }
}
