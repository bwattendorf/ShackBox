//! RTCP SDES / BYE coding (RFC 3550).

use echolink::rtcp::{self, pt, ParseError};

#[test]
fn sdes_cname_round_trips() {
    let mut out = [0u8; 64];
    let n = rtcp::build_sdes_cname(&mut out, 0xDEAD_BEEF, b"Q9ABC").expect("build");
    assert_eq!(n % 4, 0, "padded to a 32-bit boundary");
    // Common header: V=2, SC=1, PT=SDES.
    assert_eq!(out[0], 0x81);
    assert_eq!(out[1], pt::SDES);
    let (h, payload, rest) = rtcp::parse_header(&out[..n]).expect("parse");
    assert_eq!(h.packet_type, pt::SDES);
    assert_eq!(h.count, 1);
    assert!(rest.is_empty());
    assert_eq!(payload.len(), n - 4);

    let mut name = [0u8; 32];
    let m = rtcp::find_cname(&out[..n], &mut name).expect("cname");
    assert_eq!(&name[..m], b"Q9ABC");
}

#[test]
fn cname_found_in_compound_after_rr() {
    // A minimal empty RR (header only) followed by an SDES.
    let mut buf = [0u8; 80];
    // RR: V=2, RC=0, PT=201, length=1 word payload (SSRC of sender).
    buf[0] = 0x80;
    buf[1] = pt::RR;
    buf[2] = 0x00;
    buf[3] = 0x01;
    // 4 bytes of RR payload (the reporter SSRC) already zero.
    let used = 8;
    let n = rtcp::build_sdes_cname(&mut buf[used..], 1, b"Q0TST").expect("build") + used;
    let mut name = [0u8; 16];
    let m = rtcp::find_cname(&buf[..n], &mut name).expect("cname");
    assert_eq!(&name[..m], b"Q0TST");
}

#[test]
fn bye_round_trips_with_reason() {
    let mut out = [0u8; 40];
    let n = rtcp::build_bye(&mut out, 0x11223344, b"73").expect("build");
    assert_eq!(out[1], pt::BYE);
    assert_eq!(n % 4, 0);
    let (h, payload, _rest) = rtcp::parse_header(&out[..n]).expect("parse");
    assert_eq!(h.packet_type, pt::BYE);
    assert_eq!(h.count, 1);
    // payload = SSRC(4) + len(1)+"73"(2), padded.
    assert_eq!(payload[0], 0x11);
    assert_eq!(payload[4], 2);
    assert_eq!(&payload[5..7], b"73");
}

#[test]
fn bye_without_reason() {
    let mut out = [0u8; 16];
    let n = rtcp::build_bye(&mut out, 7, b"").expect("build");
    assert_eq!(n, 8);
    let (h, payload, _r) = rtcp::parse_header(&out[..n]).expect("parse");
    assert_eq!(h.packet_type, pt::BYE);
    assert_eq!(payload.len(), 4);
}

#[test]
fn long_text_and_small_output_are_errors() {
    let long = [b'x'; 256];
    let mut out = [0u8; 300];
    assert_eq!(
        rtcp::build_sdes_cname(&mut out, 1, &long),
        Err(rtcp::BuildError::TextTooLong)
    );
    let mut tiny = [0u8; 4];
    assert_eq!(
        rtcp::build_sdes_cname(&mut tiny, 1, b"Q9ABC"),
        Err(rtcp::BuildError::OutputTooSmall)
    );
}

#[test]
fn header_rejects_bad_version_and_truncation() {
    let mut buf = [0u8; 4];
    buf[0] = 0x40; // version 1
    assert_eq!(rtcp::parse_header(&buf), Err(ParseError::BadVersion));
    // length word claims 4 words but the buffer is short.
    let mut b2 = [0u8; 4];
    b2[0] = 0x80;
    b2[1] = pt::SDES;
    b2[3] = 0x04;
    assert_eq!(rtcp::parse_header(&b2), Err(ParseError::Truncated));
}

#[test]
fn no_cname_returns_none() {
    let mut out = [0u8; 16];
    let n = rtcp::build_bye(&mut out, 1, b"").expect("build");
    let mut name = [0u8; 8];
    assert!(rtcp::find_cname(&out[..n], &mut name).is_none());
}

#[test]
fn no_panic_on_arbitrary_rtcp() {
    let mut x = 0x9E37_79B9u32;
    for _ in 0..5000 {
        x = x.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
        let len = (x as usize) % 48;
        let mut buf = [0u8; 48];
        for b in buf.iter_mut().take(len) {
            x = x.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
            *b = (x >> 24) as u8;
        }
        let _ = rtcp::parse_header(&buf[..len]);
        let mut name = [0u8; 16];
        let _ = rtcp::find_cname(&buf[..len], &mut name);
    }
}
