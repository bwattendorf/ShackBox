//! FT4's frequency-path transmitter: its samples carry the symbols, shaped,
//! at FT4's pace, and what it sends our FT4 receiver decodes. Both ends are
//! ours (from the QEX 2020 paper): this shows they agree, not that another
//! FT4 program would read it.
use ft8::ft4::{
    self, ms_to_cycle, tone_q15, Modulator, Receiver, SYMBOLS, TONE_HZ, TX_SAMPLES_PER_SYMBOL,
    TX_TOTAL_SAMPLES,
};
use ft8::rx::MAX_SPOTS;

fn run(m: &mut Modulator) -> Vec<i16> {
    std::iter::from_fn(|| m.next_sample()).collect()
}

fn symbols_of(text: &str) -> [u8; SYMBOLS] {
    ft4::symbols(&ft8::message::pack(text).unwrap())
}

const UNITS_PER_HZ: f64 = 32768.0 / 4000.0;

#[test]
fn length_and_pace() {
    let mut m = Modulator::new();
    assert!(!m.busy());
    m.start(&symbols_of("CQ N0XYZ FN42"));
    let f = run(&mut m);
    assert_eq!(f.len() as u32, TX_TOTAL_SAMPLES);
    // 105 symbols of 48 ms: 5.04 s at 24 kHz.
    assert_eq!(
        f.len(),
        (SYMBOLS as f64 * 0.048 * 24_000.0).round() as usize
    );
    assert_eq!(
        TX_TOTAL_SAMPLES % 3,
        0,
        "must end on a whole call of 3 samples"
    );
    assert!(!m.busy() && m.next_sample().is_none());
    assert_eq!(m.symbols_sent(), SYMBOLS);
}

#[test]
fn the_tones_are_the_papers_spacing_to_a_twentieth_of_a_hertz() {
    for k in 0..4u32 {
        let hz = tone_q15(k) as f64 / UNITS_PER_HZ;
        assert!(
            (hz - k as f64 * TONE_HZ as f64).abs() < 0.05,
            "tone {k}: {hz} Hz"
        );
    }
}

#[test]
fn the_middle_of_each_symbol_is_its_tone() {
    let syms = symbols_of("N0XYZ K1ABC -10");
    let mut m = Modulator::new();
    m.start(&syms);
    let f = run(&mut m);
    let half = TX_SAMPLES_PER_SYMBOL as usize / 2;
    for (i, &s) in syms.iter().enumerate() {
        let mid = f[i * TX_SAMPLES_PER_SYMBOL as usize + half] as f64 / UNITS_PER_HZ;
        let want = TONE_HZ as f64 * s as f64;
        // BT = 1 lets a little of each neighbour into the middle of a
        // symbol: at most a few hertz of a 20.8 Hz step.
        assert!(
            (mid - want).abs() < 0.2 * TONE_HZ as f64,
            "symbol {i}: {mid} Hz for tone {s}"
        );
    }
}

#[test]
fn a_run_of_equal_symbols_is_steady_and_transitions_are_smooth() {
    let mut m = Modulator::new();
    m.start(&[2u8; SYMBOLS]);
    let f = run(&mut m);
    let (lo, hi) = (f.iter().min().unwrap(), f.iter().max().unwrap());
    assert!(hi - lo <= 1, "{lo}..{hi}");

    // Alternating tones 0 and 3: no sample-to-sample jump comes near the
    // whole 62.5 Hz step (512 units), and the frequency passes between.
    let mut s = [0u8; SYMBOLS];
    for (i, v) in s.iter_mut().enumerate() {
        *v = if i % 2 == 0 { 0 } else { 3 };
    }
    m.start(&s);
    let f = run(&mut m);
    let worst = f.windows(2).map(|w| (w[1] - w[0]).abs()).max().unwrap();
    assert!(worst < 512 / 20, "largest jump {worst}");
    assert!(f.iter().any(|&v| (v as i32 - 256).abs() < 10));
}

#[test]
fn offset_shifts_every_sample_and_abort_stops() {
    let syms = symbols_of("CQ N0XYZ FN42");
    let (mut a, mut b) = (Modulator::new(), Modulator::new());
    b.set_offset_hz(1000);
    a.start(&syms);
    b.start(&syms);
    let (fa, fb) = (run(&mut a), run(&mut b));
    assert!(fa.iter().zip(&fb).all(|(x, y)| y - x == 8192));
    // Never past 3 kHz at the top tone.
    b.set_offset_hz(5000);
    b.start(&[3u8; SYMBOLS]);
    assert!(run(&mut b)
        .iter()
        .all(|&v| (v as f64) / UNITS_PER_HZ <= 3000.0));
    b.start(&syms);
    b.next_sample();
    b.abort();
    assert!(!b.busy() && b.next_sample().is_none());
}

#[test]
fn cycles_start_every_seven_and_a_half_seconds() {
    for ms in [
        0u32, 1, 7_499, 7_500, 7_501, 14_999, 15_000, 59_999, 86_399_999,
    ] {
        let w = ms_to_cycle(ms);
        assert!(w < 7_500);
        assert_eq!((ms + w) % 7_500, 0, "{ms}");
    }
    // A minute and a day are whole cycles, so either count works.
    assert_eq!(60_000 % 7_500, 0);
    assert_eq!(86_400_000 % 7_500, 0);
}

/// FM-modulate the frequency samples as the radio would (carrier at the
/// dial), to 12 kHz audio for a 7.5 s cycle, starting `delay_s` into it.
fn synthesise(f: &[i16], delay_s: f64) -> Vec<i16> {
    let mut audio = vec![0i16; 90_000];
    let mut phase = 0.0f64;
    let skip = (delay_s * 24_000.0) as usize;
    for (n, &q) in f.iter().enumerate() {
        let hz = q as f64 / UNITS_PER_HZ;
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
    for (text, offset) in [("CQ N0XYZ FN42", 1500), ("N0XYZ K1ABC RR73", 700)] {
        let mut m = Modulator::new();
        m.set_offset_hz(offset);
        m.start(&symbols_of(text));
        let audio = synthesise(&run(&mut m), 0.5);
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
                assert_eq!(n, 1, "{text}");
                let s = out[0].unwrap();
                assert_eq!(s.text.as_str(), text);
                assert!(
                    (s.freq_hz - offset as f32).abs() < 10.5,
                    "{text}: {}",
                    s.freq_hz
                );
                assert!(s.dt_s.abs() < 0.025, "{text}: {}", s.dt_s);
            })
            .unwrap()
            .join()
            .unwrap();
    }
}
