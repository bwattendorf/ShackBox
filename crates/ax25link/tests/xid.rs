//! Unit tests for the XID parameter codec and the negotiation rules,
//! against the AX.25 v2.2 specification (see docs/PROVENANCE.md). These
//! check our own encode/decode and the negotiation arithmetic; they are not
//! a test against another vendor's station.
use ax25link::xid::{negotiate, XidParams, XID_CONTROL};

#[test]
fn xid_control_is_0xaf() {
    assert_eq!(XID_CONTROL, 0xAF);
}

#[test]
fn a_full_offer_round_trips_through_encode_and_decode() {
    let p = XidParams {
        srej: true,
        rej: true,
        modulo128: true,
        rx_window: 7,
        rx_paclen: 128,
        t1_ms: 4000,
        n2: 10,
    };
    let mut buf = [0u8; 64];
    let n = p.encode(&mut buf).unwrap();
    let back = XidParams::decode(&buf[..n]).unwrap();
    assert_eq!(back, p);
}

#[test]
fn the_information_field_header_and_hdlc_bits_match_the_specification() {
    // Figure 4.6's example value for SREJ+REJ with modulo 128 is 0x86 0xA8
    // 0x02; modulo 8 sets bit 10 instead of bit 11, giving 0xA4 in octet 2.
    let p = XidParams {
        srej: true,
        rej: true,
        modulo128: true,
        rx_window: 7,
        rx_paclen: 256,
        t1_ms: 3000,
        n2: 10,
    };
    let mut buf = [0u8; 64];
    let n = p.encode(&mut buf).unwrap();
    let info = &buf[..n];
    assert_eq!(info[0], 0x82, "FI");
    assert_eq!(info[1], 0x80, "GI");
    // Find the HDLC Optional Functions parameter (PI 3) in the body.
    let body = &info[4..];
    let mut i = 0;
    let mut opt = None;
    while i + 2 <= body.len() {
        let (pi, pl) = (body[i], body[i + 1] as usize);
        if pi == 3 {
            opt = Some(&body[i + 2..i + 2 + pl]);
        }
        i += 2 + pl;
    }
    assert_eq!(opt.unwrap(), &[0x86, 0xA8, 0x02], "SREJ+REJ, modulo 128");

    // Modulo 8 with REJ only: octet1 0x82 (bit 1), octet2 0xA4 (bit 10).
    let p8 = XidParams {
        srej: false,
        rej: true,
        modulo128: false,
        ..p
    };
    let n = p8.encode(&mut buf).unwrap();
    let body = &buf[4..n];
    let mut i = 0;
    while i + 2 <= body.len() {
        let (pi, pl) = (body[i], body[i + 1] as usize);
        if pi == 3 {
            assert_eq!(&body[i + 2..i + 2 + pl], &[0x82, 0xA4, 0x02]);
        }
        i += 2 + pl;
    }
}

#[test]
fn decode_reads_window_i_field_timer_and_retries() {
    let p = XidParams {
        srej: false,
        rej: true,
        modulo128: false,
        rx_window: 3,
        rx_paclen: 64,
        t1_ms: 5000,
        n2: 7,
    };
    let mut buf = [0u8; 64];
    let n = p.encode(&mut buf).unwrap();
    let back = XidParams::decode(&buf[..n]).unwrap();
    assert_eq!(back.rx_window, 3);
    assert_eq!(back.rx_paclen, 64); // 512 bits / 8
    assert_eq!(back.t1_ms, 5000);
    assert_eq!(back.n2, 7);
    assert!(!back.srej);
}

#[test]
fn a_parameter_a_peer_leaves_out_keeps_the_default() {
    // A minimal XID: header plus only a window-size parameter.
    let info = [0x82u8, 0x80, 0x00, 0x03, 8, 1, 5];
    let p = XidParams::decode(&info).unwrap();
    assert_eq!(p.rx_window, 5);
    assert_eq!(p.rx_paclen, XidParams::DEFAULT.rx_paclen);
    assert_eq!(p.t1_ms, XidParams::DEFAULT.t1_ms);
}

#[test]
fn an_unknown_parameter_is_skipped_by_its_length() {
    // PI 99 (unknown) with 2 bytes, then window size.
    let info = [0x82u8, 0x80, 0x00, 0x07, 99, 2, 0xAA, 0xBB, 8, 1, 6];
    let p = XidParams::decode(&info).unwrap();
    assert_eq!(p.rx_window, 6);
}

#[test]
fn a_bad_header_or_a_truncated_group_is_rejected() {
    assert!(XidParams::decode(&[0x00, 0x80, 0, 0]).is_none(), "wrong FI");
    assert!(XidParams::decode(&[0x82, 0x00, 0, 0]).is_none(), "wrong GI");
    assert!(XidParams::decode(&[0x82]).is_none(), "too short");
    // GL claims 10 bytes but only 2 are present.
    assert!(XidParams::decode(&[0x82, 0x80, 0x00, 0x0A, 8, 1]).is_none());
}

#[test]
fn negotiation_takes_the_safer_value_of_each_parameter() {
    let a = XidParams {
        srej: true,
        rej: true,
        modulo128: false,
        rx_window: 7,
        rx_paclen: 128,
        t1_ms: 3000,
        n2: 10,
    };
    let b = XidParams {
        srej: true,
        rej: true,
        modulo128: false,
        rx_window: 4,
        rx_paclen: 64,
        t1_ms: 8000,
        n2: 5,
    };
    let n = negotiate(&a, &b);
    assert!(n.srej, "both offer SREJ");
    assert_eq!(n.tx_window, 4, "smaller receive window");
    assert_eq!(n.tx_paclen, 64, "smaller receive I field");
    assert_eq!(n.t1_ms, 8000, "greater timer");
    assert_eq!(n.n2, 10, "greater retry count");
    // Symmetric: both ends compute the same result.
    assert_eq!(negotiate(&b, &a), n);
}

#[test]
fn srej_is_only_agreed_when_both_offer_it() {
    let yes = XidParams {
        srej: true,
        ..XidParams::DEFAULT
    };
    let no = XidParams {
        srej: false,
        ..XidParams::DEFAULT
    };
    assert!(negotiate(&yes, &yes).srej);
    assert!(!negotiate(&yes, &no).srej);
    assert!(!negotiate(&no, &yes).srej);
}
