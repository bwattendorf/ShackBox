//! APRS parsing, checked against aprslib 0.7 (Python) on the same packets.
//! aprslib gives speed in km/h and altitude in meters; these are converted.
mod common;
use aprs::ax25::Frame;
use aprs::parse::{parse, Packet, Position};
use common::frame_from_tnc2;

const KMH_PER_KNOT: f32 = 1.852;

fn pos_of(tnc2: &str) -> (Position, Vec<u8>) {
    let bytes = frame_from_tnc2(tnc2);
    let f = Frame::decode(&bytes).unwrap();
    match parse(&f).unwrap() {
        Packet::Position { pos, comment, .. } => (pos, comment.to_vec()),
        Packet::Object { pos, comment, .. } => (pos, comment.to_vec()),
        p => panic!("not a position: {p:?}"),
    }
}

fn close(a: f64, b: f64, tol: f64) {
    assert!((a - b).abs() <= tol, "{a} vs {b}");
}

#[test]
fn plain_position() {
    let (p, c) = pos_of("N0CALL>APRS,WIDE2-1:!4903.50N/07201.75W-Test 001234");
    close(p.lat, 49.05833333333333, 1e-9);
    close(p.lon, -72.02916666666667, 1e-9);
    assert_eq!((p.symbol_table, p.symbol_code), (b'/', b'-'));
    assert_eq!(c, b"Test 001234");
    assert_eq!(p.course, None);
}

#[test]
fn plain_with_course_speed_altitude() {
    let (p, _) = pos_of("N0CALL>APRS:!4903.50N/07201.75W>088/036/A=001234 moving");
    assert_eq!(p.course, Some(88));
    close((p.speed_knots.unwrap() * KMH_PER_KNOT) as f64, 66.672, 0.01);
    close((p.altitude_ft.unwrap() * 0.3048) as f64, 376.1232, 0.01);
}

#[test]
fn timestamped_weather() {
    let (p, _) = pos_of("N0CALL>APRS:@092345z4903.50N/07201.75W_090/005g010t068");
    close(p.lat, 49.05833333333333, 1e-9);
    assert_eq!(p.symbol_code, b'_');
    assert_eq!(p.course, Some(90));
    close((p.speed_knots.unwrap() * KMH_PER_KNOT) as f64, 9.26, 0.01);
}

#[test]
fn compressed_position() {
    let (p, _) = pos_of("N0CALL>APRS:=/5L!!<*e7>7P[");
    close(p.lat, 49.5, 1e-6);
    close(p.lon, -72.75000393777269, 1e-6);
    assert_eq!(p.symbol_code, b'>');
    assert_eq!(p.course, Some(88));
    close(
        (p.speed_knots.unwrap() * KMH_PER_KNOT) as f64,
        67.1016865366881,
        0.01,
    );
}

/// csT bytes outside base 91 ('!'..='|') are not a course/speed or an
/// altitude: received from anyone over the air, they must give none (they
/// used to be subtracted below '!': garbage in release, a panic with
/// overflow checks).
#[test]
fn compressed_position_with_bad_cst_bytes_gives_no_course_speed_or_altitude() {
    // s below '!' with T saying "altitude" (T - 33 = 16: bits 3-4 = 2)
    let (p, _) = pos_of("N0CALL>APRS:=/5L!!<*e7>S\x101");
    close(p.lat, 49.5, 1e-6);
    assert_eq!((p.altitude_ft, p.course, p.speed_knots), (None, None, None));
    // c below '!' with T saying "altitude"
    let (p, _) = pos_of("N0CALL>APRS:=/5L!!<*e7>\x10S1");
    assert_eq!((p.altitude_ft, p.course, p.speed_knots), (None, None, None));
    // s below '!' with a course/speed T
    let (p, _) = pos_of("N0CALL>APRS:=/5L!!<*e7>7\x10[");
    assert_eq!((p.altitude_ft, p.course, p.speed_knots), (None, None, None));
}

#[test]
fn mic_e_with_altitude() {
    let (p, _) = pos_of("KJ4ERJ-9>TSSP5P,WIDE1-1,WIDE2-1:`c51!f?>/]\"4f}=");
    close(p.lat, 43.50833333333333, 1e-6);
    close(p.lon, -71.42016666666666, 1e-6);
    assert_eq!(p.course, Some(35));
    close(
        (p.speed_knots.unwrap() * KMH_PER_KNOT) as f64,
        105.564,
        0.01,
    );
    close((p.altitude_ft.unwrap() * 0.3048) as f64, 79.0, 0.01);
    assert_eq!((p.symbol_table, p.symbol_code), (b'/', b'>'));
}

