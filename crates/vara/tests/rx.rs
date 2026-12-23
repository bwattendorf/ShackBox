//! The receiver end to end on synthesised audio (see common/mod.rs for what
//! that does and does not show), plus a survey of a real recording run only
//! when asked for.
mod common;

use common::*;
use vara::format::ROWS_500;
use vara::rng::Rnd;
use vara::tables::{generate, FskLevel, Seen};
use vara::{Event, Guess, Receiver};

fn seeds() -> (u32, u32) {
    (Rnd::seeded(4321).state, Rnd::seeded(777).state)
}

fn new_rx() -> Box<Receiver> {
    let mut rx = Box::new(Receiver::new());
    rx.reset();
    rx
}

fn level1(text: &[u8], offset: f32) -> Vec<i16> {
    let (t, w) = seeds();
    frame_audio(t, w, 1, &short_field(12, text), offset, 8000.0)
}

#[test]
fn decodes_each_level_with_known_seeds() {
    let (t, w) = seeds();
    let mut audio = silence(1.0);
    let l1 = short_field(12, b"CQ W1");
    let l2 = short_field(25, b"HELLO VARA");
    let l3 = short_field(37, b"LEVEL THREE FRAME");
    let call = callsign_field(b"W1BAW", 7);
    audio.extend(frame_audio(t, w, 1, &l1, 0.0, 8000.0));
    audio.extend(silence(1.5));
    audio.extend(frame_audio(t, w, 2, &l2, 20.0, 8000.0));
    audio.extend(silence(1.5));
    audio.extend(frame_audio(t, w, 3, &l3, -25.0, 8000.0));
    audio.extend(silence(1.5));
    audio.extend(frame_audio(t, w, 15, &call, 10.0, 8000.0));
    audio.extend(silence(1.0));
    let mut rx = new_rx();
    assert!(rx.set_seeds(t, w));
    let ev = run(&mut rx, &audio);
    let f = frames(&ev);
    assert_eq!(
        f.iter().map(|d| d.level).collect::<Vec<_>>(),
        [1, 2, 3, 15],
        "{ev:?}"
    );
    assert_eq!(&f[0].frame.as_slice()[..10], &l1[..]);
    assert_eq!(&f[1].frame.as_slice()[..23], &l2[..]);
    assert_eq!(&f[2].frame.as_slice()[..35], &l3[..]);
    assert_eq!(&f[3].frame.as_slice()[..6], &call[..]);
    assert!(f.iter().all(|d| d.checksum_ok && d.pilots >= 22));
    // Tuning, tenths of a hertz, within a quarter bin.
    for (d, want) in f.iter().zip([0, 200, -250, 100]) {
        let step = if d.level == 2 || d.level == 3 {
            117
        } else {
            59
        };
        assert!(
            (d.offset_dhz as i32 - want).abs() <= step,
            "level {} offset {} want {}",
            d.level,
            d.offset_dhz,
            want
        );
    }
    // The callsign frame reads as a callsign.
    let (c, bw) = vara::frame::callsign_frame(f[3].frame.as_slice()).unwrap_or_default();
    assert_eq!((c.as_bytes(), bw), (&b"W1BAW-7"[..], Some(500)));
    // Frames come out in time order, at the right times (1 s of silence first).
    assert!(f.windows(2).all(|p| p[0].at < p[1].at));
    let first_ms = f[0].at * 1000 / 750;
    assert!((1000..1100).contains(&first_ms), "{first_ms}");
}

#[test]
fn bursts_are_reported_without_seeds_and_without_decoding() {
    let mut audio = silence(1.0);
    audio.extend(level1(b"DET", 30.0));
    audio.extend(silence(1.0));
    let mut rx = new_rx();
    let ev = run(&mut rx, &audio);
    let b = bursts(&ev);
    assert_eq!(b.len(), 1, "{ev:?}");
    assert_eq!(b[0].guess, Guess::Level1);
    let ms = b[0].samples as u64 * 1000 / 750;
    assert!((5100..5500).contains(&ms), "{ms}");
    assert!(
        (b[0].offset_dhz as i32 - 300).abs() <= 60,
        "{}",
        b[0].offset_dhz
    );
    assert!(b[0].tones >= 15);
    assert!(frames(&ev).is_empty());
    // One frame is not enough to learn from.
    assert!(!ev.iter().any(|e| matches!(e, Event::Seeds(..))));
}

