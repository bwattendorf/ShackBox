//! The receiver on synthetic audio from the test-only transmitter.

mod common;

use acars::block::ETB;
use common::{add_noise, decode, silence, through_am, to_i16, Blk, Noise, Tx};

const REG: &[u8; 7] = b".N123AB";

fn downlink(text: &[u8]) -> Blk {
    Blk::new(REG, b"H1", b'3', text)
}

/// Some quiet, the block, some quiet.
fn air(blocks: &[Blk], tx: &Tx) -> Vec<f64> {
    let mut a = silence(1234);
    for b in blocks {
        a.extend(tx.msk(&b.bits()));
        a.extend(silence(2400));
    }
    a
}

#[test]
fn a_clean_block_decodes_with_its_fields() {
    let b = downlink(b"M01ADL1234POSN43312W123174,350,1234");
    let (got, st) = decode(&to_i16(&air(&[b], &Tx::default())));
    assert_eq!(got.len(), 1, "{st:?}");
    let m = &got[0];
    assert!(m.bcs_ok && m.complete);
    assert_eq!(
        (
            m.mode,
            m.ack,
            m.label,
            m.block_id,
            m.blocks,
            m.parity_errors
        ),
        (b'2', 0x15, *b"H1", b'3', 1, 0)
    );
    assert_eq!(&m.address, REG);
    assert_eq!(m.registration, b"N123AB");
    assert_eq!(m.text, b"M01ADL1234POSN43312W123174,350,1234");
    assert_eq!(m.msg_no.as_deref(), Some(&b"M01A"[..]));
    assert_eq!(m.flight.as_deref(), Some(&b"DL1234"[..]));
    let p = m.position.unwrap();
    assert_eq!((p.lat_mdeg, p.lon_mdeg), (43_312, -123_174));
    assert_eq!(&m.text[p.at..p.at + 13], b"N43312W123174");
    assert_eq!(
        (st.framing.syncs, st.blocks.good, st.blocks.failed),
        (1, 1, 0)
    );
}

#[test]
fn a_block_with_no_text() {
    let mut b = Blk::new(REG, b"_\x7f", b'5', b"");
    b.ack = b'A';
    let (got, _) = decode(&to_i16(&air(&[b], &Tx::default())));
    assert_eq!(got.len(), 1);
    assert!(got[0].bcs_ok && got[0].text.is_empty() && got[0].complete);
    assert_eq!(got[0].label, *b"_\x7f");
}

#[test]
fn any_audio_polarity_level_and_start_phase() {
    for (k, &(amp, phase)) in [(8000.0, 0.0), (-8000.0, 1.0), (300.0, 2.0), (30000.0, 4.0)]
        .iter()
        .enumerate()
    {
        let tx = Tx {
            amp,
            phase,
            ..Tx::default()
        };
        let mut a = silence(k * 3 + 1);
        a.extend(air(&[downlink(b"M01ADL1234HELLO")], &tx));
        let (got, _) = decode(&to_i16(&a));
        assert_eq!(got.len(), 1, "amp {amp}");
        assert!(got[0].bcs_ok);
    }
}

#[test]
fn tone_offsets_of_50_hz() {
    for off in [-50.0, -25.0, 25.0, 50.0] {
        let tx = Tx {
            tone_offset: off,
            ..Tx::default()
        };
        let (got, st) = decode(&to_i16(&air(
            &[downlink(b"M01ADL1234OFFSET TEST 0123456789")],
            &tx,
        )));
        assert_eq!(got.len(), 1, "{off} Hz: {st:?}");
        assert!(got[0].bcs_ok, "{off} Hz");
    }
}

#[test]
fn clock_errors_of_half_a_percent_on_a_full_block() {
    let text: Vec<u8> = (0..220).map(|k| b'A' + (k % 26) as u8).collect();
    for clock in [-0.005, -0.002, 0.002, 0.005] {
        let tx = Tx {
            clock,
            ..Tx::default()
        };
        let (got, st) = decode(&to_i16(&air(&[downlink(&text)], &tx)));
        assert_eq!(got.len(), 1, "{clock}: {st:?}");
        assert!(got[0].bcs_ok, "{clock}");
        assert_eq!(got[0].text, text);
    }
}

#[test]
fn through_an_am_carrier_and_envelope_detector() {
    let tx = Tx::default();
    let a = air(&[downlink(b"M01ADL1234VIA AM")], &tx);
    let mut n = Noise::new(7);
    let am = through_am(&a, tx.amp, 0.8, 0.02, &mut n);
    let (got, _) = decode(&to_i16(&am));
    assert_eq!(got.len(), 1);
    assert!(got[0].bcs_ok);
}

