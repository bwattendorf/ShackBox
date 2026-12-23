//! FX.25 end to end: real-shaped AX.25 UI frames through the encoder,
//! byte and bit errors, the receiver, a plain AX.25 receiver, and the
//! AFSK 1200 modem.
use aprs::afsk::Demod;
use aprs::ax25::{encode_ui, Addr};
use aprs::hdlc;
use aprs::DISC_PER_HZ;
use fx25::rx::{Combined, CombinedEvent, Event, Receiver};
use fx25::tag::CODES;
use fx25::tx::{encode, max_frame, OUT_MAX};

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

/// A UI frame "W1BAW-9>APZ705,WIDE1-1,WIDE2-1:" + info.
fn ui(info: &[u8]) -> Vec<u8> {
    ui_path(info, 2)
}

/// A UI frame "W1BAW-9>APZ705" with the first `ndigis` of WIDE1-1,
/// WIDE2-1 + info.
fn ui_path(info: &[u8], ndigis: usize) -> Vec<u8> {
    let dst = Addr::parse("APZ705").unwrap();
    let src = Addr::parse("W1BAW-9").unwrap();
    let all = [
        Addr::parse("WIDE1-1").unwrap(),
        Addr::parse("WIDE2-1").unwrap(),
    ];
    let digis = &all[..ndigis];
    let mut out = vec![0u8; 400];
    let n = encode_ui(&dst, &src, digis, info, &mut out).unwrap();
    out.truncate(n);
    out
}

fn info_text(len: usize, seed: u64) -> Vec<u8> {
    let mut r = Rng(seed | 1);
    (0..len).map(|_| b' ' + r.below(95) as u8).collect()
}

fn tx(frame: &[u8], check: usize) -> (Vec<u8>, fx25::tag::Code) {
    let mut out = [0u8; OUT_MAX];
    let e = encode(frame, check, &mut out).unwrap();
    (out[..e.len].to_vec(), e.code)
}

/// Bits (LSB first) of preamble flags, the bytes, postamble flags.
fn bits_of(bytes: &[u8], pre: usize, post: usize) -> Vec<u8> {
    let mut v = Vec::new();
    for b in std::iter::repeat_n(&0x7Eu8, pre)
        .chain(bytes.iter())
        .chain(std::iter::repeat_n(&0x7Eu8, post))
    {
        for i in 0..8 {
            v.push((b >> i) & 1);
        }
    }
    v
}

/// Every event and its frame.
fn run_fx(bits: &[u8]) -> Vec<(Event, Vec<u8>)> {
    let mut rx = Receiver::new();
    let mut out = Vec::new();
    for &b in bits {
        if let Some(e) = rx.push(b) {
            let f = match e {
                Event::Frame { len, .. } => rx.frame()[..len].to_vec(),
                Event::Failed { .. } => Vec::new(),
            };
            out.push((e, f));
        }
    }
    out
}

fn run_plain(bits: &[u8]) -> Vec<Vec<u8>> {
    let mut rx = hdlc::Receiver::new();
    let mut out = Vec::new();
    for &b in bits {
        if let Some(len) = rx.push(b) {
            out.push(rx.frame()[..len].to_vec());
        }
    }
    out
}

fn run_combined(bits: &[u8]) -> Vec<(CombinedEvent, Vec<u8>)> {
    let mut rx = Combined::new();
    let mut out = Vec::new();
    for &b in bits {
        if let Some(e) = rx.push(b) {
            let f = match e {
                CombinedEvent::Plain { len } | CombinedEvent::Fx25 { len, .. } => {
                    rx.frame()[..len].to_vec()
                }
                CombinedEvent::Fx25Failed { .. } => Vec::new(),
            };
            out.push((e, f));
        }
    }
    out
}

/// For each code, a frame that the encoder puts in it.
fn frame_for_each_code() -> Vec<(Vec<u8>, usize, u8)> {
    let mut found: Vec<(Vec<u8>, usize, u8)> = Vec::new();
    for check in [16, 32, 64] {
        for len in 0..=max_frame(check) - 30 {
            // No digipeaters for the shortest, so the 32-byte codes are
            // reached too.
            let f = ui_path(
                &info_text(len, len as u64 * 7 + check as u64),
                2 * (len > 4) as usize,
            );
            let (_, code) = tx(&f, check);
            if !found.iter().any(|x| x.2 == code.tag) {
                found.push((f, check, code.tag));
            }
        }
    }
    found
}

