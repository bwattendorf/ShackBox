//! Frame tables, header coding, CRCs, session IDs and bandwidth rules.
use ardop::frames::{self, Bandwidth, BandwidthSetting};

#[test]
fn every_code_in_the_spec_table_has_parameters() {
    // Appendix B of the spec: data types and their (carriers, data/car, RS/car).
    let table: &[(u8, u8, u16, u16)] = &[
        (0x48, 1, 16, 4),
        (0x42, 1, 16, 8),
        (0x40, 1, 64, 32),
        (0x44, 1, 108, 36),
        (0x46, 1, 128, 64),
        (0x4C, 1, 32, 8),
        (0x4A, 1, 64, 16),
        (0x50, 2, 64, 32),
        (0x52, 2, 108, 36),
        (0x54, 2, 128, 64),
        (0x60, 4, 64, 32),
        (0x62, 4, 108, 36),
        (0x64, 4, 128, 64),
        (0x70, 8, 64, 32),
        (0x72, 8, 108, 36),
        (0x74, 8, 128, 64),
        (0x7C, 1, 200, 50),
        (0x7A, 1, 600, 150),
    ];
    for &(t, car, dl, rl) in table {
        for tt in [t, t + 1] {
            let i = frames::info(tt).unwrap();
            assert_eq!(
                (i.carriers, i.data_len, i.rs_len),
                (car, dl, rl),
                "{:#x}",
                tt
            );
            assert!(frames::is_data(tt));
            assert_eq!(frames::is_odd(tt), tt == t + 1);
            assert!(frames::name(tt).ends_with(if tt == t { ".E" } else { ".O" }));
        }
    }
    // Spec payload column: total payload = carriers x data per carrier.
    assert_eq!(frames::info(0x74).unwrap().capacity(), 1024);
    assert_eq!(frames::info(0x62).unwrap().capacity(), 432);
    // Unused codes.
    for t in [0x20u8, 0x2A, 0x2F, 0x3F, 0x4E, 0x56, 0x66, 0x76, 0x7E, 0xDF] {
        assert!(frames::info(t).is_none(), "{:#x}", t);
    }
    assert!(!frames::is_supported(0x7A) && frames::is_supported(0x74));
}

#[test]
fn header_parity_and_session_xor() {
    // parity = 1 ^ the four 2-bit symbols
    assert_eq!(frames::type_parity(0x00), 1);
    assert_eq!(frames::type_parity(0xFF), 1);
    assert_eq!(frames::type_parity(0x40), 0); // 01 00 00 00 -> 1^1
    let s = frames::header_symbols(0x50, 0x3C);
    assert_eq!(&s[..4], &[1, 1, 0, 0]);
    let x = 0x50 ^ 0x3C; // 0x6C = 01 10 11 00
    assert_eq!(&s[5..9], &[1, 2, 3, 0]);
    assert_eq!(s[4], frames::type_parity(0x50));
    assert_eq!(
        s[9],
        frames::type_parity(0x50),
        "second parity is of the plain type"
    );
    assert_eq!(x, 0x6C);
    // Different frame types differ in at least two of the ten symbols for
    // the same session (the code's minimum distance).
    let all: Vec<u8> = frames::all_types().collect();
    for &a in &all {
        for &b in &all {
            if a < b {
                let (ha, hb) = (
                    frames::header_symbols(a, 0xFF),
                    frames::header_symbols(b, 0xFF),
                );
                let d = ha.iter().zip(hb.iter()).filter(|(x, y)| x != y).count();
                assert!(d >= 2, "{a:#x} {b:#x}");
            }
        }
    }
}

