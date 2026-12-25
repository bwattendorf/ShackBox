//! The message layer against JS8Core: the frames it builds for a text, and
//! what its unpackers read from them.
//!
//! Frames that hold JSC text need the dictionary file; those checks are in
//! the `#[ignore]`d tests at the end, which read it from `JS8_JSC` (write it
//! with `cargo run -p js8jsc -- JS8Core/src/protocol/jsc_map.cpp.inc FILE`).

use js8::code::Frame;
use js8::jsc::Dict;
use js8::message::{build_frames, render, unpack, unpack_nodict, Message, Outgoing};
use js8::text::Text;
use js8::varicode as vc;
use js8::Submode;

#[path = "common/js8core.rs"]
mod js8core;

fn sub_of(n: u8) -> Submode {
    match n {
        0 => Submode::Normal,
        4 => Submode::Slow,
        _ => Submode::Fast,
    }
}

fn snr(n: i32) -> String {
    let mut t: Text<8> = Text::new();
    vc::format_snr(n, &mut t);
    t.as_str().to_string()
}

/// Our reading of a frame, written as JS8Core's unpackers print theirs
/// (`tools/js8ref unpack`), for the parts that need no dictionary.
fn check_unpack(kind: u8, text: &str, js: &str, m: Option<Message>) {
    let lines: Vec<Vec<&str>> = js.lines().map(|l| l.split('|').collect()).collect();
    let get = |name: &str| {
        lines
            .iter()
            .find(|l| l[0] == name)
            .cloned()
            .unwrap_or_default()
    };
    let ctx = format!("{text} type {kind}: {m:?}");
    if kind & 4 != 0 {
        assert!(!get("fast")[1].is_empty());
        assert_eq!(m, Some(Message::NeedsDict), "{ctx}");
        return;
    }
    let data = get("data");
    if !data[1].is_empty() {
        match m {
            Some(Message::Text {
                text: t,
                jsc: false,
            }) => assert_eq!(t.as_str(), data[1], "{ctx}"),
            Some(Message::NeedsDict) => {}
            _ => panic!("{ctx}: JS8Core reads data {:?}", data[1]),
        }
        return;
    }
    let hb = get("hb");
    if hb[1].parse::<usize>().unwrap() >= 2 {
        let Some(Message::Heartbeat {
            call,
            grid,
            cq,
            num,
        }) = m
        else {
            panic!("{ctx}");
        };
        assert_eq!(call.as_str(), hb[4], "{ctx}");
        assert_eq!(cq, hb[2] == "1", "{ctx}");
        assert_eq!(num.to_string(), hb[3], "{ctx}");
        let g = grid
            .map(|g| String::from_utf8(g.to_vec()).unwrap())
            .unwrap_or_default();
        assert_eq!(g, hb[6], "{ctx}");
        return;
    }
    let cp = get("compound");
    if cp[1].parse::<usize>().unwrap() >= 2 {
        let Some(Message::Compound {
            call,
            grid,
            cmd,
            report,
            directed,
        }) = m
        else {
            panic!("{ctx}");
        };
        assert_eq!(call.as_str(), cp[4], "{ctx}");
        assert_eq!(directed, cp[2] == "2", "{ctx}");
        if let Some(g) = grid {
            assert_eq!(
                format!(" {}", String::from_utf8(g.to_vec()).unwrap()),
                cp[6],
                "{ctx}"
            );
        }
        if let Some(c) = cmd {
            assert_eq!(vc::command_name(c as i8).unwrap(), cp[6], "{ctx}");
        }
        if let Some(r) = report {
            assert_eq!(snr(r as i32), cp[7], "{ctx}");
        }
        assert_eq!(
            cp.len(),
            6 + grid.is_some() as usize + cmd.is_some() as usize + report.is_some() as usize,
            "{ctx}"
        );
        return;
    }
    let dm = get("directed");
    let Some(Message::Directed { from, to, cmd, num }) = m else {
        panic!("{ctx}");
    };
    assert_eq!(from.as_str(), dm[2], "{ctx}");
    assert_eq!(to.as_str(), dm[3], "{ctx}");
    assert_eq!(vc::command_name(cmd as i8).unwrap_or(""), dm[4], "{ctx}");
    if let Some(n) = num {
        let want = if vc::is_snr_command(cmd as i8) {
            snr(n as i32)
        } else {
            n.to_string()
        };
        assert_eq!(want, dm[5], "{ctx}");
    } else {
        assert_eq!(dm.len(), 5, "{ctx}");
    }
}

#[test]
fn frames_read_as_js8core_reads_them() {
    for &(kind, text, js) in js8core::UNPACK {
        let f = Frame::from_text(text.as_bytes(), kind).unwrap();
        check_unpack(kind, text, js, unpack_nodict(&f));
    }
}

/// Frames we build for a case, as (text, type).
fn ours(case: &js8core::Case, dict: Option<&mut Dict<&[u8]>>) -> Option<Vec<(String, u8)>> {
    let mut out = [Frame::default(); 16];
    let msg = Outgoing {
        mycall: case.0.as_bytes(),
        mygrid: case.1.as_bytes(),
        selected: case.2.as_bytes(),
        text: case.6.as_bytes(),
        force_identify: case.4,
        force_data: case.5,
        sub: sub_of(case.3),
    };
    let n = build_frames(&msg, dict, &mut out)?;
    Some(
        out[..n]
            .iter()
            .map(|f| (String::from_utf8(f.text().to_vec()).unwrap(), f.kind))
            .collect(),
    )
}