#[test]
fn every_code_round_trips() {
    let all = frame_for_each_code();
    assert_eq!(all.len(), CODES.len(), "every code used");
    for (frame, check, tag) in &all {
        let (bytes, code) = tx(frame, *check);
        assert_eq!(code.tag, *tag);
        assert_eq!(bytes.len(), 8 + code.n as usize);
        let ev = run_fx(&bits_of(&bytes, 4, 2));
        assert_eq!(ev.len(), 1);
        assert_eq!(
            ev[0].0,
            Event::Frame {
                len: frame.len(),
                corrected: 0,
                tag: *tag,
                tag_errors: 0
            }
        );
        assert_eq!(&ev[0].1, frame);
    }
}

/// Distinct random positions in 0..n.
fn positions(r: &mut Rng, n: usize, count: usize) -> Vec<usize> {
    let mut v: Vec<usize> = Vec::new();
    while v.len() < count {
        let p = r.below(n);
        if !v.contains(&p) {
            v.push(p);
        }
    }
    v
}

#[test]
fn corrects_up_to_half_the_check_bytes() {
    let mut r = Rng(0x5EED);
    for (frame, check, tag) in frame_for_each_code() {
        let (bytes, code) = tx(&frame, check);
        let t = check / 2;
        for trial in 0..20 {
            let errors = if trial == 0 { t } else { 1 + r.below(t) };
            let mut b = bytes.clone();
            for p in positions(&mut r, code.n as usize, errors) {
                b[8 + p] ^= 1 + r.below(255) as u8;
            }
            let ev = run_fx(&bits_of(&b, 4, 2));
            assert_eq!(ev.len(), 1, "tag {tag} errors {errors}");
            match ev[0].0 {
                Event::Frame { corrected, .. } => {
                    assert_eq!(corrected as usize, errors);
                    assert_eq!(ev[0].1, frame);
                }
                e => panic!("tag {tag}, {errors} errors: {e:?}"),
            }
        }
    }
}

#[test]
fn beyond_the_limit_fails_and_never_gives_a_wrong_frame() {
    let mut r = Rng(0xBAD);
    let (mut failed, mut right) = (0, 0);
    for (frame, check, tag) in frame_for_each_code() {
        let (bytes, code) = tx(&frame, check);
        let t = check / 2;
        for _ in 0..40 {
            let errors = t + 1 + r.below(t);
            let mut b = bytes.clone();
            for p in positions(&mut r, code.n as usize, errors) {
                b[8 + p] ^= 1 + r.below(255) as u8;
            }
            let ev = run_fx(&bits_of(&b, 4, 2));
            assert_eq!(ev.len(), 1);
            match ev[0].0 {
                Event::Failed { tag: t2 } => {
                    assert_eq!(t2, tag);
                    failed += 1;
                }
                Event::Frame { .. } => {
                    // Only possible if every error fell in check bytes or
                    // pad the frame does not need; it must still be right.
                    assert_eq!(ev[0].1, frame, "wrong frame handed on");
                    right += 1;
                }
            }
        }
    }
    let total = 40 * CODES.len();
    println!("beyond the limit: {failed} failed, {right} still right (of {total})");
    assert_eq!(failed + right, total);
    assert!(failed * 10 >= total * 9);
}

#[test]
fn random_byte_errors() {
    // Each byte of the codeblock hit with probability p: the frame must
    // come out whenever the errors are within the limit, and never wrong.
    let mut r = Rng(77);
    let frame = ui(b"=4337.88N/07019.50W-RV on the road, FX.25 test frame 123");
    for check in [16, 32, 64] {
        let (bytes, code) = tx(&frame, check);
        let t = check / 2;
        let (mut within, mut ok, mut beyond, mut beyond_fail) = (0, 0, 0, 0);
        for trial in 0..400 {
            let p_permille = 20 + (trial % 8) * 25; // 2% .. 19.5%
            let mut b = bytes.clone();
            let mut errors = 0;
            for byte in &mut b[8..] {
                if r.below(1000) < p_permille {
                    *byte ^= 1 + r.below(255) as u8;
                    errors += 1;
                }
            }
            let ev = run_fx(&bits_of(&b, 4, 2));
            assert_eq!(ev.len(), 1);
            let good = matches!(ev[0].0, Event::Frame { .. });
            if good {
                assert_eq!(ev[0].1, frame);
            }
            if errors <= t {
                within += 1;
                assert!(good, "{errors} errors within {t} not corrected");
                ok += 1;
            } else {
                beyond += 1;
                if !good {
                    beyond_fail += 1;
                }
            }
        }
        println!(
            "RS({},{}): {ok}/{within} within the limit decoded, {beyond_fail}/{beyond} beyond it refused",
            code.n, code.k
        );
        assert!(within > 0 && beyond > 0);
    }
}

