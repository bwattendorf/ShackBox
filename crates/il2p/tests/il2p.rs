//! IL2P end to end: the specification's example packets, real-shaped
//! AX.25 frames of every kind and size, byte and bit errors, the sync
//! word, noise, and the AFSK 1200 modem.
use aprs::afsk::{Demod, Modulator};
use aprs::ax25::{encode_ui, Addr};
use aprs::DISC_PER_HZ;
use il2p::rx::{Event, Levels, Receiver};
use il2p::tx::{encode, OUT_MAX};

struct Rng(u64);
impl Rng {
    fn next_u32(&mut self) -> u32 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        (x >> 32) as u32
    }
    fn below(&mut self, n: usize) -> usize {
        ((self.next_u32() as u64 * n as u64) >> 32) as usize
    }
    fn gauss(&mut self) -> f64 {
        let u1 = (self.next_u32() as f64 + 0.5) / 4294967296.0;
        let u2 = (self.next_u32() as f64 + 0.5) / 4294967296.0;
        (-2.0 * u1.ln()).sqrt() * (2.0 * std::f64::consts::PI * u2).cos()
    }
}

fn hex(s: &str) -> Vec<u8> {
    s.split_whitespace()
        .map(|h| u8::from_str_radix(h, 16).unwrap())
        .collect()
}

/// The specification's three example packets (AX.25 frame, IL2P bytes
/// after the sync word, trailing CRC included), typed from it.
fn examples() -> [(Vec<u8>, Vec<u8>); 3] {
    [
        (
            hex("96 82 64 88 8A AE E4 96 96 68 90 8A 94 6F 81"),
            hex("26 57 4D 57 F1 D2 A8 F0 6A F2 7B AD 23 BD C0 7F 00 1D 2B"),
        ),
        (
            hex("86 A2 40 40 40 40 60 96 96 68 90 8A 94 FF 03 F0"),
            hex("6A EA 9C C2 01 11 FC 14 1F DA 6E F2 53 91 BD 47 6C 54 54"),
        ),
        (
            hex("96 82 64 88 8A AE E4 96 96 68 90 8A 94 65 B8 CF 30 31 32 33 34 35 36 37 38"),
            hex(
                "26 13 6D 02 8C FE FB E8 AA 94 2D 6A 34 43 35 3C 69 9F 0C 75 5A 38 A1 7F A5 DA D8 F6 EA \
                 57 37 3D B1 2A B0 DE 44 A8 20 D0 1D 5A 2B 38",
            ),
        ),
    ]
}

fn tx(frame: &[u8], crc: bool) -> Vec<u8> {
    let mut out = vec![0u8; OUT_MAX];
    let e = encode(frame, crc, &mut out).unwrap();
    out.truncate(e.len);
    out
}

/// MSB-first line bits: `pre` bytes of 0x55 preamble, the packet, two
/// bytes of 0x55 after.
fn bits_of(bytes: &[u8], pre: usize) -> Vec<u8> {
    let mut v = Vec::new();
    for b in std::iter::repeat_n(&0x55u8, pre)
        .chain(bytes.iter())
        .chain(std::iter::repeat_n(&0x55u8, 2))
    {
        for i in (0..8).rev() {
            v.push((b >> i) & 1);
        }
    }
    v
}

fn run(rx: &mut Receiver, bits: &[u8]) -> Vec<(Event, Vec<u8>)> {
    let mut out = Vec::new();
    for &b in bits {
        if let Some(e) = rx.push(b) {
            let f = match e {
                Event::Frame { len, .. } => rx.frame()[..len].to_vec(),
                Event::Failed => Vec::new(),
            };
            out.push((e, f));
        }
    }
    out
}

fn rx(crc: bool) -> Receiver {
    let mut r = Receiver::new();
    r.set_trailing_crc(crc);
    r
}

#[test]
fn spec_examples_encode_byte_for_byte() {
    for (i, (ax, il)) in examples().iter().enumerate() {
        let out = tx(ax, true);
        assert_eq!(out[..3], [0xF1, 0x5E, 0x48]);
        assert_eq!(&out[3..], &il[..], "example {i}");
    }
}