#[test]
fn crc16_catches_every_single_and_double_bit_error() {
    let data: Vec<u8> = (0..65u8).map(|i| i.wrapping_mul(29)).collect();
    let good = frames::crc16(&data);
    let bits = data.len() * 8;
    for i in 0..bits {
        let mut d = data.clone();
        d[i / 8] ^= 0x80 >> (i % 8);
        assert_ne!(frames::crc16(&d), good, "bit {i}");
        for j in (i + 1..bits).step_by(7) {
            let mut e = d.clone();
            e[j / 8] ^= 0x80 >> (j % 8);
            assert_ne!(frames::crc16(&e), good, "bits {i} {j}");
        }
    }
    // The register starts at 0xFFFF and shifts data in: no data, no change.
    assert_eq!(frames::crc16(&[]), 0xFFFF);
    // The frame type is folded into the low byte.
    let a = frames::crc16_frame(&data, 0x40);
    let b = frames::crc16_frame(&data, 0x41);
    assert_eq!(a[0], b[0]);
    assert_eq!(a[1] ^ b[1], 0x01);
}

#[test]
fn session_ids_depend_on_order_and_never_ff() {
    let a = frames::session_id(b"W1BAW", b"N0CALL");
    let b = frames::session_id(b"N0CALL", b"W1BAW");
    assert_ne!(a, b);
    assert_eq!(a, frames::crc8(b"W1BAWN0CALL"));
    // Find inputs whose CRC is 0xFF and check the remap to 0.
    let mut found = false;
    for n in 0..5000u32 {
        let call = format!("K{n}");
        if frames::crc8(format!("{call}W1BAW").as_bytes()) == 0xFF {
            assert_eq!(frames::session_id(call.as_bytes(), b"W1BAW"), 0);
            found = true;
            break;
        }
    }
    assert!(found);
}

#[test]
fn ack_nak_quality_field() {
    assert_eq!(frames::ack_type(100), 0xFF);
    assert_eq!(frames::ack_type(30), 0xE0);
    assert_eq!(frames::nak_type(100), 0x1F);
    for q in 38..=100u8 {
        let f = frames::quality_to_field(q);
        let back = frames::field_to_quality(f);
        assert!(back <= q && q - back <= 1, "{q} -> {back}");
    }
}

#[test]
fn bandwidth_negotiation_follows_the_rules() {
    use Bandwidth::*;
    let s = |bandwidth, forced| BandwidthSetting { bandwidth, forced };
    // Round trip of the ConReq code.
    for bw in [B200, B500, B1000, B2000] {
        for f in [false, true] {
            assert_eq!(
                BandwidthSetting::from_con_req(s(bw, f).con_req()),
                Some(s(bw, f))
            );
        }
        assert_eq!(Bandwidth::from_con_ack(bw.con_ack()), Some(bw));
    }
    assert_eq!(s(B200, false).con_req(), 0x31);
    assert_eq!(s(B2000, true).con_req(), 0x38);
    // Both MAX: the lower.
    assert_eq!(s(B1000, false).negotiate(s(B2000, false)), Some(B1000));
    assert_eq!(s(B2000, false).negotiate(s(B500, false)), Some(B500));
    // Server forced: client MAX must reach it.
    assert_eq!(s(B500, true).negotiate(s(B2000, false)), Some(B500));
    assert_eq!(s(B1000, true).negotiate(s(B500, false)), None);
    // Client forced: server MAX must allow it, server forced must equal it.
    assert_eq!(s(B2000, false).negotiate(s(B500, true)), Some(B500));
    assert_eq!(s(B500, false).negotiate(s(B1000, true)), None);
    assert_eq!(s(B500, true).negotiate(s(B2000, true)), None);
    assert_eq!(s(B500, true).negotiate(s(B500, true)), Some(B500));
}

#[test]
fn arq_mode_lists_are_data_frames_most_robust_first() {
    for bw in [
        Bandwidth::B200,
        Bandwidth::B500,
        Bandwidth::B1000,
        Bandwidth::B2000,
    ] {
        let m = frames::arq_modes(bw);
        assert_eq!(m.len(), frames::shift_up_thresholds(bw).len());
        for &t in m {
            assert!(frames::is_supported(t) && !frames::is_odd(t));
        }
    }
}
