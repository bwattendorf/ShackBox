//! Tests, with a MarsChat encoder of their own (written from the same
//! document; there is no transmitter in the crate).

use crate::frame::{
    classify, crc8, from_bytes, to_bytes, Class, Frame, Kind, FLAG_CYRILLIC, FLAG_ENCRYPTED,
    FLAG_MORE, OP_PING,
};
use crate::monitor::{Monitor, What, LOST, SESSION_LOST_S};
use crate::text::{render, Text};

/// The 50 bits of a frame: fields in order, then the CRC of them.
fn encode(kind: Kind, seq: u8, ack: u8, flags: u8, codes: [u8; 5]) -> u64 {
    let mut v: u64 = 1; // marker
    let mut put = |x: u64, n: u32| v = (v << n) | (x & ((1 << n) - 1));
    put(kind.bits() as u64, 2);
    put(seq as u64, 3);
    put(ack as u64, 3);
    put((flags & FLAG_ENCRYPTED != 0) as u64, 1);
    put((flags & FLAG_MORE != 0) as u64, 1);
    put((flags & FLAG_CYRILLIC != 0) as u64, 1);
    for c in codes {
        put(c as u64, 6);
    }
    // 42 bits so far: as six bytes, most significant first, 6 zero bits
    // after.
    let b = v << 6;
    let bytes: Vec<u8> = (0..6).map(|i| (b >> (40 - 8 * i)) as u8).collect();
    (v << 8) | crc8(&bytes) as u64
}

/// Letters, digits and spaces to codes.
fn code(c: char) -> u8 {
    match c {
        'A'..='Z' => c as u8 - b'A' + 1,
        '0'..='9' => c as u8 - b'0' + 27,
        ' ' => 37,
        _ => panic!("{c:?} has no code here"),
    }
}

/// A text as frames of five codes (the last padded with END), numbered
/// from `seq`, all but the last with "more".
fn text_frames(kind: Kind, seq: u8, text: &str, extra: u8) -> Vec<u64> {
    let codes: Vec<u8> = text.chars().map(code).collect();
    let chunks: Vec<&[u8]> = codes.chunks(5).collect();
    chunks
        .iter()
        .enumerate()
        .map(|(i, ch)| {
            let mut c = [0u8; 5];
            c[..ch.len()].copy_from_slice(ch);
            let more = if i + 1 < chunks.len() { FLAG_MORE } else { 0 };
            encode(kind, (seq + i as u8) & 7, 0, more | extra, c)
        })
        .collect()
}

fn frame(bits: u64) -> Frame {
    match classify(bits) {
        Class::MarsChat(f) => f,
        c => panic!("{bits:#x}: {c:?}"),
    }
}

/// Feed `bits` heard at slot `slot` (two-minute slots from midnight).
fn hear(m: &mut Monitor, bits: u64, freq_dhz: i32, slot: u32) -> u8 {
    m.heard(&frame(bits), bits, freq_dhz, -20, 0, slot * 120)
}

// ------------------------------------------------------------ the frame

#[test]
fn hello_is_the_documents_worked_example() {
    // Section 15: "HELLO" as a beacon, sequence 0, nothing else set; the
    // six bytes before the CRC are worked out there byte by byte.
    let bits = encode(Kind::Beacon, 0, 0, 0, [8, 5, 12, 12, 15]);
    let b = to_bytes(bits);
    assert_eq!(&b[..5], &[0x80, 0x02, 0x05, 0x30, 0xC3]);
    assert_eq!(b[5] & 0xC0, 0xC0);
    // The CRC in b42..b49 is the CRC of those six bytes (low bits of the
    // sixth zero), as the section says to check.
    let crc = crc8(&[0x80, 0x02, 0x05, 0x30, 0xC3, 0xC0]);
    assert_eq!(((b[5] & 0x3F) << 2) | (b[6] >> 6), crc);
    assert_eq!(b[6] & 0x3F, 0);
    let f = frame(from_bytes(&b));
    assert_eq!((f.kind, f.seq, f.ack, f.flags), (Kind::Beacon, 0, 0, 0));
    let mut t: Text<32> = Text::new();
    render(&f.codes(), false, true, &mut t);
    assert_eq!(t.as_str(), "HELLO");
}