#[test]
fn plain_receiver_still_reads_fx25() {
    for (frame, check, _) in frame_for_each_code() {
        let (bytes, _) = tx(&frame, check);
        let got = run_plain(&bits_of(&bytes, 4, 2));
        assert_eq!(got, vec![frame.clone()]);
    }
}

#[test]
fn combined_gives_each_frame_once() {
    let a = ui(b"first frame, sent as FX.25");
    let b = ui(b"second frame, plain AX.25");
    let c = ui(b"third frame, FX.25 with errors in the frame part");
    let (ab, _) = tx(&a, 16);
    let (mut cb, code_c) = tx(&c, 32);
    // Damage the frame itself (plain receiver fails), within the limit.
    for p in [3usize, 10, 20, 30] {
        cb[8 + p] ^= 0x5A;
    }
    let mut bits = bits_of(&ab, 4, 2);
    // Plain AX.25 for b: build its HDLC bits from the FX.25 codeblock's
    // frame part (same HDLC), without tag and check bytes.
    let (bb, code_b) = tx(&b, 16);
    bits.extend(bits_of(&bb[8..8 + code_b.k as usize], 2, 2));
    bits.extend(bits_of(&cb, 4, 2));
    let ev = run_combined(&bits);
    let frames: Vec<(CombinedEvent, Vec<u8>)> = ev
        .into_iter()
        .filter(|e| !matches!(e.0, CombinedEvent::Fx25Failed { .. }))
        .collect();
    assert_eq!(frames.len(), 3, "{frames:?}");
    assert!(matches!(frames[0].0, CombinedEvent::Plain { .. }));
    assert_eq!(frames[0].1, a);
    assert!(matches!(frames[1].0, CombinedEvent::Plain { .. }));
    assert_eq!(frames[1].1, b);
    assert_eq!(
        frames[2].0,
        CombinedEvent::Fx25 {
            len: c.len(),
            corrected: 4,
            tag: code_c.tag
        }
    );
    assert_eq!(frames[2].1, c);
}

#[test]
fn tag_found_with_bit_errors_up_to_the_threshold() {
    let frame = ui(b"tag error test");
    let (bytes, _) = tx(&frame, 16);
    let mut r = Rng(9);
    for flips in 0..=12u32 {
        for _ in 0..10 {
            let mut b = bytes.clone();
            for p in positions(&mut r, 64, flips as usize) {
                b[p / 8] ^= 1 << (p % 8);
            }
            let ev = run_fx(&bits_of(&b, 4, 2));
            if flips <= fx25::rx::DEFAULT_TAG_ERRORS {
                assert_eq!(ev.len(), 1, "{flips} flips");
                assert_eq!(ev[0].1, frame);
                assert!(
                    matches!(ev[0].0, Event::Frame { tag_errors, .. } if tag_errors as u32 == flips)
                );
            } else {
                assert!(ev.is_empty(), "{flips} flips found");
            }
        }
    }
}

#[test]
fn threshold_setting_is_used() {
    let frame = ui(b"threshold");
    let (mut bytes, _) = tx(&frame, 16);
    bytes[0] ^= 0x0F; // 4 tag bits wrong
    let bits = bits_of(&bytes, 4, 2);
    let mut rx = Receiver::new();
    rx.set_tag_errors(3);
    assert!(bits.iter().all(|&b| rx.push(b).is_none()));
    rx.set_tag_errors(4);
    assert!(bits.iter().any(|&b| rx.push(b).is_some()));
}

#[test]
fn noise_alone_finds_nothing() {
    let mut r = Rng(0x1234_5678);
    let mut rx = Combined::new();
    for _ in 0..3_000_000 {
        let e = rx.push((r.next_u32() & 1) as u8);
        assert!(
            !matches!(e, Some(CombinedEvent::Fx25 { .. })),
            "a frame out of noise"
        );
    }
    assert_eq!(rx.fx25().counts().tags, 0);
}

#[test]
fn back_to_back_blocks() {
    let mut bits = Vec::new();
    let mut want = Vec::new();
    for i in 0..5 {
        let f = ui(&info_text(10 + i * 40, i as u64));
        let (b, _) = tx(&f, [16, 32, 64][i % 3]);
        bits.extend(bits_of(&b, 1, 0));
        want.push(f);
    }
    let got: Vec<Vec<u8>> = run_fx(&bits).into_iter().map(|e| e.1).collect();
    assert_eq!(got, want);
}

