//! Byte-for-byte known answers for the MQTT 3.1.1 control packets, built
//! by hand from the OASIS Standard's wire-format description (fixed header
//! type/flags, the variable byte integer remaining length, 2-byte string
//! lengths, big-endian integers). See docs/PROVENANCE.md.

use mqtt::packet::{self, Error, Incoming};

fn hex(s: &str) -> Vec<u8> {
    s.split_whitespace()
        .map(|h| u8::from_str_radix(h, 16).unwrap())
        .collect()
}

#[test]
fn connect_bytes() {
    // CONNECT, client id "sbx", keep-alive 60, clean session, no will.
    // 0x10 type, rem len 15; "MQTT", level 4, flags 0x02, keep-alive 0x003C;
    // client id 0x0003 "sbx".
    let mut buf = [0u8; 64];
    let n = packet::connect(&mut buf, "sbx", 60).unwrap();
    assert_eq!(
        &buf[..n],
        &hex("10 0F 00 04 4D 51 54 54 04 02 00 3C 00 03 73 62 78")[..]
    );
}

#[test]
fn connect_empty_id() {
    let mut buf = [0u8; 32];
    let n = packet::connect(&mut buf, "", 0).unwrap();
    assert_eq!(
        &buf[..n],
        &hex("10 0C 00 04 4D 51 54 54 04 02 00 00 00 00")[..]
    );
}

#[test]
fn subscribe_bytes() {
    // SUBSCRIBE, packet id 1, topic "a/b", requested QoS 0.
    // 0x82 (reserved flags 0b0010), rem len 8; id 0x0001; topic 0x0003
    // "a/b"; qos 0x00.
    let mut buf = [0u8; 64];
    let n = packet::subscribe(&mut buf, 1, "a/b").unwrap();
    assert_eq!(&buf[..n], &hex("82 08 00 01 00 03 61 2F 62 00")[..]);
}

#[test]
fn subscribe_rejects_zero_id() {
    let mut buf = [0u8; 64];
    assert_eq!(packet::subscribe(&mut buf, 0, "a/b"), Err(Error::Malformed));
}

#[test]
fn unsubscribe_bytes() {
    let mut buf = [0u8; 64];
    let n = packet::unsubscribe(&mut buf, 1, "a/b").unwrap();
    assert_eq!(&buf[..n], &hex("A2 07 00 01 00 03 61 2F 62")[..]);
}

#[test]
fn publish_bytes() {
    // PUBLISH QoS 0, topic "x/y", payload "hi", retain off.
    let mut buf = [0u8; 64];
    let n = packet::publish(&mut buf, "x/y", b"hi", false).unwrap();
    assert_eq!(&buf[..n], &hex("30 07 00 03 78 2F 79 68 69")[..]);
    // retain on sets bit 0 of the fixed header.
    let n = packet::publish(&mut buf, "x/y", b"hi", true).unwrap();
    assert_eq!(buf[0], 0x31);
    assert_eq!(n, 9);
}

#[test]
fn ping_and_disconnect_bytes() {
    let mut buf = [0u8; 8];
    let n = packet::pingreq(&mut buf).unwrap();
    assert_eq!(&buf[..n], &[0xC0, 0x00]);
    let n = packet::disconnect(&mut buf).unwrap();
    assert_eq!(&buf[..n], &[0xE0, 0x00]);
}

#[test]
fn big_remaining_length_is_two_bytes() {
    // topic "t" (3 bytes on the wire) + 200-byte payload: remaining
    // length 2 + 1 + 200 = 203, which needs two varint bytes 0xCB 0x01.
    let mut buf = [0u8; 300];
    let payload = [0x5A_u8; 200];
    let n = packet::publish(&mut buf, "t", &payload, false).unwrap();
    assert_eq!(buf[0], 0x30);
    assert_eq!(buf[1], 0xCB);
    assert_eq!(buf[2], 0x01);
    assert_eq!(n, 1 + 2 + 2 + 1 + 200);
}

#[test]
fn too_small_buffer_is_refused() {
    let mut buf = [0u8; 4];
    assert_eq!(packet::connect(&mut buf, "sbx", 60), Err(Error::TooSmall));
}

