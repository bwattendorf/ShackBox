//! Every redaction case: by value, by key, the grid rule, the whole
//! bundle, and the promise that no fake secret survives.
//!
//! Fake secrets only (a made-up Wi-Fi name and passwords, a made-up serial
//! and EEPROM tag, a made-up grid). The public callsign W1BAW is kept.

use bugreport::{
    key_rule, redact_line, Builder, KeyRule, Secrets, GRID_KEEP, MAGIC, SECTION_LOG,
    SECTION_SETTINGS, SECTION_STARTLOG, SECTION_VERSION, SECTION_WHERE,
};

// --- fake secret values, all made up ---
const WIFI_SSID: &[u8] = b"HOMENET";
const WIFI_PASS: &[u8] = b"hunter2-wifi";
const CONSOLE_PW: &[u8] = b"letmein-console";
const WINLINK_KEY: &[u8] = b"WLKEY-ABCDEF123456";
const DMR_PASS: &[u8] = b"passw0rd-dmr";
const SERIAL: &[u8] = b"31002233";
const EEPROM_TAG: &[u8] = b"A261217";
const GRID6: &[u8] = b"FN42bp";

fn secrets() -> Secrets<'static> {
    Secrets {
        values: &[
            WIFI_SSID,
            WIFI_PASS,
            CONSOLE_PW,
            WINLINK_KEY,
            DMR_PASS,
            SERIAL,
            EEPROM_TAG,
        ],
        grid: Some(GRID6),
    }
}

/// Redact one kv line to a String, or None if dropped.
fn kv(line: &[u8]) -> Option<String> {
    let mut buf = [0u8; 256];
    let n = redact_line(line, &secrets(), true, &mut buf)?;
    Some(String::from_utf8(buf[..n].to_vec()).unwrap())
}

/// Redact one free-text line, or None if dropped.
fn text(line: &[u8]) -> Option<String> {
    let mut buf = [0u8; 256];
    let n = redact_line(line, &secrets(), false, &mut buf)?;
    Some(String::from_utf8(buf[..n].to_vec()).unwrap())
}

// ---------------------------------------------------------------- by key

#[test]
fn secret_keys_drop_the_whole_line() {
    // Each of these keys drops its line, value and all.
    for line in [
        &b"Wi-Fi password: hunter2-wifi"[..],
        b"console password: letmein-console",
        b"CONSOLE_PASSWORD=letmein-console",
        b"DMR password: passw0rd-dmr",
        b"Winlink key: WLKEY-ABCDEF123456",
        b"WINLINK_KEY=WLKEY-ABCDEF123456",
        b"apikey: WLKEY-ABCDEF123456",
        b"API key: x",
        b"SSID: HOMENET",
        b"wifi network: HOMENET",
        b"WPA PSK: whatever",
        b"serial: 31002233",
        b"S/N: 31002233",
        b"EEPROM tag: A261217",
        b"auth token: x",
        b"session token: x",
        b"MAC addr: 12:34:56:78:9a:bc",
        b"Bluetooth: 12:34:56:78:9a:bc",
        b"USB id: 1234:5678",
        b"latitude: 41.8",
        b"longitude: -71.4",
        b"position: 41.8,-71.4",
    ] {
        assert_eq!(
            kv(line),
            None,
            "should have dropped: {:?}",
            core::str::from_utf8(line)
        );
    }
}

