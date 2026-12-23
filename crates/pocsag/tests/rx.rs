mod common;
use common::*;
use pocsag::bch::{correct, encode};
use pocsag::proto::{IDLE, SYNC};
use pocsag::{Kind, Receiver};

#[test]
fn sync_and_idle_are_codewords() {
    // Both fixed words must be valid BCH codewords with even parity.
    assert_eq!(correct(SYNC), Some((SYNC, 0)));
    assert_eq!(correct(IDLE), Some((IDLE, 0)));
    assert_eq!(encode(SYNC >> 11), SYNC);
    assert_eq!(encode(IDLE >> 11), IDLE);
}

#[test]
fn bch_corrects_one_and_two_errors_and_refuses_three() {
    let mut rng = Rng::new(1);
    for _ in 0..300 {
        let cw = encode((rng.next() & 0x1F_FFFF) as u32);
        assert_eq!(correct(cw), Some((cw, 0)));
        let i = (rng.next() % 32) as u32;
        let mut j = (rng.next() % 32) as u32;
        if j == i {
            j = (i + 1) % 32;
        }
        assert_eq!(correct(cw ^ (1 << i)), Some((cw, 1)));
        assert_eq!(correct(cw ^ (1 << i) ^ (1 << j)), Some((cw, 2)));
        // Three errors: never handed back as this codeword.
        let mut k = (rng.next() % 32) as u32;
        while k == i || k == j {
            k = (k + 1) % 32;
        }
        let r = correct(cw ^ (1 << i) ^ (1 << j) ^ (1 << k));
        assert!(r.map(|(c, _)| c) != Some(cw));
    }
}

fn pages() -> Vec<(u32, u8, Text<'static>)> {
    vec![
        (
            1_234_567,
            3,
            Text::Alpha("CQ DE N0CALL: NET TONIGHT 2000 LOCAL ON 146.52"),
        ),
        (8, 0, Text::Numeric("5551234 U-(12)")),
        (2_097_151, 1, Text::Tone),
        (200, 3, Text::Alpha("x")),
    ]
}

fn check(got: &[pocsag::Message]) {
    assert_eq!(got.len(), 4, "{} messages", got.len());
    assert_eq!(
        (got[0].ric, got[0].function, got[0].kind),
        (1_234_567, 3, Kind::Alpha)
    );
    assert_eq!(
        got[0].text(),
        b"CQ DE N0CALL: NET TONIGHT 2000 LOCAL ON 146.52"
    );
    assert_eq!((got[1].ric, got[1].kind), (8, Kind::Numeric));
    assert_eq!(got[1].text(), b"5551234 U-(12)");
    assert_eq!(
        (got[2].ric, got[2].kind, got[2].len),
        (2_097_151, Kind::Tone, 0)
    );
    assert_eq!(got[3].text(), b"x");
}

#[test]
fn every_rate_and_both_polarities() {
    let b = bits(&batches(&pages()), 576);
    for baud in [512u32, 1200, 2400] {
        for rate in [24000u32, 48000] {
            for invert in [false, true] {
                let mut f = Fsk::new(rate, baud as f64);
                f.invert = invert;
                let mut rx = Receiver::new(rate, baud).unwrap();
                let got = decode(&mut rx, &f.signal(&b));
                check(&got);
                assert!(got
                    .iter()
                    .all(|m| m.bad_codewords == 0 && m.fixed_bits == 0));
            }
        }
    }
}

#[test]
fn frequency_and_clock_errors() {
    let b = bits(&batches(&pages()), 576);
    for (dc, ppm) in [
        (-1500.0, 0.0),
        (1500.0, 0.0),
        (0.0, -1000.0),
        (0.0, 1000.0),
        (800.0, 500.0),
    ] {
        for baud in [512u32, 2400] {
            let mut f = Fsk::new(24000, baud as f64);
            f.dc_hz = dc;
            f.ppm = ppm;
            let mut rx = Receiver::new(24000, baud).unwrap();
            let got = decode(&mut rx, &f.signal(&b));
            assert_eq!(got.len(), 4, "dc {dc} ppm {ppm} baud {baud}");
            check(&got);
        }
    }
}

