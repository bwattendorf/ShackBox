//! Real recordings, used in place and never copied into the repository:
//! the WSJT project's sample files (SourceForge, wsjt/files/samples:
//! JT9+JT65/130610_2343.wav, an HF recording with JT65A signals, and
//! JT65/JT65B/*.wav). Set JT65_SAMPLES to the folder holding them and run
//! `cargo test -p jt65 --release --test real_audio -- --ignored --nocapture`.
use jt65::Submode;

/// 16-bit or 8-bit mono WAV to 12 kHz samples (linear interpolation when
/// the file is at another rate).
fn load(path: &std::path::Path) -> Option<Vec<i16>> {
    let b = std::fs::read(path).ok()?;
    if b.len() < 44 || &b[..4] != b"RIFF" || &b[8..12] != b"WAVE" {
        return None;
    }
    let (mut i, mut rate, mut bits, mut data) = (12usize, 0u32, 0u16, None);
    while i + 8 <= b.len() {
        let id = &b[i..i + 4];
        let len = u32::from_le_bytes([b[i + 4], b[i + 5], b[i + 6], b[i + 7]]) as usize;
        let body = &b[i + 8..(i + 8 + len).min(b.len())];
        if id == b"fmt " && body.len() >= 16 {
            rate = u32::from_le_bytes([body[4], body[5], body[6], body[7]]);
            bits = u16::from_le_bytes([body[14], body[15]]);
        } else if id == b"data" {
            data = Some(body);
        }
        i += 8 + len + (len & 1);
    }
    let d = data?;
    let x: Vec<f64> = match bits {
        16 => d
            .chunks_exact(2)
            .map(|c| i16::from_le_bytes([c[0], c[1]]) as f64)
            .collect(),
        8 => d.iter().map(|&v| (v as f64 - 128.0) * 256.0).collect(),
        _ => return None,
    };
    if rate == 12_000 {
        return Some(x.iter().map(|&v| v as i16).collect());
    }
    let n = (x.len() as f64 * 12_000.0 / rate as f64) as usize;
    Some(
        (0..n)
            .map(|k| {
                let p = k as f64 * rate as f64 / 12_000.0;
                let j = p as usize;
                let f = p - j as f64;
                let a = x[j.min(x.len() - 1)];
                let b = x[(j + 1).min(x.len() - 1)];
                (a + f * (b - a)) as i16
            })
            .collect(),
    )
}

#[test]
#[ignore]
fn wsjt_samples() {
    let Ok(dir) = std::env::var("JT65_SAMPLES") else {
        eprintln!("JT65_SAMPLES not set");
        return;
    };
    let dir = std::path::PathBuf::from(dir);
    let mut files: Vec<_> = std::fs::read_dir(&dir)
        .into_iter()
        .flatten()
        .flatten()
        .map(|e| e.path())
        .collect();
    files.sort();
    for f in files {
        let Some(a) = load(&f) else { continue };
        let name = f
            .file_name()
            .map(|n| n.to_string_lossy().to_string())
            .unwrap_or_default();
        let mode = if name.starts_with("130610") {
            Submode::A
        } else {
            Submode::B
        };
        // SAFETY: zero bytes are a valid receiver (all numbers and arrays).
        let mut rx: Box<jt65::rx::Receiver> = unsafe { Box::new_zeroed().assume_init() };
        rx.configure(mode, 200, 2700);
        if let Some(n) = std::env::var("JT65_SYNC_MIN")
            .ok()
            .and_then(|v| v.parse::<f32>().ok())
        {
            rx.set_sync_min(n);
        }
        let t = std::time::Instant::now();
        rx.start();
        for c in a.chunks(240) {
            rx.push(c);
        }
        rx.finish();
        let d = rx.decodes();
        eprintln!(
            "{name} ({:.1} s, {mode:?}): {} decodes, {} candidates, {:?}",
            a.len() as f64 / 12e3,
            d.len(),
            rx.candidates(),
            t.elapsed()
        );
        for x in d {
            eprintln!(
                "  {:5.1} dB  dt {:5.2}  {:7.1} Hz  {}  (erasures {}, changed {})",
                x.snr_db,
                x.dt_s,
                x.freq_hz,
                x.text.as_str(),
                x.erasures,
                x.hard_errors
            );
        }
    }
}