#[test]
fn spec_examples_decode() {
    for (ax, il) in examples() {
        let mut p = vec![0xF1, 0x5E, 0x48];
        p.extend_from_slice(&il);
        let ev = run(&mut rx(true), &bits_of(&p, 4));
        assert_eq!(ev.len(), 1);
        assert!(matches!(
            ev[0].0,
            Event::Frame {
                type1: true,
                corrected: 0,
                ..
            }
        ));
        assert_eq!(ev[0].1, ax);
    }
}

/// A UI frame "W1BAW-9>APZ705" with `digis` path entries and `info`.
fn ui(digis: &[&str], info: &[u8]) -> Vec<u8> {
    let dst = Addr::parse("APZ705").unwrap();
    let src = Addr::parse("W1BAW-9").unwrap();
    let d: Vec<Addr> = digis.iter().map(|s| Addr::parse(s).unwrap()).collect();
    let mut out = vec![0u8; 1200];
    let n = encode_ui(&dst, &src, &d, info, &mut out).unwrap();
    out.truncate(n);
    out
}

fn text(len: usize, seed: u64) -> Vec<u8> {
    let mut r = Rng(seed | 1);
    (0..len).map(|_| r.below(256) as u8).collect()
}

#[test]
fn every_size_round_trips_both_types() {
    for crc in [false, true] {
        for len in [
            0usize, 1, 2, 100, 238, 239, 240, 241, 477, 478, 479, 700, 956, 1007, 1023,
        ] {
            // Type 1 (no path) carries up to 1023 info bytes; type 0 (with
            // a path, 30-byte header) up to 993.
            for (digis, max) in [
                (&[][..], 1023usize),
                (&["WIDE1-1", "WIDE2-1"][..], 1023 - 30),
            ] {
                if len > max {
                    continue;
                }
                let f = ui(digis, &text(len, len as u64 + 3));
                let p = tx(&f, crc);
                let ev = run(&mut rx(crc), &bits_of(&p, 4));
                assert_eq!(ev.len(), 1, "len {len} digis {} crc {crc}", digis.len());
                match ev[0].0 {
                    Event::Frame { type1, .. } => assert_eq!(type1, digis.is_empty()),
                    e => panic!("{e:?}"),
                }
                assert_eq!(ev[0].1, f);
            }
        }
    }
}

#[test]
fn back_to_back_packets() {
    let mut bits = Vec::new();
    let mut want = Vec::new();
    for i in 0..6 {
        let f = ui(
            if i % 2 == 0 { &[] } else { &["WIDE2-2"] },
            &text(i * 90, i as u64),
        );
        // Preamble only before the first, as the specification allows.
        bits.extend(bits_of(&tx(&f, false), if i == 0 { 4 } else { 0 }));
        want.push(f);
    }
    let got: Vec<Vec<u8>> = run(&mut rx(false), &bits)
        .into_iter()
        .map(|e| e.1)
        .collect();
    assert_eq!(got, want);
}

/// Byte offsets of each payload block's start and length on air.
fn block_spans(payload: usize) -> Vec<(usize, usize)> {
    let b = il2p::tx::Blocks::for_payload(payload);
    let mut at = 3 + 15;
    (0..b.count)
        .map(|i| {
            let s = (at, b.size(i) + 16);
            at += s.1;
            s
        })
        .collect()
}

fn positions(r: &mut Rng, start: usize, n: usize, count: usize) -> Vec<usize> {
    let mut v: Vec<usize> = Vec::new();
    while v.len() < count {
        let p = start + r.below(n);
        if !v.contains(&p) {
            v.push(p);
        }
    }
    v
}

