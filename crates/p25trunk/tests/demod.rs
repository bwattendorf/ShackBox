mod common;
use common::*;
use p25trunk::demod::{Frame, Receiver};

fn run(samples: &[i16]) -> Vec<Frame> {
    let mut rx = Receiver::new();
    samples.iter().filter_map(|&s| rx.push(s)).collect()
}

fn cc_stream(n: usize, rng: &mut Rng) -> (Vec<u8>, Vec<[u8; 12]>) {
    let mut d = random_dibits(200, rng);
    let mut sent = Vec::new();
    for i in 0..n {
        let blocks: Vec<[u8; 10]> = match i % 3 {
            0 => vec![grant(
                0,
                0x1000 | (i as u16 & 0xFFF),
                0x100 + i as u16,
                0x10000 + i as u32,
            )],
            1 => vec![
                net_status(0xABCDE, 0x123, 0x1001),
                rfss_status(0x123, 2, 3, 0x1001),
            ],
            _ => vec![
                iden_vu(1, 851_006_250, 6250, false),
                grant_update(0x1010, 7, 0x1011, 8),
                adj_status(0x123, 2, 4, 0x1022),
            ],
        };
        for (k, b) in blocks.iter().enumerate() {
            let mut h = *b;
            if k + 1 == blocks.len() {
                h[0] |= 0x80
            }
            sent.push(tsbk_bytes(h));
        }
        d.extend(tsdu(0x293, &blocks, rng));
    }
    d.extend(random_dibits(100, rng));
    (d, sent)
}

fn good_tsbks(f: &[Frame]) -> Vec<[u8; 12]> {
    f.iter()
        .filter_map(|x| match x {
            Frame::Tsbk {
                bytes, ok: true, ..
            } => Some(*bytes),
            _ => None,
        })
        .collect()
}

#[test]
fn clean_stream_every_block() {
    let mut rng = Rng(1);
    let (d, sent) = cc_stream(30, &mut rng);
    let f = run(&modulate(&d, Chan::default(), &mut rng));
    let got = good_tsbks(&f);
    assert_eq!(got, sent);
    let nids: Vec<_> = f
        .iter()
        .filter(|x| {
            matches!(
                x,
                Frame::Nid {
                    nac: 0x293,
                    duid: 7,
                    ..
                }
            )
        })
        .collect();
    assert_eq!(nids.len(), 30);
    assert!(!f
        .iter()
        .any(|x| matches!(x, Frame::Tsbk { ok: false, .. } | Frame::NidFail)));
}

fn count_ok(ch: Chan, n: usize, seed: u64) -> (usize, usize, usize) {
    let mut rng = Rng(seed);
    let (d, sent) = cc_stream(n, &mut rng);
    let f = run(&modulate(&d, ch, &mut rng));
    let got = good_tsbks(&f);
    // every good block must be one that was sent (no false accepts)
    for g in &got {
        assert!(
            sent.contains(g),
            "a block that was never sent passed the CRC"
        );
    }
    (
        got.len(),
        sent.len(),
        f.iter()
            .filter(|x| matches!(x, Frame::Tsbk { ok: false, .. }))
            .count(),
    )
}

#[test]
fn frequency_offset() {
    for off in [-1000.0, -500.0, -200.0, 200.0, 500.0, 1000.0] {
        let (got, sent, _) = count_ok(
            Chan {
                offset_hz: off,
                ..Chan::default()
            },
            20,
            2,
        );
        assert_eq!(got, sent, "offset {off}");
    }
}

#[test]
fn clock_error() {
    for ppm in [-500.0, -200.0, -50.0, 50.0, 200.0, 500.0] {
        let (got, sent, _) = count_ok(
            Chan {
                clock_ppm: ppm,
                ..Chan::default()
            },
            30,
            3,
        );
        assert_eq!(got, sent, "clock {ppm} ppm");
    }
}

#[test]
fn inverted_discriminator() {
    let mut rng = Rng(4);
    let (d, sent) = cc_stream(10, &mut rng);
    let f = run(&modulate(
        &d,
        Chan {
            invert: true,
            ..Chan::default()
        },
        &mut rng,
    ));
    assert_eq!(good_tsbks(&f), sent);
    assert!(f
        .iter()
        .any(|x| matches!(x, Frame::Nid { inverted: true, .. })));
    // fixed normal polarity refuses it
    let mut rx = Receiver::new();
    rx.set_polarity(p25trunk::demod::Polarity::Normal);
    let s = modulate(
        &d,
        Chan {
            invert: true,
            ..Chan::default()
        },
        &mut rng,
    );
    assert_eq!(s.iter().filter_map(|&x| rx.push(x)).count(), 0);
}

#[test]
fn noise_alone_finds_nothing() {
    let mut rng = Rng(5);
    let s = modulate(
        &vec![0u8; 24000],
        Chan {
            cnr_db: Some(-10.0),
            ..Chan::default()
        },
        &mut rng,
    );
    // 5 s of noise only (the "signal" is drowned 10 dB down)
    let f = run(&s);
    assert!(good_tsbks(&f).is_empty());
    let syncs = f
        .iter()
        .filter(|x| !matches!(x, Frame::Tsbk { .. }))
        .count();
    println!("noise: {} sync events in 5 s", syncs);
    assert!(syncs < 20);
    // and random dibits (a busy voice-like signal) give no good TSBK
    let d = random_dibits(48000, &mut rng);
    let f = run(&modulate(&d, Chan::default(), &mut rng));
    assert!(good_tsbks(&f).is_empty());
}

#[test]
fn lost_samples_resync() {
    let mut rng = Rng(6);
    let (d, sent) = cc_stream(20, &mut rng);
    let mut s = modulate(&d, Chan::default(), &mut rng);
    // cut out 37 ms in the middle of the 7th frame and 3 ms of the 13th
    let fr = 200 * 5 + 6 * 1500;
    s.drain(fr + 400..fr + 400 + 888);
    let fr2 = 200 * 5 + 12 * 1500 - 888;
    s.drain(fr2 + 300..fr2 + 300 + 71);
    let f = run(&s);
    let got = good_tsbks(&f);
    for g in &got {
        assert!(sent.contains(g));
    }
    println!("lost samples: {} of {} blocks", got.len(), sent.len());
    // only the damaged frames are lost
    assert!(
        got.len() >= sent.len() - 6,
        "{} of {}",
        got.len(),
        sent.len()
    );
}

#[test]
#[ignore = "sweep, prints a table: cargo test --release -- --ignored --nocapture"]
fn noise_sweep() {
    println!("CNR(24k) CNR(12.5k) blocks_ok/sent");
    for cnr in [4.0, 6.0, 7.0, 8.0, 9.0, 10.0, 12.0, 14.0, 16.0, 20.0] {
        let mut ok = 0;
        let mut sent = 0;
        for seed in 0..5 {
            let (g, s, _) = count_ok(
                Chan {
                    cnr_db: Some(cnr),
                    offset_hz: 150.0,
                    ..Chan::default()
                },
                30,
                100 + seed,
            );
            ok += g;
            sent += s;
        }
        println!(
            "{:6.1} {:8.1} {}/{} ({:.1}%)",
            cnr,
            cnr + 10.0 * (24.0f64 / 12.5).log10(),
            ok,
            sent,
            100.0 * ok as f64 / sent as f64
        );
    }
}