#[test]
fn two_messages_back_to_back() {
    let a = downlink(b"M01ADL1234FIRST");
    let mut b = Blk::new(b".G-ABCD", b"5Z", b'7', b"M02ABA0001SECOND");
    b.mode = b'2';
    let tx = Tx::default();
    // No gap at all between them beyond the second's pre-key.
    let mut audio = silence(500);
    audio.extend(tx.msk(&[a.bits(), b.bits()].concat()));
    audio.extend(silence(500));
    let (got, _) = decode(&to_i16(&audio));
    assert_eq!(got.len(), 2);
    assert_eq!(got[0].text, b"M01ADL1234FIRST");
    assert_eq!(got[1].text, b"M02ABA0001SECOND");
    assert_eq!(got[1].registration, b"G-ABCD");
    assert!(got.iter().all(|m| m.bcs_ok));
}

#[test]
fn a_broken_parity_character_is_counted() {
    let mut b = downlink(b"M01ADL1234PARITY");
    b.bad_parity_at = Some(16);
    let (got, _) = decode(&to_i16(&air(&[b], &Tx::default())));
    assert_eq!(got.len(), 1);
    assert_eq!(got[0].parity_errors, 1);
    // The sender's BCS covers what was sent, so it still passes.
    assert!(got[0].bcs_ok);
    assert_eq!(got[0].text, b"M01ADL1234PARITY");
}

#[test]
fn a_bad_bcs_is_reported_as_failed() {
    let mut b = downlink(b"M01ADL1234BAD CHECK");
    b.bcs = Some(0x1234);
    let (got, st) = decode(&to_i16(&air(&[b], &Tx::default())));
    assert_eq!(got.len(), 1);
    assert!(!got[0].bcs_ok, "never shown as good");
    assert_eq!(got[0].text, b"M01ADL1234BAD CHECK");
    assert_eq!((st.blocks.good, st.blocks.failed), (0, 1));
}

#[test]
fn a_bit_hit_in_the_text_fails_the_bcs() {
    // Flip one data bit of a text character on the air: parity and the
    // BCS both see it.
    let b = downlink(b"M01ADL1234HIT HERE");
    let mut bits = b.bits();
    let at = 16 * 8 + (5 + 20) * 8 + 2;
    bits[at] = !bits[at];
    let mut a = silence(1000);
    a.extend(Tx::default().msk(&bits));
    a.extend(silence(1000));
    let (got, _) = decode(&to_i16(&a));
    assert_eq!(got.len(), 1);
    assert!(!got[0].bcs_ok);
    assert_eq!(got[0].parity_errors, 1);
}

#[test]
fn multi_block_messages_are_joined_when_the_ids_follow() {
    let mut b1 = downlink(b"M01ADL1234PART ONE/");
    b1.suffix = ETB;
    b1.block_id = b'1';
    let mut b2 = downlink(b"PART TWO/");
    b2.suffix = ETB;
    b2.block_id = b'2';
    let mut b3 = downlink(b"PART THREE");
    b3.block_id = b'3';
    // b2 is heard twice (a resend): joined once.
    let (got, st) = decode(&to_i16(&air(&[b1, b2.clone(), b2, b3], &Tx::default())));
    assert_eq!(got.len(), 1, "{got:?}");
    let m = &got[0];
    assert_eq!(m.text, b"M01ADL1234PART ONE/PART TWO/PART THREE");
    assert!(m.bcs_ok && m.complete);
    assert_eq!((m.blocks, m.block_id), (3, b'1'));
    assert_eq!(m.flight.as_deref(), Some(&b"DL1234"[..]));
    assert_eq!(st.blocks.repeats, 1);
}

#[test]
fn blocks_whose_ids_do_not_follow_are_given_each_on_its_own() {
    let mut b1 = downlink(b"M01ADL1234FIRST HALF");
    b1.suffix = ETB;
    b1.block_id = b'1';
    let mut b3 = downlink(b"OTHER");
    b3.block_id = b'5';
    let (got, _) = decode(&to_i16(&air(&[b1, b3], &Tx::default())));
    assert_eq!(got.len(), 2);
    assert_eq!(got[0].text, b"M01ADL1234FIRST HALF");
    assert!(
        got[0].bcs_ok && !got[0].complete,
        "cut short, so incomplete"
    );
    assert_eq!(got[1].text, b"OTHER");
    assert!(got[1].complete);
}

#[test]
fn a_failed_block_inside_a_multi_block_message_is_shown_alone() {
    let mut b1 = downlink(b"M01ADL1234ONE/");
    b1.suffix = ETB;
    b1.block_id = b'1';
    let mut bad = downlink(b"TWO/");
    bad.block_id = b'2';
    bad.suffix = ETB;
    bad.bcs = Some(0);
    let mut b2 = bad.clone();
    b2.bcs = None;
    let mut b3 = downlink(b"THREE");
    b3.block_id = b'3';
    let (got, _) = decode(&to_i16(&air(&[b1, bad, b2, b3], &Tx::default())));
    assert_eq!(got.len(), 2, "{got:?}");
    assert!(!got[0].bcs_ok && got[0].text == b"TWO/");
    assert!(got[1].bcs_ok && got[1].complete);
    assert_eq!(got[1].text, b"M01ADL1234ONE/TWO/THREE");
}