fn level1_tables(state: u32) -> FskLevel {
    let mut seen = Seen::new();
    let mut lv = FskLevel::new();
    assert!(generate(&ROWS_500, 1, state, &mut seen, &mut lv));
    lv
}

#[test]
fn learns_both_seeds_from_three_level1_frames_then_decodes_them() {
    let texts: [&[u8]; 3] = [b"CQ AB1", b"BCN", b"QRV 40"];
    let mut audio = silence(0.7);
    for (i, t) in texts.iter().enumerate() {
        audio.extend(level1(t, 12.0 * i as f32 - 12.0));
        audio.extend(silence(2.0));
    }
    let mut rx = new_rx();
    let ev = run(&mut rx, &audio);
    let learned = ev.iter().find_map(|e| match e {
        Event::Seeds(t, w) => Some((*t, *w)),
        _ => None,
    });
    let (t, w) = seeds();
    let (lt, lw) = learned.unwrap_or_else(|| panic!("no seeds: {ev:?}"));
    assert_eq!(lw, w);
    // Table states that tie can only differ in tables below level 1, which
    // do not exist: the level-1 tables must be the same.
    let (a, b) = (level1_tables(lt), level1_tables(t));
    assert_eq!(a.channel[..300], b.channel[..300]);
    assert_eq!(a.turbo[..96], b.turbo[..96]);
    assert_eq!(a.hops[..124], b.hops[..124]);
    assert_eq!(rx.seeds(), Some((lt, lw)));
    // The three kept frames are decoded once the seeds are known.
    let f = frames(&ev);
    assert_eq!(f.len(), 3, "{ev:?}");
    for (d, t) in f.iter().zip(texts) {
        assert_eq!(
            vara::frame::data(d.frame.as_slice()).map(|x| x.payload),
            Some(t)
        );
    }
}

#[test]
fn the_search_spreads_over_small_steps() {
    let mut audio = silence(0.5);
    for t in [&b"A1"[..], b"B2"] {
        audio.extend(level1(t, 0.0));
        audio.extend(silence(2.0));
    }
    let mut rx = new_rx();
    for c in audio.chunks(500) {
        rx.push(c);
    }
    let mut calls = 0u32;
    let mut got = None;
    while rx.work(64) {
        calls += 1;
        while let Some(e) = rx.next_event() {
            if let Event::Seeds(t, w) = e {
                got = Some((t, w));
            }
        }
    }
    while let Some(e) = rx.next_event() {
        if let Event::Seeds(t, w) = e {
            got = Some((t, w));
        }
    }
    assert!(calls > 1000, "{calls}");
    assert_eq!(got.map(|g| g.1), Some(seeds().1));
}

#[test]
fn noise_and_a_carrier_decode_nothing() {
    let mut audio = silence(20.0);
    add_noise(&mut audio, 2000.0, 5);
    let carrier = tones(&[64; 140], 128, 0.0, 8000.0); // 6 s at 1500 Hz
    audio[24_000..24_000 + carrier.len()]
        .iter_mut()
        .zip(&carrier)
        .for_each(|(a, c)| *a = a.saturating_add(*c));
    let mut rx = new_rx();
    let (t, w) = seeds();
    assert!(rx.set_seeds(t, w));
    let ev = run(&mut rx, &audio);
    assert!(frames(&ev).is_empty(), "{ev:?}");
    // The carrier is heard as a burst but uses one tone: never kept as a frame.
    assert!(
        bursts(&ev).iter().all(|b| b.tones < vara::rx::MIN_TONES),
        "{ev:?}"
    );
    assert_eq!(rx.stats().undecoded, 0);
    // And without seeds, noise teaches nothing.
    let mut rx = new_rx();
    let ev = run(&mut rx, &audio);
    assert!(!ev
        .iter()
        .any(|e| matches!(e, Event::Seeds(..) | Event::Frame(_))));
}