/// CRC-8 the slow way: polynomial long division of the message followed by
/// eight zeros, with the first eight bits inverted (start value all ones)
/// and the remainder inverted.
fn crc_by_division(data: &[u8]) -> u8 {
    let mut bits: Vec<u8> = data
        .iter()
        .flat_map(|&d| (0..8).rev().map(move |k| d >> k & 1))
        .collect();
    for b in bits.iter_mut().take(8) {
        *b ^= 1;
    }
    bits.extend([0; 8]);
    let poly = [1u8, 0, 0, 1, 0, 1, 1, 1, 1]; // x^8 + x^5 + x^3 + x^2 + x + 1
    for i in 0..bits.len() - 8 {
        if bits[i] == 1 {
            for (j, &p) in poly.iter().enumerate() {
                bits[i + j] ^= p;
            }
        }
    }
    let r = bits[bits.len() - 8..].iter().fold(0u8, |a, &b| a << 1 | b);
    !r
}

#[test]
fn the_crc_is_crc8_autosar() {
    // The CRC catalogue's check value for CRC-8/AUTOSAR ("123456789").
    assert_eq!(crc8(b"123456789"), 0xDF);
    let mut x = 0x1234_5678u32;
    for len in 1..12 {
        let data: Vec<u8> = (0..len)
            .map(|_| {
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                x as u8
            })
            .collect();
        assert_eq!(crc8(&data), crc_by_division(&data), "{data:x?}");
    }
    // The document's own one-byte examples (0x00 -> 0x12, 0xFF -> 0xC2) do
    // not follow its algorithm; this is what the algorithm gives.
    assert_eq!(crc8(&[0x00]), crc_by_division(&[0x00]));
    assert_ne!(crc8(&[0x00]), 0x12);
    assert_ne!(crc8(&[0xFF]), 0xC2);
}

#[test]
fn every_field_comes_back() {
    for kind in [Kind::Beacon, Kind::Data, Kind::Ack, Kind::Ctrl] {
        for seq in 0..8 {
            for flags in 0..8 {
                let codes = [seq * 7 % 62 + 1, flags, 33, 0, 61];
                let f = frame(encode(kind, seq, 7 - seq, flags, codes));
                assert_eq!(
                    (f.kind, f.seq, f.ack, f.flags, f.codes()),
                    (kind, seq, 7 - seq, flags, codes)
                );
            }
        }
    }
}

#[test]
fn a_flipped_bit_anywhere_is_not_marschat() {
    let bits = encode(Kind::Data, 3, 5, FLAG_MORE, [8, 9, 37, 23, 1]);
    assert!(matches!(classify(bits), Class::MarsChat(_)));
    for k in 0..50 {
        assert_eq!(classify(bits ^ 1 << k), Class::NotMarsChat, "bit {k}");
    }
    // Two flipped bits: the CRC misses some pairs; count them.
    let mut missed = 0;
    let mut pairs = 0;
    for a in 0..50 {
        for b in a + 1..50 {
            pairs += 1;
            missed += matches!(classify(bits ^ 1 << a ^ 1 << b), Class::MarsChat(_)) as u32;
        }
    }
    println!("two-bit errors passing the CRC: {missed} of {pairs}");
    assert!(missed * 50 < pairs, "{missed} of {pairs}");
}

#[test]
fn a_later_version_is_dropped_and_code_63_later_is_not() {
    let later = encode(Kind::Beacon, 0, 0, 0, [63, 1, 2, 3, 4]);
    assert_eq!(classify(later), Class::Later);
    assert!(crate::frame::is_marschat(later));
    // Encrypted, the first code is not text: kept.
    assert!(matches!(
        classify(encode(Kind::Data, 0, 0, FLAG_ENCRYPTED, [63, 1, 2, 3, 4])),
        Class::MarsChat(_)
    ));
    // Not first: kept (a reserved code, nothing shown).
    let f = frame(encode(Kind::Beacon, 0, 0, 0, [1, 63, 2, 0, 0]));
    let mut t: Text<32> = Text::new();
    render(&f.codes(), false, true, &mut t);
    assert_eq!(t.as_str(), "AB");
}

