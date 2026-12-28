//! Frame and information-element round-trips (RFC 5456 sections 8.1-8.6).

use iax2::frames::{self, control, frametype, iax, FullHeader, Kind, MiniHeader};
use iax2::ie::{self, Element, Elements, Writer};
use iax2::{auth, format, Error, IAX_PROTO_VERSION};

#[test]
fn full_frame_round_trips() {
    let header = FullHeader {
        source_call: 0x1234,
        dest_call: 0x0567,
        retransmit: true,
        timestamp: 0x89AB_CDEF,
        oseqno: 7,
        iseqno: 9,
        frametype: frametype::IAX,
        subclass_power: false,
        subclass: iax::NEW,
    };
    let payload = [0xDE, 0xAD, 0xBE, 0xEF];
    let mut buf = [0u8; 64];
    let n = frames::build_full(&mut buf, &header, &payload).unwrap();
    assert_eq!(n, frames::FULL_HEADER_LEN + 4);
    assert_eq!(frames::classify(&buf[..n]).unwrap(), Kind::Full);
    let (h2, p2) = frames::parse_full(&buf[..n]).unwrap();
    assert_eq!(h2, header);
    assert_eq!(p2, &payload);
    // The F bit is set and the call numbers survive masking.
    assert_eq!(buf[0] & 0x80, 0x80);
    assert_eq!(u16::from_be_bytes([buf[0], buf[1]]) & 0x7FFF, 0x1234);
    // The R bit is set in the destination word.
    assert_eq!(buf[2] & 0x80, 0x80);
}

#[test]
fn subclass_power_is_decoded() {
    let header = FullHeader {
        source_call: 1,
        dest_call: 2,
        retransmit: false,
        timestamp: 0,
        oseqno: 0,
        iseqno: 0,
        frametype: frametype::VOICE,
        subclass_power: true,
        subclass: 2, // 1 << 2 = 4 = ULAW
    };
    let mut buf = [0u8; 16];
    let n = frames::build_full(&mut buf, &header, &[]).unwrap();
    let (h2, _) = frames::parse_full(&buf[..n]).unwrap();
    assert!(h2.subclass_power);
    assert_eq!(h2.subclass_value(), format::ULAW);
    assert_eq!(buf[11] & 0x80, 0x80);
}

#[test]
fn mini_frame_round_trips() {
    let header = MiniHeader {
        source_call: 0x2BCD,
        timestamp: 0x1234,
    };
    let audio = [1u8, 2, 3, 4, 5];
    let mut buf = [0u8; 32];
    let n = frames::build_mini(&mut buf, &header, &audio).unwrap();
    assert_eq!(n, frames::MINI_HEADER_LEN + 5);
    assert_eq!(frames::classify(&buf[..n]).unwrap(), Kind::Mini);
    // Mini frames clear the F bit.
    assert_eq!(buf[0] & 0x80, 0);
    let (h2, a2) = frames::parse_mini(&buf[..n]).unwrap();
    assert_eq!(h2, header);
    assert_eq!(a2, &audio);
}

#[test]
fn classify_tells_the_kinds_apart() {
    // Meta trunk: first 16 bits zero.
    assert_eq!(
        frames::classify(&[0x00, 0x00, 0, 0]).unwrap(),
        Kind::MetaTrunk
    );
    // Meta video: the first 16 bits zero, then the V bit (RFC 5456 8.1.3).
    assert_eq!(frames::classify(&[0, 0, 0x80, 0]).unwrap(), Kind::MetaVideo);
    // Full, from call 0: how a CALLTOKEN comes.
    assert_eq!(frames::classify(&[0x80, 0x00, 0, 0]).unwrap(), Kind::Full);
    // Full: F set, nonzero call.
    assert_eq!(frames::classify(&[0x80, 0x01, 0, 0]).unwrap(), Kind::Full);
    // Mini: F clear, nonzero call.
    assert_eq!(frames::classify(&[0x00, 0x01, 0, 0]).unwrap(), Kind::Mini);
    // Too short.
    assert_eq!(frames::classify(&[0x80]), Err(Error::TooShort));
}

#[test]
fn parse_rejects_short_and_wrong_kind() {
    assert_eq!(frames::parse_full(&[0x80, 1, 2]), Err(Error::TooShort));
    // A mini datagram parsed as a full frame is unsupported.
    let mini = [0x00u8, 0x01, 0, 0, 9, 9, 9, 9, 9, 9, 9, 9];
    assert_eq!(frames::parse_full(&mini), Err(Error::Unsupported));
}