fn theirs(case: &js8core::Case) -> Vec<(String, u8)> {
    case.7.iter().map(|f| (f.0.to_string(), f.1)).collect()
}

#[test]
fn commands_heartbeats_and_compound_calls_build_js8cores_frames() {
    let mut n = 0;
    for case in js8core::FRAMES {
        // Only messages with no text frames: those need the dictionary.
        if case
            .7
            .iter()
            .any(|f| Frame::from_text(f.0.as_bytes(), f.1).unwrap().bit(0) || f.1 & 4 != 0)
        {
            continue;
        }
        assert_eq!(ours(case, None), Some(theirs(case)), "{:?}", case.6);
        n += 1;
    }
    assert!(n >= 12, "{n}");
}

#[test]
fn rendered_messages_read_naturally() {
    let f = Frame::from_text(b"VocUvMCmZHaN", 3).unwrap();
    let mut t: Text<64> = Text::new();
    render(&unpack_nodict(&f).unwrap(), &mut t);
    assert_eq!(t.as_str(), "W1BAW: 3XA1BC SNR -08");
    let f = Frame::from_text(b"3zM0t15kPap0", 3).unwrap();
    t.clear();
    render(&unpack_nodict(&f).unwrap(), &mut t);
    assert_eq!(t.as_str(), "W1BAW: @ALLCALL CQ CQ CQ HM50");
}

#[test]
fn unencodable_text_builds_nothing_and_does_not_loop() {
    let mut out = [Frame::default(); 8];
    let msg = Outgoing {
        mycall: b"W1BAW",
        mygrid: b"HM50",
        selected: b"",
        text: "caf\u{e9}".as_bytes(),
        force_identify: false,
        force_data: true,
        sub: Submode::Normal,
    };
    let n = build_frames::<&[u8]>(&msg, None, &mut out);
    assert_eq!(n, None);
}

#[test]
fn callsigns_and_grids_pack_and_come_back() {
    for call in [
        "W1BAW", "QA1BC", "K1A", "2E0ABC", "W1BAW/P", "@ALLCALL", "@JS8NET",
    ] {
        let mut port = false;
        let p = vc::pack_callsign(call.as_bytes(), &mut port);
        assert_ne!(p, 0, "{call}");
        let back = vc::unpack_callsign(p, port);
        let want = call.replacen("QA", "3XA", 1);
        assert_eq!(back.as_str(), want, "{call}");
    }
    for g in ["HM50", "CK00", "AA00", "RR99", "JJ55"] {
        let v = vc::pack_grid(g.as_bytes());
        assert_eq!(
            vc::unpack_grid(v).map(|b| String::from_utf8(b.to_vec()).unwrap()),
            Some(g.to_string())
        );
    }
    for c in ["W1BAW/QB", "QA1BC/MM", "VK9/W1BAW"] {
        let v = vc::pack_alphanumeric50(c.as_bytes());
        assert_eq!(vc::unpack_alphanumeric50(v).as_str(), c);
    }
}

#[test]
fn checksums_are_the_standard_crcs() {
    // The catalogued check values of CRC-16/KERMIT and CRC-32/BZIP2.
    assert_eq!(vc::crc16_kermit(b"123456789"), 0x2189);
    assert_eq!(vc::crc32_bzip2(b"123456789"), 0xFC89_1918);
    // JS8Core appends " 2ZE" to "TEST" after a MSG (the vector above).
    assert_eq!(&vc::checksum16(b"HELLO WORLD THIS IS A TEST"), b"2ZE");
}

fn dict_file() -> Vec<u8> {
    let p = std::env::var("JS8_JSC").expect("set JS8_JSC to the JS8JSC.BIN written by js8jsc");
    std::fs::read(p).expect("read JS8_JSC")
}

#[test]
#[ignore = "needs the JSC dictionary file (JS8_JSC)"]
fn every_message_builds_js8cores_frames_with_the_dictionary() {
    let file = dict_file();
    let mut d = Dict::open(&file[..]).expect("a dictionary file");
    assert_eq!(d.digest(), js8::jsc::JS8CORE_DIGEST);
    for case in js8core::FRAMES {
        assert_eq!(ours(case, Some(&mut d)), Some(theirs(case)), "{:?}", case.6);
    }
}

#[test]
#[ignore = "needs the JSC dictionary file (JS8_JSC)"]
fn text_frames_read_as_js8core_reads_them_with_the_dictionary() {
    let file = dict_file();
    let mut d = Dict::open(&file[..]).expect("a dictionary file");
    for &(kind, text, js) in js8core::UNPACK {
        let f = Frame::from_text(text.as_bytes(), kind).unwrap();
        let first = js.lines().next().unwrap();
        let (name, want) = first.split_once('|').unwrap();
        if want.is_empty() {
            continue;
        }
        assert!(name == "data" || name == "fast");
        match unpack(&f, Some(&mut d)) {
            Some(Message::Text { text: t, .. }) => assert_eq!(t.as_str(), want, "{text}"),
            m => panic!("{text}: {m:?}"),
        }
    }
}