#[test]
fn ordinary_keys_are_kept() {
    // Keys that merely resemble a drop-key but are real settings.
    assert_eq!(key_rule(b"SSB passband"), KeyRule::Keep); // not "passw"
    assert_eq!(key_rule(b"PBT"), KeyRule::Keep);
    assert_eq!(key_rule(b"KEYER macro 1"), KeyRule::Keep); // "mac" alone is not a drop-key
    assert_eq!(key_rule(b"KEY SPEED"), KeyRule::Keep); // "key" alone is not a drop-key
    assert_eq!(key_rule(b"RTTY macro"), KeyRule::Keep);
    assert_eq!(key_rule(b"Winlink gateway"), KeyRule::Keep); // route info, not the key
    assert_eq!(key_rule(b"Winlink route"), KeyRule::Keep);
    assert_eq!(key_rule(b"Mode"), KeyRule::Keep);
    assert_eq!(
        kv(b"SSB passband: 2.4 kHz").as_deref(),
        Some("SSB passband: 2.4 kHz")
    );
    assert_eq!(
        kv(b"KEYER macro 1: CQ CQ").as_deref(),
        Some("KEYER macro 1: CQ CQ")
    );
}

// --------------------------------------------------------------- by value

#[test]
fn a_secret_value_is_scrubbed_even_without_a_secret_key() {
    // A bare serial in a non-secret-keyed line (the PC scrubber's blind
    // spot): the value net still removes it.
    assert_eq!(
        kv(b"note: radio 31002233 acting up").as_deref(),
        Some("note: radio *** acting up")
    );
    // A password that leaked into a free-text log line.
    assert_eq!(
        text(b"tried to join with hunter2-wifi and failed").as_deref(),
        Some("tried to join with *** and failed"),
    );
    // The EEPROM tag in a line whose key is NOT a secret key (a "note"):
    // the value net still removes the tag. (A line keyed "EEPROM ..." is
    // instead dropped whole by key -- see secret_keys_drop_the_whole_line.)
    assert_eq!(
        kv(b"note: backup A261217 on card").as_deref(),
        Some("note: backup *** on card")
    );
}

#[test]
fn several_secrets_on_one_line_all_go() {
    let out = kv(b"x: HOMENET hunter2-wifi 31002233 end").unwrap();
    assert_eq!(out, "x: *** *** *** end");
    assert!(!out.contains("HOMENET"));
    assert!(!out.contains("hunter2-wifi"));
    assert!(!out.contains("31002233"));
}

// ----------------------------------------------------------------- grid

#[test]
fn grid_key_trims_to_four() {
    assert_eq!(key_rule(b"grid"), KeyRule::GridTo4);
    assert_eq!(key_rule(b"Locator"), KeyRule::GridTo4);
    assert_eq!(key_rule(b"QTH loc"), KeyRule::GridTo4);
    assert_eq!(kv(b"grid: FN42bp").as_deref(), Some("grid: FN42"));
    assert_eq!(kv(b"Locator: FN42bp12").as_deref(), Some("Locator: FN42"));
    // A 4-char grid is unchanged.
    assert_eq!(kv(b"grid: FN42").as_deref(), Some("grid: FN42"));
    // Leading space in the value is handled.
    assert_eq!(kv(b"grid:   FN42bp").as_deref(), Some("grid: FN42"));
}

#[test]
fn grid_value_is_trimmed_wherever_it_appears() {
    // Not a grid key, but the listed grid value is cut to four chars.
    assert_eq!(
        text(b"beaconing from FN42bp now").as_deref(),
        Some("beaconing from FN42 now")
    );
    assert_eq!(
        kv(b"my station: W1BAW FN42bp").as_deref(),
        Some("my station: W1BAW FN42")
    );
}

#[test]
fn callsign_is_kept() {
    // W1BAW is public and survives value and grid scrubbing.
    assert_eq!(kv(b"call: W1BAW").as_deref(), Some("call: W1BAW"));
    assert!(text(b"W1BAW de W1BAW").unwrap().contains("W1BAW"));
}

#[test]
fn four_char_grid_prefix_survives() {
    // After trimming FN42bp the FN42 prefix must remain (not re-scrubbed).
    assert!(kv(b"grid: FN42bp").unwrap().contains("FN42"));
    assert!(text(b"at FN42bp").unwrap().contains("FN42"));
    assert_eq!(GRID_KEEP, 4);
}

// -------------------------------------------------------------- bundle