/// Random valid WSPR messages (type 1).
fn wspr_messages(n: usize, seed: u32) -> Vec<wspr::Packed> {
    let mut x = seed;
    let mut r = |m: u32| {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        x % m
    };
    let al = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    let an = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    (0..n)
        .map(|_| {
            let mut call = String::new();
            // Prefix: one or two characters, then a digit, then 1-3 letters.
            if r(2) == 0 {
                call.push(al[r(26) as usize] as char);
            } else {
                call.push(an[r(36) as usize] as char);
                call.push(al[r(26) as usize] as char);
            }
            call.push((b'0' + r(10) as u8) as char);
            for _ in 0..1 + r(3) {
                call.push(al[r(26) as usize] as char);
            }
            let grid = format!(
                "{}{}{}{}",
                (b'A' + r(18) as u8) as char,
                (b'A' + r(18) as u8) as char,
                r(10),
                r(10)
            );
            let dbm = [0, 3, 7][r(3) as usize] + 10 * r(7) as i8;
            let dbm = dbm.min(60);
            wspr::pack(&call, &grid, dbm).unwrap()
        })
        .collect()
}

#[test]
fn wspr_spots_are_seldom_read_as_marschat() {
    let msgs = wspr_messages(200_000, 99);
    let top = msgs.iter().filter(|p| p.bits() >> 49 == 1).count();
    let taken = msgs
        .iter()
        .filter(|p| crate::frame::is_marschat(p.bits()))
        .count();
    println!(
        "WSPR messages with the first bit set: {top} of {}; taken as MarsChat: {taken} ({:.3}%)",
        msgs.len(),
        taken as f64 * 100.0 / msgs.len() as f64
    );
    // The CRC passes about one in 256 of those with the marker bit.
    let expect = top as f64 / 256.0;
    assert!(
        (taken as f64 - expect).abs() < 5.0 * expect.sqrt() + 5.0,
        "{taken} vs {expect}"
    );
}

#[test]
fn marschat_frames_often_look_like_wspr_to_a_wspr_receiver() {
    // The other way round: what a plain WSPR receiver makes of MarsChat.
    let mut x = 5u32;
    let mut valid = 0;
    let n = 20_000;
    for _ in 0..n {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        let c = [
            (x & 63) as u8,
            (x >> 6 & 63) as u8,
            (x >> 12 & 63) as u8,
            (x >> 18 & 63) as u8,
            (x >> 24 & 63) as u8,
        ];
        let bits = encode(
            Kind::from_bits((x >> 30) as u8),
            (x >> 3) as u8 & 7,
            0,
            0,
            c,
        );
        valid += wspr::unpack(wspr::Packed::from_bits(bits)).is_some() as u32;
    }
    println!("MarsChat frames that unpack as a WSPR type 1 message: {valid} of {n}");
    // So a plain WSPR receiver shows many of them as (nonsense) spots;
    // ours checks for MarsChat first.
    assert!(valid > 0);
}

// ------------------------------------------------------------ text

#[test]
fn letters_digits_space_and_what_is_not_known() {
    let mut t: Text<64> = Text::new();
    render(&[1, 26, 27, 36, 37], false, true, &mut t);
    assert_eq!(t.as_str(), "AZ09 ");
    let mut t: Text<64> = Text::new();
    render(&[38, 59, 60, 61, 8], false, true, &mut t);
    assert_eq!(t.as_str(), "{38}{59}H");
    // Section 7.2's example: escape, phrase 2, padding.
    let mut t: Text<64> = Text::new();
    render(&[62, 2, 0, 0, 0], false, true, &mut t);
    assert_eq!(t.as_str(), "{P2}");
    // Phrase numbers past 15 are ignored; an escape as the last code too.
    let mut t: Text<64> = Text::new();
    render(&[62, 16, 1, 2, 62], false, true, &mut t);
    assert_eq!(t.as_str(), "AB");
    // END stops the fragment.
    let mut t: Text<64> = Text::new();
    render(&[8, 9, 0, 1, 1], false, true, &mut t);
    assert_eq!(t.as_str(), "HI");
}

