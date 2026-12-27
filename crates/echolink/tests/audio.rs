//! GSM audio packetisation, including a round trip through the gsm610 codec.

use echolink::audio::{self, FRAME_BYTES};
use echolink::rtp::{self, Header};

#[test]
fn frame_counting() {
    assert_eq!(audio::frame_count(&[0u8; 0]), 0);
    assert_eq!(audio::frame_count(&[0u8; FRAME_BYTES]), 1);
    assert_eq!(audio::frame_count(&[0u8; FRAME_BYTES * 4]), 4);
    // Trailing odd bytes do not count as a frame.
    assert_eq!(audio::frame_count(&[0u8; FRAME_BYTES * 2 + 5]), 2);
    assert!(audio::is_whole(&[0u8; FRAME_BYTES * 4]));
    assert!(!audio::is_whole(&[0u8; FRAME_BYTES * 2 + 1]));
    assert!(!audio::is_whole(&[]));
}

#[test]
fn frame_at_bounds() {
    let payload = [7u8; FRAME_BYTES * 3];
    assert!(audio::frame_at(&payload, 0).is_some());
    assert!(audio::frame_at(&payload, 2).is_some());
    assert!(audio::frame_at(&payload, 3).is_none());
    assert!(audio::frame_at(&payload, usize::MAX).is_none());
}

#[test]
fn pack_round_trip() {
    let a = [0xD1u8; FRAME_BYTES];
    let b = [0xD2u8; FRAME_BYTES];
    let frames = [a, b];
    let mut out = [0u8; 128];
    let n = audio::pack(&mut out, &frames).expect("pack");
    assert_eq!(n, FRAME_BYTES * 2);
    assert_eq!(audio::frame_at(&out[..n], 0), Some(&a));
    assert_eq!(audio::frame_at(&out[..n], 1), Some(&b));
}

#[test]
fn pack_rejects_small_output() {
    let frames = [[0u8; FRAME_BYTES]; 4];
    let mut out = [0u8; 100]; // needs 132
    assert!(out.len() < FRAME_BYTES * 4);
    assert!(audio::pack(&mut out, &frames).is_err());
}

#[test]
fn codec_through_rtp_packet() {
    // Encode four 20 ms frames of a tone, pack into an RTP payload, build
    // and parse the datagram, then decode back — the whole audio path with
    // no network. The decoded signal need not be bit-identical (lossy
    // codec), only present and the right length.
    let mut enc = gsm610::Encoder::new();
    let mut dec = gsm610::Decoder::new();
    let mut frames = [[0u8; FRAME_BYTES]; 4];
    for (k, f) in frames.iter_mut().enumerate() {
        let mut pcm = [0i16; gsm610::FRAME_SAMPLES];
        for (i, s) in pcm.iter_mut().enumerate() {
            let t = (k * gsm610::FRAME_SAMPLES + i) as f64;
            *s = (8000.0 * (2.0 * core::f64::consts::PI * 440.0 * t / 8000.0).sin()) as i16;
        }
        let params = enc.encode(&pcm);
        *f = gsm610::Frame::pack(&params);
    }

    let mut payload = [0u8; FRAME_BYTES * 4];
    let plen = audio::pack(&mut payload, &frames).expect("pack");
    let h = Header::gsm(42, 4 * audio::FRAME_TS, 0xABCD_0001);
    let mut dgram = [0u8; 200];
    let dn = rtp::build(&mut dgram, &h, &payload[..plen]).expect("build");

    let (ph, pp) = rtp::parse(&dgram[..dn]).expect("parse");
    assert_eq!(ph.payload_type, rtp::PT_GSM);
    assert_eq!(audio::frame_count(pp), 4);

    let mut total = 0usize;
    for i in 0..audio::frame_count(pp) {
        let f = audio::frame_at(pp, i).expect("frame");
        let params = gsm610::Frame::unpack(f);
        let pcm = dec.decode(&params);
        total += pcm.len();
    }
    assert_eq!(total, 4 * gsm610::FRAME_SAMPLES);
}
