//! G.711 mu-law (ITU-T G.711) against the well-known reference points and a
//! round-trip quantisation check.

use iax2::g711::{decode, decode_sample, encode, encode_sample};

#[test]
fn reference_endpoints() {
    // Silence encodes to 0xFF and decodes back to 0.
    assert_eq!(encode_sample(0), 0xFF);
    assert_eq!(decode_sample(0xFF), 0);
    // The quietest negative code is 0x7F and also decodes to 0.
    assert_eq!(decode_sample(0x7F), 0);
    // The loudest codes decode to the mu-law full-scale magnitudes.
    assert_eq!(decode_sample(0x00), -32124);
    assert_eq!(decode_sample(0x80), 32124);
}

#[test]
fn every_byte_round_trips_through_decode_then_encode() {
    // Decoding then re-encoding every mu-law byte returns the same byte,
    // the one exception being the two codes for zero: mu-law has both a
    // positive zero (0xFF) and a negative zero (0x7F), and both decode to
    // 0, which re-encodes to 0xFF. Every other code is a clean round trip.
    for b in 0u8..=255 {
        let s = decode_sample(b);
        let r = encode_sample(s);
        if s == 0 {
            assert_eq!(r, 0xFF, "a zero sample must encode to 0xFF, not {r:#04x}");
        } else {
            assert_eq!(r, b, "byte {b:#04x} -> {s} -> {r:#04x}");
        }
    }
}

#[test]
fn encode_is_monotonic_in_magnitude() {
    // Larger positive samples never encode to a louder-coded byte than a
    // quieter sample would (the decoded magnitude is non-decreasing as the
    // code's magnitude field grows). Check decode magnitudes increase as
    // the positive code index rises from 0x7F down to 0x00.
    let mut last = -1i32;
    for i in 0..128u8 {
        let code = 0x7F - i; // 0x7F (quiet) .. 0x00 (loud), sign bit 0 side
        let mag = decode_sample(code).unsigned_abs() as i32;
        assert!(mag >= last, "code {code:#04x} magnitude dropped");
        last = mag;
    }
}

#[test]
fn block_encode_decode() {
    let pcm: [i16; 6] = [0, 100, -100, 5000, -5000, 32000];
    let mut ulaw = [0u8; 6];
    assert_eq!(encode(&pcm, &mut ulaw), 6);
    let mut back = [0i16; 6];
    assert_eq!(decode(&ulaw, &mut back), 6);
    // Each sample is within the mu-law quantisation error of the original
    // (coarser for louder samples). Check the coding error stays bounded.
    for (orig, got) in pcm.iter().zip(back.iter()) {
        let err = (*orig as i32 - *got as i32).abs();
        // mu-law step at full scale is a few hundred; allow a generous
        // bound that still catches a broken codec.
        assert!(err <= 512, "{orig} -> {got} (err {err})");
    }
}

#[test]
fn block_helpers_respect_the_shorter_length() {
    let pcm = [1i16, 2, 3, 4];
    let mut ulaw = [0u8; 2];
    assert_eq!(encode(&pcm, &mut ulaw), 2);
    let mut back = [0i16; 10];
    assert_eq!(decode(&ulaw, &mut back), 2);
}