#[test]
fn cyrillic_letters_follow_the_phonetic_keys() {
    let mut t: Text<64> = Text::new();
    // "ZDRAVEI" typed on the phonetic keyboard: W is В, V is Ж.
    render(&[26, 4, 18, 1, 23], true, true, &mut t);
    assert_eq!(t.as_str(), "ЗДРАВ");
    // Digits and space unchanged; Q and Y.
    let mut t: Text<64> = Text::new();
    render(&[17, 25, 37, 28, 24], true, true, &mut t);
    assert_eq!(t.as_str(), "ЯЪ 1Ь");
    // Without Cyrillic glyphs: the Latin letters.
    let mut t: Text<64> = Text::new();
    render(&[26, 4, 18, 1, 23], true, false, &mut t);
    assert_eq!(t.as_str(), "ZDRAW");
    // The flag clear: Latin whatever the setting.
    let mut t: Text<64> = Text::new();
    render(&[26, 4, 18, 1, 23], false, true, &mut t);
    assert_eq!(t.as_str(), "ZDRAW");
}

#[test]
fn text_is_cut_at_a_character_not_inside_one() {
    let mut t: Text<5> = Text::new();
    render(&[1, 2, 3, 4, 0], true, true, &mut t); // four 2-byte letters
    assert_eq!(t.as_str(), "АБ");
    assert!(t.cut);
}

// ------------------------------------------------------------ messages

#[test]
fn a_message_over_several_slots_comes_together() {
    let mut m = Monitor::new();
    let frames = text_frames(Kind::Beacon, 6, "CQ CQ DE MARS CHAT TEST", 0);
    assert_eq!(frames.len(), 5);
    for (i, &b) in frames.iter().enumerate() {
        hear(&mut m, b, 15_010, 100 + 2 * i as u32);
        let msg = m.message(0).unwrap();
        assert_eq!(msg.done, i == 4);
    }
    assert_eq!(m.len(), 1);
    let msg = m.message(0).unwrap();
    assert_eq!(msg.text.as_str(), "CQ CQ DE MARS CHAT TEST");
    assert!(msg.complete());
    assert_eq!(
        (msg.frames, msg.first_s, msg.last_s),
        (5, 100 * 120, 108 * 120)
    );
    // The next message is a new one.
    for (i, &b) in text_frames(Kind::Beacon, 3, "73", 0).iter().enumerate() {
        hear(&mut m, b, 15_020, 110 + 2 * i as u32);
    }
    assert_eq!(m.len(), 2);
    assert_eq!(m.message(0).unwrap().text.as_str(), "73");
    assert_eq!(
        m.message(1).unwrap().text.as_str(),
        "CQ CQ DE MARS CHAT TEST"
    );
    assert_eq!(m.stations().count(), 1);
}

#[test]
fn a_lost_slot_leaves_a_gap_and_the_rest_still_reads() {
    let mut m = Monitor::new();
    let frames = text_frames(Kind::Beacon, 0, "HELLO WORLD FROM MARS", 0);
    for (i, &b) in frames.iter().enumerate() {
        if i != 2 {
            hear(&mut m, b, 15_000, 10 + 2 * i as u32);
        }
    }
    let msg = m.message(0).unwrap();
    assert_eq!(msg.text.as_str(), format!("HELLO WORL{LOST}M MARS"));
    assert_eq!((msg.lost, msg.done, msg.complete()), (1, true, false));
    // The last fragment lost: the message stays open, then the station's
    // next message starts with the gap of what was missed.
    let mut m = Monitor::new();
    let frames = text_frames(Kind::Beacon, 0, "ONE TWO", 0);
    hear(&mut m, frames[0], 15_000, 10);
    let next = text_frames(Kind::Beacon, 2, "THREE", 0);
    hear(&mut m, next[0], 15_000, 14);
    assert_eq!(
        m.message(0).unwrap().text.as_str(),
        format!("ONE T{LOST}THREE")
    );
}

