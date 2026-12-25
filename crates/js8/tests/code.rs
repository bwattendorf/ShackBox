//! The frame code, against JS8Core's known answers and tones.

use js8::code::{self, check, codeword, crc12, failed_checks, payload, payload_of, Frame};
use js8::Submode;

#[path = "common/js8core.rs"]
mod js8core;

#[test]
fn crc12_gives_js8cores_known_answers() {
    // JS8Core tools/decoder_roundtrip_test.cpp, check_crc_known_answers().
    let a = [
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa,
    ];
    let b = [
        0xde, 0xad, 0xbe, 0xef, 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd,
    ];
    assert_eq!(crc12(&a), 0x07e);
    assert_eq!(crc12(&b), 0xa35);
}

fn sub_of(n: u8) -> Submode {
    if n == 0 {
        Submode::Normal
    } else {
        Submode::Fast
    }
}

#[test]
fn every_frame_has_the_tones_js8core_sends() {
    let mut n = 0;
    for case in js8core::FRAMES {
        for &(text, kind, tones) in case.7 {
            let f = Frame::from_text(text.as_bytes(), kind).unwrap();
            assert_eq!(&f.text(), text.as_bytes());
            let t = code::tones(sub_of(case.3), &f);
            let want: Vec<u8> = tones.bytes().map(|c| c - b'0').collect();
            assert_eq!(t.to_vec(), want, "{text} type {kind}");
            n += 1;
        }
    }
    assert!(n > 30, "{n}");
}

/// Every frame JS8Core's unpackers were given reads back to its text, and
/// its codeword passes every check.
#[test]
fn unpacker_frames_survive_the_code() {
    for &(kind, text, _) in js8core::UNPACK {
        let f = Frame::from_text(text.as_bytes(), kind).unwrap();
        assert_eq!(&f.text(), text.as_bytes());
        let cw = codeword(&payload(&f));
        assert_eq!(failed_checks(&cw), 0);
        assert_eq!(check(&payload_of(&cw)), Some(f));
    }
}

#[test]
fn hello_world_frame_matches_js8core_with_the_original_costas() {
    // js8ref tones 3 0 HELLO-WORLD-
    let want = "4256130644517152131105317135270563174256130211625253076403033251576315704256130";
    let f = Frame::from_text(b"HELLO-WORLD-", 3).unwrap();
    let t: String = code::tones(Submode::Normal, &f)
        .iter()
        .map(|d| (b'0' + d) as char)
        .collect();
    assert_eq!(t, want);
}

#[test]
fn codewords_pass_every_check_and_carry_the_payload() {
    let mut seed = 12345u32;
    for _ in 0..200 {
        let mut f = Frame::default();
        for b in f.bits.iter_mut() {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12345);
            *b = (seed >> 16) as u8;
        }
        f.kind = (seed >> 8) as u8 & 7;
        let p = payload(&f);
        let cw = codeword(&p);
        assert_eq!(failed_checks(&cw), 0);
        assert_eq!(payload_of(&cw), p);
        assert_eq!(check(&p), Some(f));
        // One payload bit wrong: the CRC or a check notices.
        let mut bad = cw;
        bad[100] ^= 1;
        assert!(failed_checks(&bad) > 0);
    }
}

#[test]
fn a_wrong_crc_is_refused() {
    let f = Frame::from_text(b"HELLO-WORLD-", 1).unwrap();
    let mut p = payload(&f);
    p[3] ^= 0x10;
    assert_eq!(check(&p), None);
}

#[test]
fn ldpc_corrects_errors_in_soft_bits() {
    let f = Frame::from_text(b"TEST12345678", 2).unwrap();
    let cw = codeword(&payload(&f));
    let mut llr = [0.0f32; 174];
    let mut seed = 99u32;
    for (i, l) in llr.iter_mut().enumerate() {
        seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12345);
        let noise = ((seed >> 16) % 1000) as f32 / 1000.0 - 0.5;
        *l = if cw[i] == 1 { 2.0 } else { -2.0 } + 3.0 * noise;
    }
    // Seven outright wrong bits.
    for i in (0..174).step_by(25) {
        llr[i] = -llr[i];
    }
    let bits = js8::ldpc::decode(&llr, 50).expect("decodes");
    assert_eq!(check(&payload_of(&bits)), Some(f));
}

#[test]
fn ldpc_refuses_the_all_zeros_word() {
    assert_eq!(js8::ldpc::decode(&[-5.0; 174], 20), None);
}
