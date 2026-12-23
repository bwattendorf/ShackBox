//! Line parser tests. All callsigns are made up (W1BAW is Bruce's own);
//! the lines are hand-written in the DXSpider/AR-Cluster shapes.

use dxcluster::line::{parse_line, Line};
use dxcluster::mode::ModeClass;

fn spot(line: &str) -> dxcluster::line::Spot {
    match parse_line(line.as_bytes()) {
        Line::Spot(s) => s,
        other => panic!("expected a spot, got {other:?} for {line:?}"),
    }
}

#[test]
fn plain_spot() {
    let s = spot("DX de K1ABC:     14074.0  W1XYZ        FT8 -12 dB          2359Z");
    assert_eq!(s.spotter.as_bytes(), b"K1ABC");
    assert_eq!(s.dx.as_bytes(), b"W1XYZ");
    assert_eq!(s.freq_hz, 14_074_000);
    assert_eq!(s.mode, ModeClass::Ft8);
    assert_eq!(s.utc_min, 23 * 60 + 59);
    assert_eq!(s.comment.as_bytes(), b"FT8 -12 dB");
    assert_eq!(s.band.map(dxcluster::band::name), Some("20M"));
}

#[test]
fn fractional_khz_to_hz() {
    assert_eq!(spot("DX de K1ABC: 7001.5 W1XYZ CW").freq_hz, 7_001_500);
    assert_eq!(spot("DX de K1ABC: 10136.25 W1XYZ").freq_hz, 10_136_250);
    assert_eq!(spot("DX de K1ABC: 144174.0 W1XYZ FT8").freq_hz, 144_174_000);
    assert_eq!(spot("DX de K1ABC: 18100 W1XYZ").freq_hz, 18_100_000);
    // Only three fractional digits are kept.
    assert_eq!(spot("DX de K1ABC: 14000.1239 W1XYZ").freq_hz, 14_000_123);
}

#[test]
fn spotter_with_node_suffix() {
    let s = spot("DX de K1ABC-#:  21025.0  DL1XYZ  up 2");
    assert_eq!(s.spotter.as_bytes(), b"K1ABC-#");
    assert_eq!(s.dx.as_bytes(), b"DL1XYZ");
    assert_eq!(s.comment.as_bytes(), b"up 2");
    assert_eq!(s.utc_min, -1);
}

#[test]
fn mode_from_comment_words() {
    assert_eq!(spot("DX de K1ABC: 7030.0 W1XYZ RTTY").mode, ModeClass::Rtty);
    assert_eq!(
        spot("DX de K1ABC: 14230.0 W1XYZ SSTV").mode,
        ModeClass::Digi
    );
    assert_eq!(
        spot("DX de K1ABC: 14070.0 W1XYZ PSK31").mode,
        ModeClass::Psk
    );
    assert_eq!(
        spot("DX de K1ABC: 7200.0 W1XYZ LSB 59").mode,
        ModeClass::Phone
    );
    assert_eq!(spot("DX de K1ABC: 7025.0 W1XYZ cw").mode, ModeClass::Cw);
    assert_eq!(
        spot("DX de K1ABC: 7025.0 W1XYZ loud").mode,
        ModeClass::Unknown
    );
}

#[test]
fn crlf_and_leading_space_trimmed() {
    let s = spot("   DX de K1ABC: 3573.0 VK3XYZ FT8\r\n");
    assert_eq!(s.dx.as_bytes(), b"VK3XYZ");
    assert_eq!(s.freq_hz, 3_573_000);
}

#[test]
fn wwv_line() {
    match parse_line(b"WWV de AE5E <18>:   SFI=90, A=4, K=1, No Storms -> No Storms") {
        Line::Wwv(s) => {
            assert_eq!(s.sfi, 90);
            assert_eq!(s.a, 4);
            assert_eq!(s.k, 1);
            assert_eq!(s.r, -1);
            assert_eq!(s.utc_hour, 18);
        }
        other => panic!("expected WWV, got {other:?}"),
    }
}

#[test]
fn wcy_line_has_r_and_does_not_confuse_expk() {
    match parse_line(b"WCY de DK0WCY-1 <10> : K=2 expK=0 A=7 R=12 SFI=74 SA=qui GMF=qui Au=no") {
        Line::Wcy(s) => {
            assert_eq!(s.k, 2);
            assert_eq!(s.a, 7);
            assert_eq!(s.r, 12);
            assert_eq!(s.sfi, 74);
            assert_eq!(s.utc_hour, 10);
        }
        other => panic!("expected WCY, got {other:?}"),
    }
}

#[test]
fn announcement() {
    match parse_line(b"To ALL de W1BAW: Net on 3.925 at 0100Z") {
        Line::Announce(a) => {
            assert_eq!(a.from.as_bytes(), b"W1BAW");
            assert_eq!(a.text.as_bytes(), b"Net on 3.925 at 0100Z");
        }
        other => panic!("expected announcement, got {other:?}"),
    }
    match parse_line(b"To LOCAL de K1ABC-1:  coffee break") {
        Line::Announce(a) => {
            assert_eq!(a.from.as_bytes(), b"K1ABC-1");
            assert_eq!(a.text.as_bytes(), b"coffee break");
        }
        other => panic!("expected announcement, got {other:?}"),
    }
}

#[test]
fn login_prompts_and_chatter_ignored() {
    for s in [
        "",
        "   \r\n",
        "login: ",
        "Please enter your call:",
        "Hello Bruce, this is the cluster",
        "cluster de K1TTT-1 (14-Dec-2026 2359Z)",
        ">",
        "K1ABC de W1BAW: nice sig om",
        "DX de",
        "DX de K1ABC",
        "DX de K1ABC without a colon 14074 W1XYZ",
        "DX de : 14074.0 W1XYZ",         // empty spotter
        "DX de K1ABC: notanumber W1XYZ", // bad freq
        "DX de K1ABC: 14074.0",          // no dx call
        "WWV de",
        "To ALL de K1ABC no colon here",
    ] {
        assert_eq!(
            parse_line(s.as_bytes()),
            Line::Ignore,
            "should ignore {s:?}"
        );
    }
}

#[test]
fn truncated_spots_do_not_panic() {
    let full = "DX de K1ABC:     14074.0  W1XYZ        FT8 -12 dB          2359Z";
    for n in 0..=full.len() {
        // Every prefix of a real line parses to *something* without panic.
        let _ = parse_line(full.as_bytes().get(..n).unwrap());
    }
}

#[test]
fn absurd_frequency_rejected() {
    // 9 999 999 999 kHz would overflow a u32 of Hz.
    assert_eq!(parse_line(b"DX de K1ABC: 9999999999 W1XYZ"), Line::Ignore);
}