#[test]
fn repeats_are_shown_once() {
    let mut m = Monitor::new();
    let frames = text_frames(Kind::Data, 1, "GOOD MORNING", 0);
    for (slot, b) in [
        (0, frames[0]),
        (2, frames[0]),
        (4, frames[0]),
        (6, frames[1]),
        (8, frames[2]),
        (10, frames[2]),
    ] {
        hear(&mut m, b, 14_990, slot);
    }
    let msg = m.message(0).unwrap();
    assert_eq!(msg.text.as_str(), "GOOD MORNING");
    assert_eq!((msg.frames, msg.lost), (3, 0));
    assert_eq!(msg.last_s, 10 * 120);
    assert_eq!(m.station(msg.station).unwrap().frames, 6);
}

#[test]
fn two_sides_of_a_chat_on_one_frequency_are_two_stations() {
    let mut m = Monitor::new();
    // The caller in even slots, the other side in odd ones, both near
    // 1500 Hz (a couple of hertz apart, as two radios' errors).
    let a = text_frames(Kind::Data, 0, "HOW ARE YOU", 0);
    let b = text_frames(Kind::Data, 0, "FINE THANKS", 0);
    let mut sa = 0;
    let mut sb = 0;
    for i in 0..3 {
        sa = hear(&mut m, a[i], 15_000 + i as i32, 200 + 2 * i as u32);
        sb = hear(&mut m, b[i], 15_020, 201 + 2 * i as u32);
    }
    assert_ne!(sa, sb);
    let texts: Vec<(u8, &str)> = (0..m.len())
        .map(|i| m.message(i).unwrap())
        .map(|x| (x.station, x.text.as_str()))
        .collect();
    assert!(texts.contains(&(sa, "HOW ARE YOU")), "{texts:?}");
    assert!(texts.contains(&(sb, "FINE THANKS")), "{texts:?}");
    let st = m.station(sa).unwrap();
    assert!(st.chat && st.halves == 1);
    assert_eq!(m.station(sb).unwrap().halves, 2);
}

#[test]
fn a_beacon_in_every_slot_stays_one_station() {
    let mut m = Monitor::new();
    for (i, &b) in text_frames(Kind::Beacon, 4, "BEACON TEXT HERE", 0)
        .iter()
        .enumerate()
    {
        hear(&mut m, b, 15_000, 300 + i as u32);
    }
    assert_eq!(m.stations().count(), 1);
    assert_eq!(m.message(0).unwrap().text.as_str(), "BEACON TEXT HERE");
    assert!(m.message(0).unwrap().complete());
}

#[test]
fn stations_far_apart_in_frequency_are_kept_apart() {
    let mut m = Monitor::new();
    let a = text_frames(Kind::Beacon, 0, "AAAAABBBBB", 0);
    let b = text_frames(Kind::Beacon, 0, "CCCCCDDDDD", 0);
    for i in 0..2 {
        hear(&mut m, a[i], 14_500, 2 * i as u32);
        hear(&mut m, b[i], 15_500, 2 * i as u32);
    }
    let texts: Vec<&str> = (0..m.len())
        .map(|i| m.message(i).unwrap().text.as_str())
        .collect();
    assert!(
        texts.contains(&"AAAAABBBBB") && texts.contains(&"CCCCCDDDDD"),
        "{texts:?}"
    );
}

#[test]
fn silence_ends_a_session_and_the_next_frame_starts_afresh() {
    let mut m = Monitor::new();
    let f = text_frames(Kind::Data, 0, "WAIT FOR ME", 0);
    let s = hear(&mut m, f[0], 15_000, 0);
    m.slot_end(10 * 120);
    assert!(m.station(s).unwrap().active);
    let quiet = SESSION_LOST_S / 120 + 2;
    m.slot_end(quiet * 120);
    assert!(!m.station(s).unwrap().active);
    // Its next frame, even with the next number, is a new message.
    hear(&mut m, f[1], 15_000, quiet + 2);
    assert_eq!(m.len(), 2);
    assert_eq!(m.message(0).unwrap().text.as_str(), "FOR M");
    assert!(!m.message(1).unwrap().done);
}

#[test]
fn a_message_carries_on_across_midnight() {
    let mut m = Monitor::new();
    let f = text_frames(Kind::Beacon, 0, "NEW YEAR", 0);
    hear(&mut m, f[0], 15_000, 718); // 23:56
    hear(&mut m, f[1], 15_000, 0); // 00:00
    assert_eq!(m.len(), 1);
    assert_eq!(m.message(0).unwrap().text.as_str(), "NEW YEAR");
}