#[test]
fn decodes_in_noise_and_reports_the_limit() {
    let (t, w) = seeds();
    let text = short_field(12, b"WEAK");
    let mut ok_at = Vec::new();
    for snr in [10.0f32, 0.0, -3.0, -6.0, -9.0] {
        let mut good = 0;
        for trial in 0..4u32 {
            let mut audio = silence(1.0);
            audio.extend(frame_audio(t, w, 1, &text, 7.0, 8000.0));
            audio.extend(silence(1.0));
            add_noise(&mut audio, sigma_for(8000.0, snr), 100 + trial);
            let mut rx = new_rx();
            assert!(rx.set_seeds(t, w));
            let ev = run(&mut rx, &audio);
            let f = frames(&ev);
            good += f.iter().any(|d| d.frame.as_slice()[..10] == text[..]) as u32;
            assert!(
                f.iter().all(|d| d.frame.as_slice()[..10] == text[..]),
                "wrong frame at {snr} dB"
            );
        }
        println!("level 1 at {snr:+} dB SNR in 2500 Hz: {good} of 4 decoded");
        ok_at.push((snr, good));
    }
    assert_eq!(ok_at[0].1, 4);
    assert_eq!(ok_at[1].1, 4);
}

#[test]
fn seeds_that_cannot_be_seeded_states_are_refused() {
    let mut rx = new_rx();
    assert!(!rx.set_seeds(0x12_3456, seeds().1));
    assert!(!rx.set_seeds(seeds().0, 0x1000086));
    assert_eq!(rx.seeds(), None);
    assert!(rx.set_seeds(seeds().0, seeds().1));
    rx.forget_seeds();
    assert_eq!(rx.seeds(), None);
}