#[test]
fn corrects_eight_bytes_a_block_and_one_in_the_header() {
    let mut r = Rng(31337);
    let f = ui(&[], &text(600, 9)); // three blocks
    let p = tx(&f, false);
    for _ in 0..60 {
        let mut b = p.clone();
        let mut total = 0;
        if r.below(2) == 1 {
            let at = 3 + r.below(15);
            b[at] ^= 1 + r.below(255) as u8;
            total += 1;
        }
        for (start, n) in block_spans(f.len() - 16) {
            let k = 1 + r.below(8);
            for q in positions(&mut r, start, n, k) {
                b[q] ^= 1 + r.below(255) as u8;
            }
            total += k;
        }
        let ev = run(&mut rx(false), &bits_of(&b, 4));
        assert_eq!(ev.len(), 1);
        assert!(matches!(ev[0].0, Event::Frame { corrected, .. } if corrected as usize == total));
        assert_eq!(ev[0].1, f);
    }
}

#[test]
fn beyond_the_limit_never_gives_a_wrong_frame() {
    let mut r = Rng(4242);
    let f = ui(&[], &text(300, 5));
    for crc in [false, true] {
        let p = tx(&f, crc);
        let (mut failed, mut lost) = (0, 0);
        for _ in 0..200 {
            let mut b = p.clone();
            let spans = block_spans(f.len() - 16);
            let (start, n) = spans[r.below(spans.len())];
            let k = 9 + r.below(12);
            for q in positions(&mut r, start, n, k) {
                b[q] ^= 1 + r.below(255) as u8;
            }
            let ev = run(&mut rx(crc), &bits_of(&b, 4));
            match ev.first() {
                Some((Event::Failed, _)) => failed += 1,
                Some((Event::Frame { .. }, g)) => assert_eq!(g, &f, "wrong frame (crc {crc})"),
                None => lost += 1,
            }
        }
        println!("crc {crc}: {failed} failed, {lost} silent, of 200");
        assert!(failed >= 190);
    }
}

#[test]
fn header_with_two_bad_bytes_is_dropped_quietly() {
    let f = ui(&[], b"two header errors");
    let mut p = tx(&f, false);
    p[3] ^= 0x01;
    p[10] ^= 0x80;
    let mut r = rx(false);
    let ev = run(&mut r, &bits_of(&p, 4));
    assert!(ev.iter().all(|e| !matches!(e.0, Event::Frame { .. })));
    assert_eq!(r.counts().bad_headers, 1);
}

#[test]
fn crc_catches_what_it_should() {
    // A good packet whose CRC bytes have one bit error each still passes
    // (Hamming); a CRC that does not match the frame fails it.
    let f = ui(&[], b"crc check");
    let mut p = tx(&f, true);
    let n = p.len();
    for i in 0..4 {
        p[n - 4 + i] ^= 1 << (i + 2);
    }
    let ev = run(&mut rx(true), &bits_of(&p, 4));
    assert_eq!(ev[0].1, f);
    let mut p = tx(&f, true);
    p[n - 1] = il2p::hamming::encode(il2p::hamming::decode(p[n - 1]) ^ 1);
    let mut r = rx(true);
    let ev = run(&mut r, &bits_of(&p, 4));
    assert_eq!(ev.len(), 1);
    assert_eq!(ev[0].0, Event::Failed);
    assert_eq!(r.counts().bad_crcs, 1);
}

#[test]
fn sync_word_tolerance_and_inversion() {
    let f = ui(&[], b"sync test");
    let p = tx(&f, false);
    for flips in 0..4usize {
        for inverted in [false, true] {
            let mut b = p.clone();
            for k in 0..flips {
                b[k % 3] ^= 0x40 >> (2 * k);
            }
            let mut bits = bits_of(&b, 4);
            if inverted {
                for x in bits.iter_mut() {
                    *x ^= 1;
                }
            }
            let ev = run(&mut rx(false), &bits);
            if flips <= 1 {
                assert_eq!(ev.len(), 1, "flips {flips} inverted {inverted}");
                assert!(matches!(ev[0].0, Event::Frame { inverted: i, .. } if i == inverted));
                assert_eq!(ev[0].1, f);
            } else {
                assert!(ev.is_empty(), "found with {flips} sync bits wrong");
            }
        }
    }
    // Allowing 3: found with 3.
    let mut b = p.clone();
    b[0] ^= 0x07;
    let mut r = rx(false);
    r.set_sync_errors(3);
    assert_eq!(run(&mut r, &bits_of(&b, 4)).len(), 1);
}

