//! The directory login fields and the entry type (public facts only).

use echolink::dir::{self, Entry, Online, PORT};

#[test]
fn ports_and_servers_are_the_public_facts() {
    assert_eq!(PORT, 5200);
    assert_eq!(echolink::ports::DIRECTORY, 5200);
    assert_eq!(echolink::ports::AUDIO, 5198);
    assert_eq!(echolink::ports::CONTROL, 5199);
    assert!(dir::server::NA_EAST.ends_with("echolink.org"));
}

#[test]
fn online_status_text() {
    let o = Online {
        call: "Q9ABC",
        location: "RV, New England",
        version: "ShackBox",
    };
    let mut out = [0u8; 80];
    let n = dir::build_online(&o, &mut out).expect("build");
    let s = core::str::from_utf8(&out[..n]).expect("ascii");
    assert!(s.starts_with("ONLINEShackBox"));
    assert!(s.contains("RV, New England"));
    assert!(s.ends_with("Q9ABC"));
}

#[test]
fn online_drops_control_bytes() {
    let o = Online {
        call: "Q9ABC\n\r\t",
        location: "x\u{0}y",
        version: "v1",
    };
    let mut out = [0u8; 80];
    let n = dir::build_online(&o, &mut out).expect("build");
    let s = core::str::from_utf8(&out[..n]).expect("ascii");
    assert!(!s.contains('\n'));
    assert!(!s.contains('\r'));
    assert!(!s.contains('\t'));
    assert!(!s.contains('\u{0}'));
    assert!(s.ends_with("Q9ABC"));
}

#[test]
fn online_small_output_errors() {
    let o = Online {
        call: "Q9ABC",
        location: "somewhere long enough",
        version: "ShackBox",
    };
    let mut out = [0u8; 8];
    assert!(dir::build_online(&o, &mut out).is_err());
}

#[test]
fn entry_fields() {
    let mut e = Entry::default();
    assert_eq!(e.call_str(), "");
    assert_eq!(e.node, 0);
    e.set_call("Q0TST-R");
    e.set_desc("Repeater, Hilltop");
    e.node = 123456;
    e.ip = [10, 0, 0, 5];
    e.busy = true;
    assert_eq!(e.call_str(), "Q0TST-R");
    assert_eq!(e.desc_str(), "Repeater, Hilltop");
    assert_eq!(e.node, 123456);
}

#[test]
fn entry_cleans_and_truncates() {
    let mut e = Entry::default();
    e.set_call("Q0\n\tVERYLONGCALLSIGNINDEED");
    // Control bytes dropped; truncated to CALL_MAX.
    assert!(e.call_str().starts_with("Q0VERYLONG"));
    assert!(e.call_str().len() <= dir::CALL_MAX);
    assert!(!e.call_str().contains('\n'));
}