#[test]
fn mic_e_spec_example() {
    let (p, _) = pos_of("N0CALL>S32U6T:`(_fn\"Oj/");
    close(p.lat, 33.42733333333334, 1e-6);
    close(p.lon, -12.129, 1e-6);
    assert_eq!(p.course, Some(251));
    close((p.speed_knots.unwrap() * KMH_PER_KNOT) as f64, 37.04, 0.01);
    assert_eq!((p.symbol_table, p.symbol_code), (b'/', b'j'));
}

#[test]
fn object() {
    let bytes = frame_from_tnc2("N0CALL>APRS:;LEADER   *092345z4903.50N/07201.75W>088/036");
    let f = Frame::decode(&bytes).unwrap();
    match parse(&f).unwrap() {
        Packet::Object {
            name, live, pos, ..
        } => {
            assert_eq!(name, b"LEADER");
            assert!(live);
            close(pos.lat, 49.05833333333333, 1e-9);
            assert_eq!(pos.course, Some(88));
        }
        p => panic!("{p:?}"),
    }
}

#[test]
fn message_and_status() {
    let bytes = frame_from_tnc2("N0CALL>APRS::W1BAW-9  :Hello there{42");
    let f = Frame::decode(&bytes).unwrap();
    assert_eq!(
        parse(&f).unwrap(),
        Packet::Message {
            addressee: b"W1BAW-9",
            text: b"Hello there",
            id: Some(b"42")
        }
    );
    let bytes = frame_from_tnc2("N0CALL>APRS:>Net tonight 8pm");
    let f = Frame::decode(&bytes).unwrap();
    assert_eq!(
        parse(&f).unwrap(),
        Packet::Status {
            text: b"Net tonight 8pm"
        }
    );
}

#[test]
fn tnc2_round_trip() {
    let text = "W1BAW-9>APZ705,WIDE1-1,WIDE2-1:=4337.88N/07019.50W-hello";
    let bytes = frame_from_tnc2(text);
    let f = Frame::decode(&bytes).unwrap();
    let mut s = String::new();
    f.write_tnc2(&mut s).unwrap();
    assert_eq!(s, text);
    assert!(f.is_ui());
}

#[test]
fn station_table() {
    use aprs::stations::Table;
    let mut t = Table::new();
    for (i, p) in [
        "W1BAW-9>APRS:!4903.50N/07201.75W-a",
        "K1ABC>APRS:=4337.88N/07019.50W-b",
        "W1BAW-9>APRS:!4904.50N/07201.75W-c",
        "N0CALL>APRS:;LEADER   *092345z4903.50N/07201.75W>",
        "N0CALL>APRS:>status only",
    ]
    .iter()
    .enumerate()
    {
        let b = frame_from_tnc2(p);
        t.heard(&Frame::decode(&b).unwrap(), i as u32);
    }
    assert_eq!(t.len(), 3);
    let me = t.iter().find(|s| s.name() == b"W1BAW-9").unwrap();
    assert_eq!(me.packets, 2);
    assert_eq!(me.heard, 2);
    close(me.pos.lat, 49.075, 1e-9);
    assert!(t.iter().any(|s| s.name() == b"LEADER" && s.is_object));
}

#[test]
fn encode_frame_round_trips_through_decode() {
    use aprs::ax25::{encode_frame, Addr, CmdResp, Fields, Frame};
    let (a, b) = (
        Addr::parse("W1BAW-1").unwrap(),
        Addr::parse("N0CALL").unwrap(),
    );
    let digi = Addr::parse("WIDE1-1*").unwrap();
    let mut buf = [0u8; 100];
    for (cr, control, pid, info) in [
        (CmdResp::Command, 0x3F, None, &b""[..]),
        (CmdResp::Response, 0x73, None, &b""[..]),
        (CmdResp::Command, 0x24, Some(0xF0), &b"hello"[..]),
    ] {
        let digis = [digi];
        let f = Fields {
            dst: &b,
            src: &a,
            digis: &digis,
            cr,
            control,
            pid,
            info,
        };
        let n = encode_frame(&f, &mut buf).unwrap();
        let d = Frame::decode(&buf[..n]).unwrap();
        // Same stations, whatever the C bits.
        assert_eq!((d.dst.call, d.dst.ssid), (b.call, b.ssid));
        assert_eq!((d.src.call, d.src.ssid), (a.call, a.ssid));
        assert_eq!((d.control, d.pid, d.info), (control, pid, info));
        assert_eq!(d.cmd_resp(), Some(cr));
        assert_eq!((d.n_digis, d.digis[0]), (1, digi));
    }
    // Too small a buffer is refused, not truncated.
    let f = Fields {
        dst: &b,
        src: &a,
        digis: &[],
        cr: CmdResp::Command,
        control: 0x3F,
        pid: None,
        info: &[],
    };
    assert!(encode_frame(&f, &mut buf[..10]).is_none());
}