#[test]
fn noise_alone_gives_no_frame() {
    let mut g = Rng(0xDEAD_BEEF);
    for crc in [false, true] {
        let mut r = rx(crc);
        for _ in 0..3_000_000 {
            let e = r.push((g.next_u32() & 1) as u8);
            assert!(
                !matches!(e, Some(Event::Frame { .. })),
                "a frame from noise"
            );
        }
        let c = r.counts();
        println!(
            "crc {crc}: {} false syncs, {} headers refused, {} payloads failed",
            c.syncs, c.bad_headers, c.bad_payloads
        );
        assert!(c.syncs > 0, "false syncs are expected in 3 M bits");
    }
}

/// Tones for line bits (1 = mark 1200 Hz, no NRZI), as an ideal FM
/// discriminator sees them, with noise.
fn afsk_lines(bits: &[u8], noise_hz: f64, r: &mut Rng) -> Vec<i16> {
    let mut ph = 0.0f64;
    let mut out = Vec::new();
    for &b in bits {
        let f = if b == 1 { 1200.0 } else { 2200.0 };
        for _ in 0..20 {
            ph += f / 24000.0;
            let hz = 3000.0 * (2.0 * std::f64::consts::PI * ph).sin() + noise_hz * r.gauss();
            out.push((hz * DISC_PER_HZ as f64).clamp(-32767.0, 32767.0) as i16);
        }
    }
    out
}

/// The same frame as plain AX.25 through aprs's own modulator.
fn ax25_audio(frame: &[u8], noise_hz: f64, r: &mut Rng) -> Vec<i16> {
    let mut m = Modulator::new();
    m.init();
    assert!(m.send(frame));
    let mut out = Vec::new();
    while m.busy() {
        let hz = m.next_hz() as f64 + noise_hz * r.gauss();
        out.push((hz * DISC_PER_HZ as f64).clamp(-32767.0, 32767.0) as i16);
    }
    out
}

#[test]
fn through_the_afsk_modem_against_plain_ax25() {
    let frames: Vec<Vec<u8>> = (0..30)
        .map(|i| ui(&[], &text(60 + i * 5, 200 + i as u64)))
        .collect();
    let (mut il_total, mut ax_total) = (0, 0);
    for noise in [0.0, 1200.0, 1500.0, 1600.0, 1700.0, 1800.0] {
        let mut r = Rng(7);
        // IL2P, 30 bytes of preamble each.
        let mut bits = Vec::new();
        for f in &frames {
            bits.extend(bits_of(&tx(f, true), 30));
        }
        let audio = afsk_lines(&bits, noise, &mut r);
        let mut d = Demod::new();
        d.init();
        let mut lv = Levels::new();
        let mut rxr = rx(true);
        let mut il = 0;
        for &s in &audio {
            if let Some(b) = d.push(s) {
                if let Some(Event::Frame { len, .. }) = rxr.push(lv.push(b)) {
                    assert!(
                        frames.iter().any(|f| f[..] == rxr.frame()[..len]),
                        "wrong frame"
                    );
                    il += 1;
                }
            }
        }
        // Plain AX.25.
        let mut audio = Vec::new();
        for f in &frames {
            audio.extend(ax25_audio(f, noise, &mut r));
        }
        let mut d = Demod::new();
        d.init();
        let mut h = aprs::hdlc::Receiver::new();
        let mut ax = 0;
        for &s in &audio {
            if let Some(b) = d.push(s) {
                if h.push(b).is_some() {
                    ax += 1;
                }
            }
        }
        println!(
            "noise {noise} Hz rms: IL2P {il}, AX.25 {ax} of {}",
            frames.len()
        );
        if noise == 0.0 {
            assert_eq!(il, frames.len());
            assert_eq!(ax, frames.len());
        }
        if noise >= 1500.0 {
            il_total += il;
            ax_total += ax;
        }
    }
    println!("noisy levels: IL2P {il_total}, AX.25 {ax_total}");
    assert!(il_total > ax_total, "IL2P should beat plain AX.25 in noise");
}
