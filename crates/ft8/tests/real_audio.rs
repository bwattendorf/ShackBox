//! The receiver against real over-the-air recordings, compared with what
//! WSJT-X decoded from the same audio.
//!
//! The recordings are third-party amateur transmissions, so they are not
//! copied into this repository. They are the test files of kgoba/ft8_lib
//! (MIT), `test/wav/*.wav` with `*.txt` beside them. Point `FT8_WAV_DIR` at
//! that directory (default `/home/user/kgoba/ft8_lib/test/wav`) and run:
//!
//!   cargo test --release -p ft8 --test real_audio -- --ignored --nocapture
use ft8::rx::{Receiver, Spot, MAX_SPOTS};
use std::collections::BTreeSet;

fn dir() -> std::path::PathBuf {
    std::env::var("FT8_WAV_DIR")
        .unwrap_or_else(|_| "/home/user/kgoba/ft8_lib/test/wav".into())
        .into()
}

fn samples(path: &std::path::Path) -> Vec<i16> {
    let b = std::fs::read(path).unwrap();
    assert_eq!(&b[..4], b"RIFF");
    // 44-byte canonical header, 16-bit mono 12 kHz.
    assert_eq!(u32::from_le_bytes(b[24..28].try_into().unwrap()), 12_000);
    b[44..]
        .chunks_exact(2)
        .map(|c| i16::from_le_bytes([c[0], c[1]]))
        .collect()
}

/// Messages WSJT-X decoded: the text after the "~", up to two spaces.
fn expected(path: &std::path::Path) -> std::collections::BTreeMap<String, i32> {
    std::fs::read_to_string(path)
        .unwrap()
        .lines()
        .filter_map(|l| {
            let (head, m) = l.split_once('~')?;
            let snr = head.split_whitespace().nth(1)?.parse().ok()?;
            let m = m.trim_start();
            let end = m.find("  ").unwrap_or(m.len());
            Some((m[..end].trim().to_string(), snr))
        })
        .collect()
}

fn receive(a: Vec<i16>) -> Vec<Spot> {
    std::thread::Builder::new()
        .stack_size(16 << 20)
        .spawn(move || {
            let mut rx = Box::new(Receiver::new());
            rx.start();
            for c in a.chunks(960) {
                rx.push(c);
            }
            let mut out = [None; MAX_SPOTS];
            let n = rx.finish(&mut out);
            out.iter().take(n).flatten().copied().collect()
        })
        .unwrap()
        .join()
        .unwrap()
}

#[test]
#[ignore]
fn compare_with_wsjtx() {
    let mut files: Vec<_> = std::fs::read_dir(dir())
        .unwrap()
        .filter_map(|e| e.ok().map(|e| e.path()))
        .filter(|p| p.extension().is_some_and(|x| x == "wav"))
        .collect();
    files.sort();
    let (mut want, mut got_right, mut extra) = (0, 0, 0);
    let mut by_snr = std::collections::BTreeMap::<i32, (i32, i32)>::new();
    for f in &files {
        if !f.with_extension("txt").exists() {
            continue;
        }
        let exp = expected(&f.with_extension("txt"));
        let spots = receive(samples(f));
        let got: BTreeSet<String> = spots.iter().map(|s| s.text.as_str().to_string()).collect();
        let hit = exp.keys().filter(|k| got.contains(*k)).count();
        let ex: Vec<_> = got.iter().filter(|g| !exp.contains_key(*g)).collect();
        let miss: Vec<_> = exp.keys().filter(|k| !got.contains(*k)).collect();
        if std::env::var("FT8_VERBOSE").is_ok() {
            let txt = std::fs::read_to_string(f.with_extension("txt")).unwrap();
            for l in txt.lines() {
                if let Some((h, m)) = l.split_once('~') {
                    let m = m.trim();
                    if !got.contains(m) && !got.iter().any(|g| m.starts_with(g.as_str())) {
                        println!("   MISS {}  {l}", f.file_name().unwrap().to_string_lossy());
                    }
                    let _ = h;
                }
            }
        }
        for (m, snr) in &exp {
            let b = (snr.div_euclid(3) * 3).clamp(-24, 6);
            let e = by_snr.entry(b).or_insert((0, 0));
            e.1 += 1;
            e.0 += got.contains(m) as i32;
        }
        println!(
            "{}: {hit}/{} decoded, {} extra {ex:?}, missed {miss:?}",
            f.file_name().unwrap().to_string_lossy(),
            exp.len(),
            ex.len()
        );
        want += exp.len();
        got_right += hit;
        extra += ex.len();
    }
    for (b, (h, n)) in &by_snr {
        println!("WSJT-X SNR {b:>3}..{:>3} dB: {h}/{n}", b + 2);
    }
    println!(
        "TOTAL {got_right} of {want} ({:.0}%), {extra} messages WSJT-X did not report",
        100.0 * got_right as f64 / want as f64
    );
}