#[test]
fn build_rejects_bad_call_number_and_small_buffer() {
    let h = FullHeader {
        source_call: 0xFFFF, // over 15 bits
        dest_call: 0,
        retransmit: false,
        timestamp: 0,
        oseqno: 0,
        iseqno: 0,
        frametype: frametype::IAX,
        subclass: iax::NEW,
        subclass_power: false,
    };
    let mut buf = [0u8; 64];
    assert_eq!(frames::build_full(&mut buf, &h, &[]), Err(Error::Overflow));
    let h2 = FullHeader {
        source_call: 1,
        ..h
    };
    let mut tiny = [0u8; 4];
    assert_eq!(
        frames::build_full(&mut tiny, &h2, &[]),
        Err(Error::Overflow)
    );
}

#[test]
fn ies_round_trip() {
    let mut buf = [0u8; 128];
    let mut w = Writer::new(&mut buf);
    w.put_u16(ie::id::VERSION, IAX_PROTO_VERSION).unwrap();
    w.put_u32(ie::id::CAPABILITY, format::ULAW | format::GSM)
        .unwrap();
    w.put(ie::id::USERNAME, b"W1BAW").unwrap();
    w.put_u16(ie::id::AUTHMETHODS, auth::MD5).unwrap();
    w.put_empty(ie::id::IAX_UNKNOWN).unwrap();
    let len = w.len();

    let mut seen_version = false;
    let mut seen_cap = None;
    let mut seen_user = None;
    let mut seen_empty = false;
    for el in Elements::new(&buf[..len]) {
        let el: Element = el.unwrap();
        match el.kind {
            x if x == ie::id::VERSION => {
                seen_version = true;
                assert_eq!(el.as_u16(), Some(IAX_PROTO_VERSION));
            }
            x if x == ie::id::CAPABILITY => seen_cap = el.as_u32(),
            x if x == ie::id::USERNAME => seen_user = Some(el.data.to_vec()),
            x if x == ie::id::AUTHMETHODS => assert_eq!(el.as_u16(), Some(auth::MD5)),
            x if x == ie::id::IAX_UNKNOWN => {
                seen_empty = true;
                assert!(el.data.is_empty());
            }
            other => panic!("unexpected IE {other}"),
        }
    }
    assert!(seen_version && seen_empty);
    assert_eq!(seen_cap, Some(format::ULAW | format::GSM));
    assert_eq!(seen_user.as_deref(), Some(&b"W1BAW"[..]));
}

#[test]
fn ie_find_works() {
    let mut buf = [0u8; 64];
    let mut w = Writer::new(&mut buf);
    w.put(ie::id::CALLED_NUMBER, b"2001").unwrap();
    w.put(ie::id::CHALLENGE, b"12345").unwrap();
    let len = w.len();
    let ch = Elements::find(&buf[..len], ie::id::CHALLENGE)
        .unwrap()
        .unwrap();
    assert_eq!(ch.data, b"12345");
    assert!(Elements::find(&buf[..len], ie::id::PASSWORD)
        .unwrap()
        .is_none());
}

#[test]
fn truncated_ie_is_an_error_not_a_panic() {
    // Type byte + length 10, but only 2 data bytes present.
    let bad = [ie::id::USERNAME, 10, b'a', b'b'];
    let mut it = Elements::new(&bad);
    assert_eq!(it.next(), Some(Err(Error::TruncatedIe)));
    assert_eq!(it.next(), None);
    assert_eq!(
        Elements::find(&bad, ie::id::USERNAME),
        Err(Error::TruncatedIe)
    );
}

#[test]
fn ie_writer_reports_overflow_without_partial_write() {
    let mut buf = [0u8; 4];
    let mut w = Writer::new(&mut buf);
    w.put(ie::id::USERNAME, b"ab").unwrap(); // 4 bytes exactly
    assert_eq!(w.len(), 4);
    // No room for another element: refused, nothing changed.
    assert_eq!(w.put_empty(ie::id::VERSION), Err(Error::Overflow));
    assert_eq!(w.len(), 4);
    // Data over 255 bytes is refused.
    let big = [0u8; 300];
    let mut buf2 = [0u8; 512];
    let mut w2 = Writer::new(&mut buf2);
    assert_eq!(w2.put(ie::id::CAUSE, &big), Err(Error::Overflow));
}

#[test]
fn control_answer_frame_builds() {
    let h = FullHeader {
        source_call: 5,
        dest_call: 6,
        retransmit: false,
        timestamp: 100,
        oseqno: 1,
        iseqno: 1,
        frametype: frametype::CONTROL,
        subclass_power: false,
        subclass: control::ANSWER,
    };
    let mut buf = [0u8; 16];
    let n = frames::build_full(&mut buf, &h, &[]).unwrap();
    let (h2, p2) = frames::parse_full(&buf[..n]).unwrap();
    assert_eq!(h2.frametype, frametype::CONTROL);
    assert_eq!(h2.subclass, control::ANSWER);
    assert!(p2.is_empty());
}