#[test]
fn decode_connack_suback_pingresp() {
    let b = hex("20 02 00 00");
    let (p, n) = packet::decode(&b).unwrap().unwrap();
    assert_eq!(
        p,
        Incoming::ConnAck {
            session_present: false,
            code: 0
        }
    );
    assert_eq!(n, 4);
    let b = hex("20 02 01 00");
    let (p, n) = packet::decode(&b).unwrap().unwrap();
    assert_eq!(
        p,
        Incoming::ConnAck {
            session_present: true,
            code: 0
        }
    );
    assert_eq!(n, 4);
    let b = hex("90 03 00 01 00");
    let (p, _) = packet::decode(&b).unwrap().unwrap();
    assert_eq!(
        p,
        Incoming::SubAck {
            packet_id: 1,
            code: 0
        }
    );
    let b = hex("90 03 00 07 80");
    let (p, _) = packet::decode(&b).unwrap().unwrap();
    assert_eq!(
        p,
        Incoming::SubAck {
            packet_id: 7,
            code: 0x80
        }
    );
    let b = hex("D0 00");
    let (p, n) = packet::decode(&b).unwrap().unwrap();
    assert_eq!(p, Incoming::PingResp);
    assert_eq!(n, 2);
}

#[test]
fn decode_publish() {
    let b = hex("30 07 00 03 78 2F 79 68 69");
    let (p, n) = packet::decode(&b).unwrap().unwrap();
    assert_eq!(
        p,
        Incoming::Publish {
            topic: "x/y",
            payload: b"hi",
            retain: false
        }
    );
    assert_eq!(n, 9);
    // retain bit set, empty payload.
    let b = hex("31 05 00 03 78 2F 79");
    let (p, _) = packet::decode(&b).unwrap().unwrap();
    assert_eq!(
        p,
        Incoming::Publish {
            topic: "x/y",
            payload: b"",
            retain: true
        }
    );
}

#[test]
fn decode_needs_more_bytes() {
    // A whole PUBLISH is 9 bytes; every shorter prefix returns Ok(None).
    let whole = hex("30 07 00 03 78 2F 79 68 69");
    for cut in 0..whole.len() {
        assert_eq!(packet::decode(&whole[..cut]), Ok(None), "cut {cut}");
    }
    // The full buffer plus trailing bytes decodes just the first packet.
    let mut two = whole.clone();
    two.extend_from_slice(&hex("D0 00"));
    let (p, n) = packet::decode(&two).unwrap().unwrap();
    assert!(matches!(p, Incoming::Publish { .. }));
    assert_eq!(n, 9);
    let (p, _) = packet::decode(&two[n..]).unwrap().unwrap();
    assert_eq!(p, Incoming::PingResp);
}

#[test]
fn decode_rejects_qos_and_bad_flags() {
    // PUBLISH with QoS 1 (flags 0b0010) is refused: we only subscribe QoS 0.
    assert_eq!(
        packet::decode(&hex("32 07 00 03 78 2F 79 68 69")),
        Err(Error::Malformed)
    );
    // CONNACK with a reserved-flag nibble set.
    assert_eq!(packet::decode(&hex("21 02 00 00")), Err(Error::Malformed));
    // A packet type a subscriber never receives (CONNECT, type 1).
    assert_eq!(packet::decode(&hex("10 00")), Err(Error::Malformed));
    // CONNACK with the wrong remaining length.
    assert_eq!(
        packet::decode(&hex("20 03 00 00 00")),
        Err(Error::Malformed)
    );
}

#[test]
fn decode_rejects_non_utf8_topic() {
    // topic length 1, byte 0xFF is not valid UTF-8.
    assert_eq!(
        packet::decode(&hex("30 03 00 01 FF")),
        Err(Error::Malformed)
    );
}

#[test]
fn decode_rejects_overlong_varint() {
    // Five continuation bytes: the remaining length runs past four bytes.
    assert_eq!(
        packet::decode(&hex("30 80 80 80 80 01")),
        Err(Error::Malformed)
    );
}