/// A real recording, used in place (never copied into this repository):
///
///   VARA_WAV=/path/to/recording.wav cargo test --release -p vara --test rx -- --ignored --nocapture
///
/// 16-bit PCM WAV at any rate (resampled linearly to 12 kHz), first channel.
/// Prints every event; with `VARA_SEEDS=TABLE,WHITE` (hex) the seed search
/// is skipped.
#[test]
#[ignore]
fn real_recording_survey() {
    let Ok(path) = std::env::var("VARA_WAV") else {
        println!("set VARA_WAV to a recording");
        return;
    };
    let b = std::fs::read(&path).expect("read the recording");
    let rate = u32::from_le_bytes([b[24], b[25], b[26], b[27]]);
    let ch = u16::from_le_bytes([b[22], b[23]]) as usize;
    let mut p = 12;
    while p + 8 <= b.len() && &b[p..p + 4] != b"data" {
        p += 8 + u32::from_le_bytes([b[p + 4], b[p + 5], b[p + 6], b[p + 7]]) as usize;
    }
    let d = &b[(p + 8).min(b.len())..];
    let x: Vec<f32> = d
        .chunks_exact(2 * ch)
        .map(|f| i16::from_le_bytes([f[0], f[1]]) as f32)
        .collect();
    let n = (x.len() as f64 * 12_000.0 / rate as f64) as usize;
    let audio: Vec<i16> = (0..n)
        .map(|i| {
            let t = i as f64 * rate as f64 / 12_000.0;
            let k = t as usize;
            let a = x[k.min(x.len() - 1)];
            let c = x[(k + 1).min(x.len() - 1)];
            (a + (c - a) * (t - k as f64) as f32) as i16
        })
        .collect();
    println!("{path}: {:.1} s at {rate} Hz", x.len() as f64 / rate as f64);
    let mut rx = new_rx();
    if let Ok(s) = std::env::var("VARA_SEEDS") {
        let v: Vec<u32> = s
            .split(',')
            .filter_map(|h| u32::from_str_radix(h.trim().trim_start_matches("0x"), 16).ok())
            .collect();
        assert!(
            v.len() == 2 && rx.set_seeds(v[0], v[1]),
            "VARA_SEEDS=TABLE,WHITE in hex"
        );
    }
    let start = std::time::Instant::now();
    // As `run`, but showing the seed search's way through the levels.
    let mut ev = Vec::new();
    let mut shown = None;
    let mut last = rx.search_state();
    let note = |st: (vara::seeds::Phase, u8, u16, u8),
                last: &mut (vara::seeds::Phase, u8, u16, u8)| {
        if (st.0, st.1) != (last.0, last.1) {
            println!(
                "  {:6.2} s: search {:?} level {} (best so far {}/24) -> {:?} level {}",
                start.elapsed().as_secs_f32(),
                last.0,
                last.1,
                last.3,
                st.0,
                st.1
            );
        }
        *last = st;
    };
    for c in audio.chunks(977) {
        rx.push(c);
        rx.work(64);
        note(rx.search_state(), &mut last);
        ev.extend(std::iter::from_fn(|| rx.next_event()));
    }
    rx.flush();
    while rx.work(4096) {
        note(rx.search_state(), &mut last);
        ev.extend(std::iter::from_fn(|| rx.next_event()));
        if shown.is_none() && start.elapsed().as_secs() > 600 {
            shown = Some(());
            println!("  (still searching after 10 minutes)");
        }
    }
    ev.extend(std::iter::from_fn(|| rx.next_event()));
    println!("{:.1} s of work on this PC", start.elapsed().as_secs_f32());
    for e in &ev {
        match e {
            Event::Burst(b) => println!(
                "  burst at {:7.2} s, {:.2} s, {:?}, offset {:+.1} Hz, {} tones",
                b.at as f32 / 750.0,
                b.samples as f32 / 750.0,
                b.guess,
                b.offset_dhz as f32 / 10.0,
                b.tones
            ),
            Event::Seeds(t, w) => println!("  seeds: table 0x{t:06x}, whitening 0x{w:06x}"),
            Event::SearchFailed => println!("  a seed search failed"),
            Event::Frame(d) => {
                let s = d.frame.as_slice();
                print!(
                    "  frame at {:7.2} s, level {}, offset {:+.1} Hz, pilots {}/24, {}: ",
                    d.at as f32 / 750.0,
                    d.level,
                    d.offset_dhz as f32 / 10.0,
                    d.pilots,
                    if d.checksum_ok {
                        "checksum valid"
                    } else {
                        "re-encodes exactly, checksum rule differs"
                    }
                );
                for x in s {
                    print!("{x:02x}");
                }
                println!();
                if d.level == 15 {
                    if let Some((c, bw)) = vara::frame::callsign_frame(s) {
                        println!(
                            "      callsign {} on {:?} Hz",
                            String::from_utf8_lossy(c.as_bytes()),
                            bw
                        );
                    }
                } else if let Some(data) = vara::frame::data(s) {
                    let text: String = data
                        .payload
                        .iter()
                        .map(|&c| {
                            if (0x20..0x7f).contains(&c) {
                                c as char
                            } else {
                                '.'
                            }
                        })
                        .collect();
                    println!(
                        "      payload {} bytes{}: {text}",
                        data.payload.len(),
                        if data.compressed { " (compressed)" } else { "" }
                    );
                }
            }
        }
    }
    println!("{:?}", rx.stats());
}

#[test]
fn a_receiver_made_in_zeroed_memory_works_and_fits_the_budget() {
    let size = std::mem::size_of::<Receiver>();
    println!("receiver: {size} bytes");
    assert!(size <= 250 * 1024, "{size}");
    // As the radio makes it: in zeroed static memory, no constructor run.
    let layout = std::alloc::Layout::new::<Receiver>();
    // SAFETY: all zero bytes are a valid receiver (see its documentation).
    let mut rx = unsafe { Box::from_raw(std::alloc::alloc_zeroed(layout).cast::<Receiver>()) };
    let (t, w) = seeds();
    assert_eq!(rx.seeds(), None);
    assert!(rx.set_seeds(t, w));
    let mut audio = silence(1.0);
    audio.extend(level1(b"ZERO", 0.0));
    audio.extend(silence(1.0));
    let f = frames(&run(&mut rx, &audio));
    assert_eq!(f.len(), 1);
    assert_eq!(&f[0].frame.as_slice()[..4], b"ZERO");
}