#[test]
fn short_preamble_and_a_long_message_over_batches() {
    let long = "THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG 0123456789 ".repeat(3);
    let p = vec![(77_777, 3, Text::Alpha(&long))];
    // 64 preamble bits only (the sync word is what matters).
    let b = bits(&batches(&p), 64);
    let mut rx = Receiver::new(24000, 1200).unwrap();
    let got = decode(&mut rx, &Fsk::new(24000, 1200.0).signal(&b));
    assert_eq!(got.len(), 1);
    assert_eq!(got[0].text(), long.as_bytes());
    assert!(rx.decoder().counts().batches >= 4);
}

#[test]
fn bit_errors_are_put_right() {
    // Flip two bits in every codeword after the first sync.
    let mut cws = batches(&pages());
    let mut rng = Rng::new(4);
    for (k, cw) in cws.iter_mut().enumerate() {
        if k % 17 != 0 {
            let i = rng.next() % 32;
            let j = (i + 1 + rng.next() % 31) % 32;
            *cw ^= (1 << i) ^ (1 << j);
        }
    }
    let b = bits(&cws, 576);
    let mut rx = Receiver::new(24000, 1200).unwrap();
    let got = decode(&mut rx, &Fsk::new(24000, 1200.0).signal(&b));
    check(&got);
    assert!(got[0].fixed_bits > 0);
}

#[test]
fn noise_alone_gives_nothing() {
    let mut rng = Rng::new(5);
    for baud in [512u32, 1200, 2400] {
        let mut rx = Receiver::new(24000, baud).unwrap();
        let x: Vec<i16> = (0..24000 * 20)
            .map(|_| (rng.gauss() * 8000.0) as i16)
            .collect();
        let got = decode(&mut rx, &x);
        assert!(got.is_empty(), "{baud}: {}", got.len());
    }
}

#[test]
fn refusals_and_queue() {
    assert!(Receiver::new(24000, 600).is_none());
    assert!(Receiver::new(8000, 2400).is_none());
    assert!(Receiver::new(48000, 512).is_some());
    assert!(Receiver::new(96000, 512).is_none());
    let many: Vec<(u32, u8, Text)> = (0..6).map(|k| (100 + k, 0, Text::Numeric("123"))).collect();
    let b = bits(&batches(&many), 576);
    let mut rx = Receiver::new(24000, 1200).unwrap();
    rx.push(&Fsk::new(24000, 1200.0).signal(&b));
    rx.flush();
    assert_eq!(rx.decoder().waiting(), pocsag::proto::QUEUE);
    assert_eq!(rx.decoder().counts().dropped, 2);
    assert_eq!(rx.read().unwrap().ric, 100);
    println!("Receiver {} bytes", std::mem::size_of::<Receiver>());
    assert!(std::mem::size_of::<Receiver>() < 4096);
}

/// Pages intact against SNR at the discriminator (in the bit rate); run
/// with --nocapture for the table.
#[test]
fn noise_sweep() {
    let p: Vec<(u32, u8, Text)> = (0..10)
        .map(|k| {
            (
                1000 + 7 * k,
                3,
                Text::Alpha("TEST PAGE 0123456789 ABCDEFGHIJ"),
            )
        })
        .collect();
    let b = bits(&batches(&p), 576);
    let mut table = Vec::new();
    for baud in [512u32, 1200, 2400] {
        let mut row = format!("{baud:4} baud:");
        for db in [4.0, 6.0, 8.0, 10.0, 12.0] {
            let mut ok = 0;
            for seed in 0..3 {
                let mut f = Fsk::new(24000, baud as f64);
                f.snr = Some(db);
                f.seed = 30 + seed;
                f.dc_hz = 400.0;
                let mut rx = Receiver::new(24000, baud).unwrap();
                ok += decode(&mut rx, &f.signal(&b))
                    .iter()
                    .filter(|m| m.text() == b"TEST PAGE 0123456789 ABCDEFGHIJ")
                    .count();
            }
            row += &format!(" {db} dB {ok}/30");
            table.push((baud, db, ok));
        }
        println!("{row}");
    }
    for baud in [512u32, 1200, 2400] {
        let ok = table.iter().find(|t| t.0 == baud && t.1 == 12.0).unwrap().2;
        assert!(ok >= 29, "{baud} baud at 12 dB: {ok}");
    }
}
