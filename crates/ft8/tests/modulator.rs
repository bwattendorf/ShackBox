//! The modulator's frequency samples carry the symbols, shaped, at the right pace.
use ft8::modulator::{seconds_to_slot, Modulator, SAMPLES_PER_SYMBOL, TOTAL_SAMPLES};
use ft8::rx::{Receiver, MAX_SPOTS};

fn run(m: &mut Modulator) -> Vec<i16> {
    std::iter::from_fn(|| m.next_sample()).collect()
}

fn symbols_of(text: &str) -> [u8; 79] {
    ft8::symbols(&ft8::message::pack(text).unwrap())
}

#[test]
fn length_and_pace() {
    let mut m = Modulator::new();
    assert!(!m.busy());
    m.start(&symbols_of("CQ W1BAW FN42"));
    assert_eq!(run(&mut m).len() as u32, TOTAL_SAMPLES);
    assert_eq!(
        TOTAL_SAMPLES % 3,
        0,
        "must end on a whole call of 3 samples"
    );
    assert!(!m.busy() && m.next_sample().is_none());
    assert_eq!(m.symbols_sent(), 79);
}

#[test]
fn the_middle_of_each_symbol_is_its_tone_and_steps_are_6_25_hz() {
    let syms = symbols_of("W1BAW K1ABC -10");
    let mut m = Modulator::new();
    m.start(&syms);
    let f = run(&mut m);
    for (i, &s) in syms.iter().enumerate() {
        let mid = f[i * SAMPLES_PER_SYMBOL as usize + SAMPLES_PER_SYMBOL as usize / 2] as f64;
        // Q15 of 4000 Hz: 32768 units is 4000 Hz.
        let hz = mid * 4000.0 / 32768.0;
        assert!(
            (hz - 6.25 * s as f64).abs() < 0.05,
            "symbol {i}: {hz} Hz for tone {s}"
        );
    }
}

#[test]
fn a_run_of_equal_symbols_is_perfectly_steady() {
    let mut m = Modulator::new();
    m.start(&[5u8; 79]);
    let f = run(&mut m);
    let (lo, hi) = (f.iter().min().unwrap(), f.iter().max().unwrap());
    assert!(hi - lo <= 1, "{lo}..{hi}");
}

#[test]
fn transitions_are_smooth_not_steps() {
    // Tone 0 then tone 7: the largest sample-to-sample jump is a small
    // fraction of the whole 43.75 Hz step (358 units).
    let mut s = [0u8; 79];
    for (i, v) in s.iter_mut().enumerate() {
        *v = if i % 2 == 0 { 0 } else { 7 };
    }
    let mut m = Modulator::new();
    m.start(&s);
    let f = run(&mut m);
    let worst = f.windows(2).map(|w| (w[1] - w[0]).abs()).max().unwrap();
    assert!(worst < 358 / 20, "largest jump {worst}");
    // And the frequency does pass through the middle between the tones.
    assert!(f.iter().any(|&v| (v as i32 - 179).abs() < 10));
}

#[test]
fn offset_shifts_every_sample_and_abort_stops() {
    let syms = symbols_of("CQ K1ABC FN42");
    let (mut a, mut b) = (Modulator::new(), Modulator::new());
    b.set_offset_hz(1000);
    a.start(&syms);
    b.start(&syms);
    let (fa, fb) = (run(&mut a), run(&mut b));
    assert!(fa.iter().zip(&fb).all(|(x, y)| y - x == 8192));
    b.start(&syms);
    b.next_sample();
    b.abort();
    assert!(!b.busy() && b.next_sample().is_none());
}

#[test]
fn slots_start_every_fifteen_seconds() {
    for now in [0u32, 1, 14, 15, 16, 29, 30, 44, 45, 59, 60, 1_797_299_297] {
        let w = seconds_to_slot(now);
        assert!(w < 15);
        assert_eq!((now + w) % 15, 0);
    }
}

/// FM-modulate the frequency samples as the radio would, to 12 kHz audio.
fn synthesise(f: &[i16], carrier_hz: f64, delay_s: f64) -> Vec<i16> {
    let mut audio = vec![0i16; 15 * 12_000];
    let mut phase = 0.0f64;
    let skip = (delay_s * 24_000.0) as usize;
    for (n, &q) in f.iter().enumerate() {
        let hz = carrier_hz + q as f64 * 4000.0 / 32768.0;
        phase += 2.0 * std::f64::consts::PI * hz / 24_000.0;
        let at = (n + skip) / 2;
        if (n + skip).is_multiple_of(2) && at < audio.len() {
            audio[at] = (3000.0 * phase.sin()) as i16;
        }
    }
    audio
}

#[test]
fn what_the_modulator_sends_the_receiver_decodes() {
    let text = "CQ W1BAW FN42";
    let mut m = Modulator::new();
    m.set_offset_hz(1500);
    m.start(&symbols_of(text));
    let audio = synthesise(&run(&mut m), 0.0, 0.5);
    std::thread::Builder::new()
        .stack_size(16 << 20)
        .spawn(move || {
            let mut rx = Box::new(Receiver::new());
            rx.start();
            for c in audio.chunks(960) {
                rx.push(c);
            }
            let mut out = [None; MAX_SPOTS];
            let n = rx.finish(&mut out);
            assert_eq!(n, 1);
            let s = out[0].unwrap();
            assert_eq!(s.text.as_str(), text);
            assert!((s.freq_hz - 1500.0).abs() < 2.0, "{}", s.freq_hz);
            assert!(s.dt_s.abs() < 0.05, "{}", s.dt_s);
        })
        .unwrap()
        .join()
        .unwrap();
}

#[test]
fn the_shaping_keeps_energy_out_of_the_neighbouring_channels() {
    // Power more than 25 Hz outside the eight tones, against the same
    // symbols sent as plain steps. Both are synthesised the same way.
    let syms = symbols_of("CQ W1BAW FN42");
    let mut m = Modulator::new();
    m.start(&syms);
    let shaped = run(&mut m);
    let stepped: Vec<i16> = (0..TOTAL_SAMPLES as usize)
        .map(|n| ((syms[n / SAMPLES_PER_SYMBOL as usize] as i32 * 256 + 2) / 5) as i16)
        .collect();
    let leak = |f: &[i16]| {
        let a = synthesise(f, 1000.0, 0.0);
        let mut p = 0.0f64;
        // Direct DFT at a few offsets outside the band.
        for off in [-60.0f64, -40.0, 90.0, 110.0] {
            let w = 2.0 * std::f64::consts::PI * (1000.0 + off) / 12_000.0;
            let (mut re, mut im) = (0.0, 0.0);
            let len = 12_000 * 13;
            for (n, &x) in a.iter().enumerate().take(len) {
                // Hann window, so the bins measure the signal, not the window.
                let h = 0.5 - 0.5 * (2.0 * std::f64::consts::PI * n as f64 / len as f64).cos();
                re += h * x as f64 * (w * n as f64).cos();
                im += h * x as f64 * (w * n as f64).sin();
            }
            p += re * re + im * im;
        }
        p
    };
    let (a, b) = (leak(&shaped), leak(&stepped));
    assert!(a * 10.0 < b, "shaped {a:e} vs stepped {b:e}");
}
