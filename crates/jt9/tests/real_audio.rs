//! A real recording, used in place and never copied into the repository:
//! the WSJT project's sample `JT9+JT65/130610_2343.wav` (SourceForge,
//! wsjt/files/samples), an HF minute with JT9 signals. Set JT9_SAMPLE to
//! the file and run
//! `cargo test -p jt9 --release --test real_audio -- --ignored --nocapture`.

/// 16-bit mono 12 kHz WAV samples.
fn load(path: &str) -> Option<Vec<i16>> {
    let b = std::fs::read(path).ok()?;
    if b.len() < 44 || &b[..4] != b"RIFF" || &b[8..12] != b"WAVE" {
        return None;
    }
    let mut i = 12usize;
    while i + 8 <= b.len() {
        let id = &b[i..i + 4];
        let len = u32::from_le_bytes([b[i + 4], b[i + 5], b[i + 6], b[i + 7]]) as usize;
        if id == b"data" {
            let body = &b[i + 8..(i + 8 + len).min(b.len())];
            return Some(
                body.chunks_exact(2)
                    .map(|c| i16::from_le_bytes([c[0], c[1]]))
                    .collect(),
            );
        }
        i += 8 + len + (len & 1);
    }
    None
}

#[test]
#[ignore]
fn wsjt_sample() {
    let Ok(path) = std::env::var("JT9_SAMPLE") else {
        eprintln!("JT9_SAMPLE not set");
        return;
    };
    let Some(a) = load(&path) else {
        eprintln!("cannot read {path}");
        return;
    };
    // SAFETY: zero bytes are a valid receiver (all numbers and arrays).
    let mut rx: Box<jt9::rx::Receiver> = unsafe { Box::new_zeroed().assume_init() };
    if let Some(n) = std::env::var("JT9_STEPS").ok().and_then(|v| v.parse().ok()) {
        rx.set_steps(n);
    }
    let mut total = 0;
    for (lo, hi) in [(200, 1800), (1800, 3400), (3400, 5000)] {
        rx.configure(lo, hi);
        rx.start();
        for c in a.chunks(240) {
            rx.push(c);
        }
        let t = std::time::Instant::now();
        rx.finish();
        eprintln!(
            "{lo}..{hi} Hz: {} decodes, {} candidates, {:?}",
            rx.decodes().len(),
            rx.candidates(),
            t.elapsed()
        );
        for x in rx.decodes() {
            eprintln!(
                "  {:5.1} dB  dt {:5.2}  {:7.1} Hz  {}  (score {:.2})",
                x.snr_db,
                x.dt_s,
                x.freq_hz,
                x.text.as_str(),
                x.score
            );
        }
        total += rx.decodes().len();
    }
    eprintln!("{total} JT9 decodes");
}