#[test]
fn reports_controls_and_encrypted_frames() {
    let mut m = Monitor::new();
    // ACK: -17 dB, dt 1.25 s, drift -1.
    let ack = encode(Kind::Ack, 2, 6, 0, [15, 5, 31, 0, 0]);
    let s = hear(&mut m, ack, 15_000, 0);
    let st = m.station(s).unwrap();
    let r = st.report.unwrap();
    assert_eq!((r.snr_db, r.dt_quarter_s, r.drift), (-17, 5, -1));
    assert_eq!(st.acked, Some(6));
    assert!(m.is_empty(), "an ACK is not a message");
    // PING with its token.
    let tok = 0x00AB_CDEFu32;
    let codes = [
        OP_PING,
        (tok >> 18) as u8 & 63,
        (tok >> 12) as u8 & 63,
        (tok >> 6) as u8 & 63,
        tok as u8 & 63,
    ];
    hear(&mut m, encode(Kind::Ctrl, 3, 0, 0, codes), 15_000, 2);
    let msg = m.message(0).unwrap();
    assert_eq!(
        (msg.what, msg.text.as_str()),
        (What::Control, "PING 11259375")
    );
    // Unknown opcodes are ignored.
    hear(
        &mut m,
        encode(Kind::Ctrl, 4, 0, 0, [9, 0, 0, 0, 0]),
        15_000,
        4,
    );
    assert_eq!(m.len(), 1);
    // Encrypted text is not shown.
    hear(
        &mut m,
        encode(Kind::Data, 5, 0, FLAG_ENCRYPTED, [1, 2, 3, 4, 5]),
        15_000,
        6,
    );
    let msg = m.message(0).unwrap();
    assert_eq!(msg.what, What::Encrypted);
    assert!(msg.text.is_empty());
}

#[test]
fn only_the_newest_messages_are_kept() {
    let mut m = Monitor::new();
    for i in 0..40u32 {
        let t = format!("M{i}");
        hear(
            &mut m,
            text_frames(Kind::Beacon, (i % 8) as u8, &t, 0)[0],
            15_000,
            i,
        );
    }
    assert_eq!(m.len(), crate::monitor::MESSAGES);
    assert_eq!(m.message(0).unwrap().text.as_str(), "M39");
    assert_eq!(
        m.message(crate::monitor::MESSAGES - 1)
            .unwrap()
            .text
            .as_str(),
        "M24"
    );
    assert!(m.message(crate::monitor::MESSAGES).is_none());
}

// ------------------------------------------------------------ over the air

mod air {
    use super::*;
    use wspr::rx::{Receiver, MAX_SPOTS};

    struct Rng(u64);
    impl Rng {
        fn u(&mut self) -> f64 {
            let mut x = self.0;
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            self.0 = x;
            ((x >> 11) as f64 + 0.5) / (1u64 << 53) as f64
        }
        fn gauss(&mut self) -> f64 {
            let (a, b) = (self.u(), self.u());
            (-2.0 * a.ln()).sqrt() * (2.0 * std::f64::consts::PI * b).cos()
        }
    }

    const SLOT: usize = 120 * 12_000;

    /// A slot of 12 kHz audio: noise of 1000 rms and these frames (50
    /// bits, lowest tone Hz, start s, SNR in 2500 Hz) through WSPR's
    /// encoder and a 4-FSK modulator.
    pub fn audio(sigs: &[(u64, f64, f64, f64)], seed: u64) -> Vec<i16> {
        let mut rng = Rng(seed);
        let mut x: Vec<f64> = (0..SLOT).map(|_| 1000.0 * rng.gauss()).collect();
        for &(bits, f0, start, snr) in sigs {
            let sym = wspr::encode(wspr::Packed::from_bits(bits));
            let amp = (2.0 * 1e6 * 2500.0 / 6000.0 * 10f64.powf(snr / 10.0)).sqrt();
            let s0 = (start * 12_000.0) as usize;
            let mut ph = 0.0f64;
            for (i, &t) in sym.iter().enumerate() {
                let f = f0 + t as f64 * 12_000.0 / 8192.0;
                for n in 0..8192 {
                    let k = s0 + i * 8192 + n;
                    if k < SLOT {
                        x[k] += amp * ph.sin();
                    }
                    ph += 2.0 * std::f64::consts::PI * f / 12_000.0;
                }
            }
        }
        x.iter()
            .map(|v| v.clamp(-32767.0, 32767.0) as i16)
            .collect()
    }