#[test]
fn whole_bundle_holds_no_secret_and_keeps_the_useful() {
    let mut buf = [0u8; 2048];
    let n = {
        let mut b = Builder::new(&mut buf, secrets());
        b.section(SECTION_VERSION);
        b.line(b"ShackBox 0.6.0-beta.1 (APP 2026-12-22)");
        b.line(b"Icom firmware: 1.40");
        b.line(b"SD serial: 31002233"); // a serial-keyed info line -> dropped
        b.section(SECTION_WHERE);
        b.setting(b"page", b"MENU > DIGITAL > NAVTEX");
        b.setting(b"mode", b"USB 40 m 7.074 MHz");
        b.setting(b"grid", b"FN42bp12");
        b.section(SECTION_SETTINGS);
        b.setting(b"Transmit", b"OFF");
        b.setting(b"Wi-Fi SSID", WIFI_SSID); // dropped by key
        b.setting(b"CONSOLE_PASSWORD", CONSOLE_PW); // dropped by key
        b.setting(b"KEYER macro 1", b"CQ CQ DE W1BAW"); // kept
        b.section(SECTION_STARTLOG);
        b.log_line(b"rails on, flash id 9d 60 15");
        b.log_line(b"Wi-Fi joined HOMENET"); // SSID scrubbed by value
        b.section(SECTION_LOG);
        b.log_line(b"console password letmein-console entered"); // value scrubbed
        b.log_line(b"RSPI transfer timed out");
        b.screenshot(b"\\SHACKBOX\\BUGS\\BUG0001\\SCREEN.BMP");
        b.finish().expect("fits")
    };
    let s = core::str::from_utf8(&buf[..n]).unwrap();

    // No fake secret anywhere.
    for secret in [
        core::str::from_utf8(WIFI_SSID).unwrap(),
        core::str::from_utf8(WIFI_PASS).unwrap(),
        core::str::from_utf8(CONSOLE_PW).unwrap(),
        core::str::from_utf8(WINLINK_KEY).unwrap(),
        core::str::from_utf8(DMR_PASS).unwrap(),
        core::str::from_utf8(SERIAL).unwrap(),
        core::str::from_utf8(EEPROM_TAG).unwrap(),
        "FN42bp",
    ] {
        assert!(!s.contains(secret), "secret leaked: {secret}\n{s}");
    }

    // The useful parts survive.
    assert!(s.starts_with(core::str::from_utf8(MAGIC).unwrap()));
    assert!(s.contains("ShackBox 0.6.0-beta.1"));
    assert!(s.contains("Icom firmware: 1.40"));
    assert!(s.contains("page: MENU > DIGITAL > NAVTEX"));
    assert!(s.contains("grid: FN42")); // trimmed, not gone
    assert!(s.contains("Transmit: OFF"));
    assert!(s.contains("KEYER macro 1: CQ CQ DE W1BAW"));
    assert!(s.contains("W1BAW"));
    assert!(s.contains("RSPI transfer timed out"));
    assert!(s.contains("[VERSION]"));
    assert!(s.contains("[SCREENSHOT]"));
    assert!(s.contains("SCREEN.BMP"));
    // The dropped lines are gone entirely.
    assert!(!s.contains("CONSOLE_PASSWORD"));
    assert!(!s.contains("SD serial"));
}

#[test]
fn overflow_is_reported_not_panicked() {
    let mut buf = [0u8; 8]; // smaller than even the magic line
    let mut b = Builder::new(&mut buf, secrets());
    b.section(SECTION_VERSION);
    b.line(b"ShackBox 0.6.0");
    assert_eq!(b.finish(), None);
}

