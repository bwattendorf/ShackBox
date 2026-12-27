//! RTP header coding (RFC 3550 / RFC 3551).

use echolink::rtp::{self, Header, ParseError, FIXED_HEADER_LEN, PT_GSM, VERSION};

#[test]
fn gsm_header_fields() {
    let h = Header::gsm(7, 640, 0x1234_5678);
    assert_eq!(h.version, VERSION);
    assert_eq!(h.payload_type, PT_GSM);
    assert_eq!(h.sequence, 7);
    assert_eq!(h.timestamp, 640);
    assert_eq!(h.ssrc, 0x1234_5678);
    assert!(!h.marker);
    assert_eq!(h.len(), FIXED_HEADER_LEN);
}

#[test]
fn build_then_parse_round_trips() {
    let h = Header::gsm(0xBEEF, 0x0102_0304, 0xA1A2_A3A4);
    let payload = [0xD0u8; 33 * 4];
    let mut out = [0u8; 200];
    let n = rtp::build(&mut out, &h, &payload).expect("build");
    assert_eq!(n, FIXED_HEADER_LEN + payload.len());
    // First two bytes: V=2, no flags; marker clear, PT=3.
    assert_eq!(out[0], 0x80);
    assert_eq!(out[1], 0x03);
    let (ph, pp) = rtp::parse(&out[..n]).expect("parse");
    assert_eq!(ph, h);
    assert_eq!(pp, &payload[..]);
}

#[test]
fn marker_and_padding_round_trip() {
    let mut h = Header::gsm(1, 160, 9);
    h.marker = true;
    h.padding = true;
    let mut out = [0u8; 20];
    let n = rtp::build(&mut out, &h, &[1, 2, 3]).expect("build");
    assert_eq!(out[0] & 0x20, 0x20, "padding bit set");
    assert_eq!(out[1] & 0x80, 0x80, "marker bit set");
    let (ph, pp) = rtp::parse(&out[..n]).expect("parse");
    assert!(ph.marker);
    assert!(ph.padding);
    assert_eq!(pp, &[1, 2, 3]);
}

#[test]
fn parser_is_tolerant_of_any_payload_type() {
    // A non-GSM payload type must still parse (reported as read), not error.
    let mut buf = [0u8; 13];
    buf[0] = 0x80; // V=2
    buf[1] = 0x7F; // PT=127, marker clear
    let (h, p) = rtp::parse(&buf).expect("parse");
    assert_eq!(h.payload_type, 0x7F);
    assert_eq!(p.len(), 1);
}

#[test]
fn csrc_list_is_skipped_into_payload() {
    let mut buf = [0u8; FIXED_HEADER_LEN + 8 + 3];
    buf[0] = 0x82; // V=2, CC=2 -> 8 bytes of CSRC
    buf[1] = PT_GSM;
    let (h, p) = rtp::parse(&buf).expect("parse");
    assert_eq!(h.csrc_count, 2);
    assert_eq!(h.len(), FIXED_HEADER_LEN + 8);
    assert_eq!(p.len(), 3);
}

#[test]
fn rejects_short_and_bad_version() {
    assert_eq!(rtp::parse(&[0u8; 11]), Err(ParseError::TooShort));
    let mut buf = [0u8; 12];
    buf[0] = 0x40; // version 1
    assert_eq!(rtp::parse(&buf), Err(ParseError::BadVersion));
}

#[test]
fn truncated_csrc_is_rejected() {
    let mut buf = [0u8; FIXED_HEADER_LEN]; // claims CC=1 but no room
    buf[0] = 0x81;
    assert_eq!(rtp::parse(&buf), Err(ParseError::Truncated));
}

#[test]
fn build_rejects_small_output() {
    let h = Header::gsm(1, 0, 0);
    let mut out = [0u8; 10];
    assert!(rtp::build(&mut out, &h, &[0; 4]).is_err());
}

#[test]
fn no_panic_on_arbitrary_bytes() {
    // Feed many pseudo-random buffers; parse must never panic.
    let mut x = 0x1234_5678u32;
    for _ in 0..5000 {
        x = x.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
        let len = (x as usize) % 40;
        let mut buf = [0u8; 40];
        for b in buf.iter_mut().take(len) {
            x = x.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
            *b = (x >> 24) as u8;
        }
        let _ = rtp::parse(&buf[..len]);
    }
}
