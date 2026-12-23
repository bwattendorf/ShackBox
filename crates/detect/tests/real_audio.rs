//! The detector and the receivers against real third-party recordings.
//!
//! The recordings are other people's transmissions and test samples, so they
//! are NOT copied into this repository: the files are fetched to a directory
//! and used in place (sources in docs/PROVENANCE.md). This is a survey, not a
//! pass/fail test: it prints what each recording is taken for, and what the
//! receivers read from it. Point `SHACKBOX_AUDIO_DIR` at the directory and run:
//!
//!   cargo test --release -p detect --test real_audio -- --ignored --nocapture
use detect::Detector;

fn dir() -> std::path::PathBuf {
    std::env::var("SHACKBOX_AUDIO_DIR")
        .unwrap_or_else(|_| "/tmp/claude-0/s/760470605523/scratchpad/aud".into())
        .into()
}

/// First channel, 8 or 16 bit PCM, resampled (linear) to `to` Hz.
fn load(name: &str, to: u32) -> Option<Vec<i16>> {
    let b = std::fs::read(dir().join(name)).ok()?;
    let rate = u32::from_le_bytes(b[24..28].try_into().ok()?);
    let ch = u16::from_le_bytes(b[22..24].try_into().ok()?) as usize;
    let bits = u16::from_le_bytes(b[34..36].try_into().ok()?);
    let mut p = 12;
    while p + 8 <= b.len() && &b[p..p + 4] != b"data" {
        p += 8 + u32::from_le_bytes(b[p + 4..p + 8].try_into().ok()?) as usize;
    }
    let d = &b[(p + 8).min(b.len())..];
    let frame = ch * (bits as usize / 8);
    let x: Vec<f32> = d
        .chunks_exact(frame)
        .map(|f| {
            if bits == 16 {
                i16::from_le_bytes([f[0], f[1]]) as f32
            } else {
                (f[0] as f32 - 128.0) * 256.0
            }
        })
        .collect();
    let n = (x.len() as f64 * to as f64 / rate as f64) as usize;
    Some(
        (0..n)
            .map(|i| {
                let t = i as f64 * rate as f64 / to as f64;
                let k = t as usize;
                let a = x[k.min(x.len() - 1)];
                let c = x[(k + 1).min(x.len() - 1)];
                (a + (c - a) * (t - k as f64) as f32) as i16
            })
            .collect(),
    )
}

fn detect(name: &str) -> Vec<detect::Detection> {
    let Some(a) = load(name, 12_000) else {
        println!("{name}: not found");
        return vec![];
    };
    // Several samples are shorter than the detector's six seconds: repeat
    // them (the seam is an artefact of this survey) up to 12 s.
    let mut a = a;
    let one = a.clone();
    while a.len() < 12_000 * 12 && one.len() < 12_000 * 6 {
        a.extend(&one);
    }
    let mut d = Box::new(Detector::new());
    let mut v = Vec::new();
    for c in a.chunks(1000) {
        if let Some(r) = d.push(c) {
            v.push(r);
        }
    }
    println!(
        "{name}: {:.1} s, {} window(s)",
        a.len() as f32 / 12_000.0,
        v.len()
    );
    for r in &v {
        println!(
            "    {:?} conf {} at {} Hz shift {}",
            r.mode, r.confidence, r.freq_hz, r.shift_hz
        );
    }
    v
}