#[test]
fn the_same_block_heard_twice_is_given_once() {
    let b = downlink(b"M01ADL1234SAME");
    let (got, st) = decode(&to_i16(&air(&[b.clone(), b], &Tx::default())));
    assert_eq!(got.len(), 1);
    assert_eq!(st.blocks.repeats, 1);
}

#[test]
fn noise_alone_gives_nothing() {
    let mut n = Noise::new(1);
    let mut a = silence(12_000 * 60);
    add_noise(&mut a, 8000.0, 0.0, &mut n);
    let (got, st) = decode(&to_i16(&a));
    assert!(got.is_empty(), "{got:?}");
    assert_eq!(st.blocks.good + st.blocks.failed, 0);
    // Pure silence and a steady tone neither.
    let (got, _) = decode(&vec![0i16; 12_000 * 5]);
    assert!(got.is_empty());
    let tone = Tx::default().msk(&vec![true; 12_000]);
    assert!(decode(&to_i16(&tone)).0.is_empty());
}

/// Blocks decoded with a good BCS out of `n`, at `snr_db` in 3 kHz.
fn good_at(snr_db: f64, n: usize) -> usize {
    let text = b"M01ADL1234POSN43312W123174,350,1234,0123456789ABCDEFGHIJ";
    let tx = Tx::default();
    let mut good = 0;
    for k in 0..n {
        let mut a = air(
            &[downlink(text)],
            &Tx {
                phase: k as f64,
                ..tx
            },
        );
        add_noise(&mut a, tx.amp, snr_db, &mut Noise::new(100 + k as u64));
        let (got, _) = decode(&to_i16(&a));
        good += got.iter().filter(|m| m.bcs_ok && m.text == text).count();
        assert!(
            got.iter().all(|m| m.text == text || !m.bcs_ok),
            "a good BCS on wrong text at {snr_db} dB"
        );
    }
    good
}

#[test]
fn noise_sweep() {
    // Print the curve (run with --nocapture), and hold the point where it
    // was all good when written.
    let mut curve = Vec::new();
    for snr in [20, 16, 14, 12, 11, 10, 9, 8, 6] {
        curve.push((snr, good_at(snr as f64, 20)));
    }
    println!("SNR (dB in 3 kHz) -> good blocks of 20: {curve:?}");
    let at = |s| curve.iter().find(|c| c.0 == s).map(|c| c.1).unwrap();
    assert_eq!(at(12), 20, "all good at 12 dB when written");
    assert!(
        curve.windows(2).all(|w| w[1].1 <= w[0].1),
        "worse with more noise"
    );
}

#[test]
fn fuzzed_bits_and_audio_do_not_panic() {
    let mut n = Noise::new(9);
    let mut f = acars::block::Framer::new();
    let mut a = acars::message::Assembler::new();
    let mut seen = 0;
    // Random bits, with valid sync sequences mixed in so the field logic
    // is reached.
    let sync = Blk::new(REG, b"H1", b'1', b"X").bits()[128..128 + 40].to_vec();
    for round in 0..20_000 {
        if round % 7 == 0 {
            for &b in &sync {
                f.push_bit(b);
            }
        }
        for _ in 0..(n.u64() % 300) {
            let bit = n.u64() & 1 == 1;
            if let Some(b) = f.push_bit(bit) {
                a.block(b, &mut |_| seen += 1);
            }
        }
    }
    a.flush(&mut |_| seen += 1);
    assert!(f.stats().syncs > 1000);
    // Random audio, including full-scale values.
    let mut rx = acars::rx::Receiver::new();
    for _ in 0..200 {
        let x: Vec<i16> = (0..480).map(|_| n.u64() as i16).collect();
        rx.push(&x, &mut |_| ());
    }
    rx.push(&[i16::MIN; 480], &mut |_| ());
    rx.push(&[i16::MAX; 480], &mut |_| ());
    let _ = seen;
}

#[test]
fn a_multi_block_message_is_given_after_the_quiet_time() {
    let mut b1 = downlink(b"M01ADL1234WAITING");
    b1.suffix = ETB;
    b1.block_id = b'1';
    let audio = to_i16(&air(&[b1], &Tx::default()));
    let mut rx = acars::rx::Receiver::new();
    let mut got = Vec::new();
    rx.push(&audio, &mut |m| got.push(common::Owned::from(m)));
    assert!(got.is_empty() && rx.building());
    let quiet = vec![0i16; 12_000];
    for _ in 0..acars::rx::QUIET_S {
        rx.push(&quiet, &mut |m| got.push(common::Owned::from(m)));
    }
    assert_eq!(got.len(), 1);
    assert!(!got[0].complete && got[0].bcs_ok);
    assert!(!rx.building());
}