/// Test-only AFSK 1200 transmitter for raw bytes (FX.25 is not bit
/// stuffed outside the frame, so aprs's modulator cannot send it):
/// NRZI, phase-continuous tones, as an ideal discriminator sees them.
fn afsk(bits: &[u8], noise_hz: f64, r: &mut Rng) -> Vec<i16> {
    let mut out = Vec::new();
    let mut mark = true;
    for &b in bits {
        if b == 0 {
            mark = !mark;
        }
        let f = if mark { 1200.0 } else { 2200.0 };
        for _ in 0..20 {
            // An ideal FM discriminator gives the instantaneous frequency:
            // here the tone's audio waveform at 3 kHz deviation.
            out.push(f);
        }
    }
    let mut ph = 0.0f64;
    out.iter()
        .map(|&f: &f64| {
            ph += f / 24000.0;
            let hz = 3000.0 * (2.0 * std::f64::consts::PI * ph).sin() + noise_hz * r.gauss();
            (hz * DISC_PER_HZ as f64).clamp(-32767.0, 32767.0) as i16
        })
        .collect()
}

#[test]
fn through_the_afsk_modem() {
    let frames: Vec<Vec<u8>> = (0..30)
        .map(|i| ui(&info_text(30 + i * 3, 100 + i as u64)))
        .collect();
    // Over the levels where the plain receiver starts to lose frames,
    // FX.25 must win some back.
    let (mut plain_noisy, mut fx_noisy) = (0, 0);
    for noise in [0.0, 1200.0, 1500.0, 1600.0, 1700.0, 1800.0, 1900.0] {
        let mut r = Rng(42);
        let mut bits = Vec::new();
        for f in &frames {
            let (b, _) = tx(f, 64);
            bits.extend(bits_of(&b, 30, 3));
        }
        let audio = afsk(&bits, noise, &mut r);
        let mut d = Demod::new();
        d.init();
        let mut rx = Combined::new();
        let (mut plain, mut fx) = (Vec::new(), Vec::new());
        for &s in &audio {
            if let Some(b) = d.push(s) {
                match rx.push(b) {
                    Some(CombinedEvent::Plain { len }) => plain.push(rx.frame()[..len].to_vec()),
                    Some(CombinedEvent::Fx25 { len, .. }) => fx.push(rx.frame()[..len].to_vec()),
                    _ => {}
                }
            }
        }
        println!(
            "noise {noise} Hz rms: plain {} + FX.25 only {} of {}",
            plain.len(),
            fx.len(),
            frames.len()
        );
        for f in plain.iter().chain(fx.iter()) {
            assert!(frames.contains(f), "wrong frame");
        }
        if noise == 0.0 {
            assert_eq!(plain.len(), frames.len());
            assert!(fx.is_empty(), "no duplicates");
        }
        assert!(plain.len() + fx.len() <= frames.len());
        if (1500.0..=1800.0).contains(&noise) {
            plain_noisy += plain.len();
            fx_noisy += fx.len();
        }
    }
    println!("noisy levels: plain {plain_noisy}, FX.25 only {fx_noisy}");
    assert!(fx_noisy * 4 >= plain_noisy, "FX.25 adds too little");
}

#[test]
fn a_frame_sent_twice_is_given_twice() {
    // A retry is a new transmission: both copies are given, as a plain
    // receiver would; only the FX.25 copy of the same block is dropped.
    let f = ui(b"retry me");
    let (b, _) = tx(&f, 16);
    let mut bits = bits_of(&b, 4, 2);
    bits.extend(bits_of(&b, 4, 2));
    let ev = run_combined(&bits);
    assert_eq!(ev.len(), 2, "{ev:?}");
    for (e, fr) in &ev {
        assert!(matches!(e, CombinedEvent::Plain { .. }));
        assert_eq!(fr, &f);
    }
    // The second copy damaged in its frame part: FX.25 gives it.
    let mut b2 = b.clone();
    b2[8 + 5] ^= 0xFF;
    let mut bits = bits_of(&b, 4, 2);
    bits.extend(bits_of(&b2, 4, 2));
    let ev = run_combined(&bits);
    assert_eq!(ev.len(), 2, "{ev:?}");
    assert!(matches!(ev[0].0, CombinedEvent::Plain { .. }));
    assert!(matches!(ev[1].0, CombinedEvent::Fx25 { corrected: 1, .. }));
    assert_eq!(ev[1].1, f);
}