#[test]
#[ignore]
fn survey() {
    std::thread::Builder::new()
        .stack_size(16 << 20)
        .spawn(|| {
            for n in [
                "CW.wav",
                "Sound_Sample_High_Speed_CW.wav",
                "Sound_Sample_RTTY-45.wav",
                "Sound_Sample_BPSK31.wav",
                "Sound_Sample_FeldHell.wav",
                "Sound_Sample_PACKET_300.wav",
                "Sound_Sample_JT65A.wav",
                "wspr.wav",
                "jt65_000000_0001.wav",
                "jt65_000000_0002.wav",
                "jt65_DL7UAE_040308_002400.wav",
            ] {
                detect(n);
            }
            // RTTY: try 170 and 425 Hz shifts, mark at the detected tone.
            if let (Some(a), Some(r)) = (
                load("Sound_Sample_RTTY-45.wav", 8000),
                detect("Sound_Sample_RTTY-45.wav").first().copied(),
            ) {
                for (mark, reverse) in [
                    (r.freq_hz as f32, false),
                    (r.freq_hz as f32 + r.shift_hz as f32, true),
                ] {
                    for shift in [170.0, r.shift_hz as f32] {
                        let mut dec = rtty::decoder::Decoder::new(
                            8000,
                            rtty::Baud::B45_45,
                            mark,
                            shift,
                            reverse,
                        );
                        let mut s = String::new();
                        for c in a.chunks(500) {
                            dec.push(c, &mut |ch| s.push(ch as char));
                        }
                        println!(
                            "RTTY mark {mark} shift {shift} reverse {reverse}: {:?}",
                            s.chars().take(100).collect::<String>()
                        );
                    }
                }
            }
            // Hell at the detected tone.
            if let (Some(a), Some(r)) = (
                load("Sound_Sample_FeldHell.wav", 8000),
                detect("Sound_Sample_FeldHell.wav").first().copied(),
            ) {
                for slip in 0..7 {
                    let mut dec =
                        hell::decoder::Decoder::with_pixel_rate(8000, r.freq_hz as f32, 245.0);
                    for _ in 0..slip {
                        dec.slip_one();
                    }
                    let mut cols = 0;
                    let mut lit = 0;
                    for c in a.chunks(500) {
                        dec.push(c, &mut |col| {
                            cols += 1;
                            lit += col.iter().filter(|&&v| v > 127).count();
                        });
                    }
                    println!(
                        "Hell tone {} slip {slip}: {cols} columns, {lit} lit",
                        r.freq_hz
                    );
                    if slip == 0 {
                        let mut rows = vec![String::new(); 7];
                        let mut d2 =
                            hell::decoder::Decoder::with_pixel_rate(8000, r.freq_hz as f32, 245.0);
                        for c in a.chunks(500) {
                            d2.push(c, &mut |col| {
                                for (i, row) in rows.iter_mut().enumerate() {
                                    row.push(if col[i] > 127 { '#' } else { '.' });
                                }
                            });
                        }
                        for half in 0..2 {
                            println!("  every second column, from {half}:");
                            for row in &rows {
                                let v: String =
                                    row.chars().skip(half).step_by(2).take(110).collect();
                                println!("    {v}");
                            }
                        }
                    }
                }
            }
            // Hell at full resolution (14 slots a column), every slip: print
            // the picture of the slip with the most lit slots in tall columns.
            if let Some(a) = load("Sound_Sample_FeldHell.wav", 8000) {
                for slip in 0..14 {
                    let mut d = hell::tall::TallDecoder::new(8000, 1000.0);
                    for _ in 0..slip {
                        d.slip_one();
                    }
                    let mut cols: Vec<[u8; 14]> = Vec::new();
                    for c in a.chunks(500) {
                        d.push(c, &mut |col| cols.push(*col));
                    }
                    if slip == 0 || slip == 7 {
                        println!("Tall hell slip {slip}: {} columns", cols.len());
                        for r in 0..14 {
                            let l: String = cols
                                .iter()
                                .take(100)
                                .map(|c| if c[r] > 127 { '#' } else { '.' })
                                .collect();
                            println!("    {l}");
                        }
                    }
                }
            }
            // CW at the detected pitch.
            if let Some(a) = load("CW.wav", 8000) {
                let mut dec = cw::decoder::Decoder::new(8000, 597.0);
                let mut t = String::new();
                for c in a.chunks(400) {
                    dec.push(c, &mut |x| t.push_str(x));
                }
                println!(
                    "CW at 597 Hz ({:.0} wpm): {:?}",
                    dec.wpm(),
                    t.chars().take(150).collect::<String>()
                );
            }
            // WSPR.
            if let Some(a) = load("wspr.wav", 12_000) {
                let mut rx = Box::new(wspr::rx::Receiver::new());
                rx.start();
                for c in a.chunks(960) {
                    rx.push(c);
                }
                let mut out = [None; wspr::rx::MAX_SPOTS];
                let n = rx.finish(&mut out);
                println!("WSPR: {n} spot(s)");
                for s in out.iter().take(n).flatten() {
                    println!(
                        "    {} {} {} dBm  {:.1} Hz  dt {:.1}  snr {:.0}",
                        s.message.call(),
                        core::str::from_utf8(&s.message.grid).unwrap_or("?"),
                        s.message.dbm,
                        s.freq_hz,
                        s.dt_s,
                        s.snr_db
                    );
                }
            }
        })
        .unwrap()
        .join()
        .unwrap();
}