#[test]
fn empty_and_junk_inputs_never_panic() {
    let s = secrets();
    let mut buf = [0u8; 64];
    // empty line, kv and free text
    let _ = redact_line(b"", &s, true, &mut buf);
    let _ = redact_line(b"", &s, false, &mut buf);
    // no separator in a kv line -> None, no panic
    assert_eq!(redact_line(b"no separator here", &s, true, &mut buf), None);
    // separator with empty key
    assert_eq!(redact_line(b": value", &s, true, &mut buf), None);
    // a line that is only the grid
    let n = redact_line(b"FN42bp", &s, false, &mut buf).unwrap();
    assert_eq!(&buf[..n], b"FN42");
    // high bytes
    let _ = redact_line(&[0xff, 0x00, b':', b' ', 0xfe], &s, true, &mut buf);
    // tiny out buffer never panics
    let mut tiny = [0u8; 1];
    let _ = redact_line(b"x: 31002233", &s, true, &mut tiny);
}

#[test]
fn empty_secret_value_is_ignored_no_infinite_loop() {
    let s = Secrets {
        values: &[b""],
        grid: None,
    };
    let mut buf = [0u8; 64];
    let n = redact_line(b"hello: world", &s, true, &mut buf).unwrap();
    assert_eq!(&buf[..n], b"hello: world");
}

#[test]
fn no_grid_listed_still_trims_grid_keys() {
    let s = Secrets {
        values: &[],
        grid: None,
    };
    let mut buf = [0u8; 64];
    let n = redact_line(b"grid: FN42bp12", &s, true, &mut buf).unwrap();
    assert_eq!(&buf[..n], b"grid: FN42");
}

// -------------------------------------------- the append_* (C-side) API

use bugreport::{append_info, append_log, append_section, append_setting, Append};

#[test]
fn append_tracks_offset_like_the_builder() {
    let s = secrets();
    let mut buf = [0u8; 512];
    let mut n = 0usize;
    let steps: &[Append] = &[append_section(SECTION_SETTINGS, &mut buf[n..])];
    if let Append::Wrote(w) = steps[0] {
        n += w;
    }
    // a kept setting
    match append_setting(b"Transmit", b"OFF", &s, &mut buf[n..]) {
        Append::Wrote(w) => n += w,
        other => panic!("{other:?}"),
    }
    // a dropped (secret) setting writes nothing
    assert_eq!(
        append_setting(b"Wi-Fi password", WIFI_PASS, &s, &mut buf[n..]),
        Append::Dropped
    );
    // a grid setting trims
    match append_setting(b"grid", GRID6, &s, &mut buf[n..]) {
        Append::Wrote(w) => n += w,
        other => panic!("{other:?}"),
    }
    // info and log
    match append_info(b"ShackBox 0.6.0", &s, &mut buf[n..]) {
        Append::Wrote(w) => n += w,
        other => panic!("{other:?}"),
    }
    match append_log(b"joined HOMENET", &s, &mut buf[n..]) {
        Append::Wrote(w) => n += w,
        other => panic!("{other:?}"),
    }
    let out = core::str::from_utf8(&buf[..n]).unwrap();
    assert_eq!(
        out,
        "[SETTINGS]\nTransmit: OFF\ngrid: FN42\nShackBox 0.6.0\njoined ***\n"
    );
    assert!(!out.contains("HOMENET"));
    assert!(!out.contains("FN42bp"));
}

#[test]
fn append_reports_no_room_without_writing_garbage_offset() {
    let s = secrets();
    let mut buf = [0u8; 4];
    assert_eq!(
        append_info(b"a long line that will not fit", &s, &mut buf),
        Append::NoRoom
    );
    assert_eq!(
        append_setting(b"key", b"a value too long for four bytes", &s, &mut buf),
        Append::NoRoom
    );
    assert_eq!(append_section(SECTION_VERSION, &mut buf), Append::NoRoom);
}

#[test]
fn append_info_drops_a_secret_keyed_line() {
    let s = secrets();
    let mut buf = [0u8; 128];
    assert_eq!(
        append_info(b"serial: 31002233", &s, &mut buf),
        Append::Dropped
    );
    assert_eq!(
        append_log(b"console password: letmein-console", &s, &mut buf),
        Append::Dropped
    );
}