    /// What the receiver keeps of a slot: MarsChat frames (bits, Hz, SNR)
    /// and WSPR calls, the way the radio sorts them.
    pub fn receive(audio: Vec<i16>) -> (Vec<(u64, f32, f32)>, Vec<String>) {
        std::thread::Builder::new()
            .stack_size(16 << 20)
            .spawn(move || {
                let mut rx = Box::new(Receiver::new());
                rx.start();
                for c in audio.chunks(1000) {
                    rx.push(c);
                }
                let mut out = [None; MAX_SPOTS];
                let n = rx.finish_raw(
                    |p| crate::frame::is_marschat(p.bits()) || wspr::unpack(p).is_some(),
                    &mut out,
                );
                let mut mc = Vec::new();
                let mut calls = Vec::new();
                for s in out.iter().take(n).flatten() {
                    if crate::frame::is_marschat(s.packed.bits()) {
                        mc.push((s.packed.bits(), s.freq_hz, s.snr_db));
                    } else if let Some(m) = wspr::unpack(s.packed) {
                        calls.push(m.call().to_string());
                    }
                }
                (mc, calls)
            })
            .unwrap()
            .join()
            .unwrap()
    }

    #[test]
    fn a_message_goes_through_the_wspr_receiver_slot_by_slot_beside_a_wspr_spot() {
        let frames = text_frames(Kind::Beacon, 0, "MARS CHAT OVER WSPR", 0);
        let spot = wspr::pack("W1BAW", "FN42", 37).unwrap().bits();
        let mut m = Monitor::new();
        for (i, &b) in frames.iter().enumerate() {
            let (mc, calls) = receive(audio(
                &[(b, 1497.0, 1.0, -22.0), (spot, 1560.0, 1.3, -20.0)],
                40 + i as u64,
            ));
            assert_eq!(calls, ["W1BAW"], "slot {i}");
            assert_eq!(mc.len(), 1, "slot {i}");
            let (bits, hz, snr) = mc[0];
            assert_eq!(bits, b);
            assert!((hz - 1497.0).abs() < 1.0);
            m.heard(
                &frame(bits),
                bits,
                (hz * 10.0) as i32,
                snr as i16,
                0,
                2 * i as u32 * 120,
            );
        }
        let msg = m.message(0).unwrap();
        assert_eq!(msg.text.as_str(), "MARS CHAT OVER WSPR");
        assert!(msg.complete());
    }

    #[test]
    fn noise_alone_gives_no_marschat() {
        for seed in 0..3 {
            let (mc, calls) = receive(audio(&[], 900 + seed));
            assert!(mc.is_empty() && calls.is_empty(), "{mc:?} {calls:?}");
        }
    }

    /// `cargo test --release -p marschat -- --ignored --nocapture sensitivity`
    #[test]
    #[ignore]
    fn sensitivity() {
        let frames = text_frames(
            Kind::Data,
            0,
            "SENSITIVITY TEST FRAMES ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789",
            0,
        );
        for snr in [-20.0, -24.0, -26.0, -27.0, -28.0, -29.0, -30.0] {
            let (mut good, mut wrong) = (0, 0);
            for t in 0..20u64 {
                let b = frames[t as usize % frames.len()];
                let f0 = 1440.0 + t as f64 * 5.3;
                let (mc, _) = receive(audio(&[(b, f0, 0.6 + t as f64 * 0.17, snr)], 1000 + t));
                good += mc.iter().filter(|x| x.0 == b).count();
                wrong += mc.iter().filter(|x| x.0 != b).count();
            }
            println!("{snr} dB: {good} of 20 decoded, {wrong} wrong");
        }
    }
}
