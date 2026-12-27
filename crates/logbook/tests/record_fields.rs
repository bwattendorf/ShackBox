//! The full record: its mode classes, the LoTW mode and PROP_MODE rules,
//! and the time-window match. The ADIF round trip of every field is in
//! `journal_roundtrip.rs` (it needs the journal writer and reader).

use logbook::record::{
    lotw_prop, lotw_sat_ok, mode_class, service_mode, within_30_min, ModeClass, PropForLotw,
    TimeSrc,
};

#[test]
fn mode_class_has_four_classes() {
    let c = |m: &str, s: &str| mode_class(m.as_bytes(), s.as_bytes());
    assert_eq!(c("CW", ""), ModeClass::Cw);

    // Voice: the plain phone modes and every digital-voice submode, whether
    // the system arrives as a mode or (normally) as a DIGITALVOICE submode.
    for m in ["SSB", "USB", "LSB", "AM", "FM"] {
        assert_eq!(c(m, ""), ModeClass::Phone, "{m}");
    }
    for s in [
        "DSTAR", "DMR", "C4FM", "M17", "FREEDV", "P25", "NXDN", "DPMR",
    ] {
        assert_eq!(c("DIGITALVOICE", s), ModeClass::Phone, "DIGITALVOICE/{s}");
        assert_eq!(c(s, ""), ModeClass::Phone, "mode {s}");
    }
    assert_eq!(c("DIGITALVOICE", ""), ModeClass::Phone);

    for m in ["SSTV", "FAX", "ATV"] {
        assert_eq!(c(m, ""), ModeClass::Image, "{m}");
    }

    for (m, s) in [
        ("FT8", ""),
        ("MFSK", "FT4"),
        ("MFSK", "JS8"),
        ("RTTY", ""),
        ("PSK", "PSK31"),
        ("OLIVIA", "OLIVIA 8/500"),
        ("PKT", ""),
        ("JT65", "JT65A"),
        ("WSPR", ""),
        ("ARDOP", ""),
    ] {
        assert_eq!(c(m, s), ModeClass::Data, "{m}/{s}");
    }
    // Case does not matter.
    assert_eq!(c("cw", ""), ModeClass::Cw);
    assert_eq!(c("ssb", "usb"), ModeClass::Phone);
}

#[test]
fn lotw_mode_table_every_row() {
    let got = |m: &str, s: &str| service_mode(m.as_bytes(), s.as_bytes());
    let is = |m: &str, s: &str, want: &str| {
        assert_eq!(got(m, s), Some(want.as_bytes()), "{m}/{s} -> {want}");
    };
    is("CW", "", "CW");
    is("SSB", "USB", "SSB");
    is("SSB", "LSB", "SSB");
    is("USB", "", "SSB"); // import-only mode form
    is("LSB", "", "SSB");
    is("AM", "", "AM");
    is("FM", "", "FM");
    is("DIGITALVOICE", "DMR", "DIGITALVOICE");
    is("DIGITALVOICE", "", "DIGITALVOICE");
    is("FT8", "", "FT8");
    is("MFSK", "FT4", "FT4");
    is("MFSK", "JS8", "DATA");
    is("MFSK", "FST4", "FST4");
    is("MFSK", "Q65", "Q65");
    is("MFSK", "MFSK16", "DATA"); // MFSK/other -> DATA
    is("MFSK", "", "DATA");
    is("MSK144", "", "MSK144");
    is("JT65", "JT65A", "JT65");
    is("JT65", "", "JT65");
    is("JT9", "JT9A", "JT9");
    is("PSK", "PSK31", "PSK31");
    is("PSK", "PSK63", "PSK63");
    is("RTTY", "", "RTTY");
    is("HELL", "FMHELL", "HELL");
    is("OLIVIA", "OLIVIA 8/500", "OLIVIA");
    is("ARDOP", "", "ARDOP");
    is("PKT", "", "PACKET");
    is("SSTV", "", "SSTV");
    is("FAX", "", "FAX");
    is("WSPR", "", "WSPR");

    // Unknown -> none. A PSK submode LoTW does not list is unknown too.
    assert_eq!(got("FOO", ""), None);
    assert_eq!(got("PSK", "PSK125"), None);
    assert_eq!(got("", ""), None);
}

#[test]
fn lotw_prop_rule() {
    let p = |s: &str| lotw_prop(s.as_bytes());
    // Count for nothing: the whole contact is left out.
    for v in ["RPT", "INTERNET", "ECH", "IRL"] {
        assert_eq!(p(v), PropForLotw::ExcludeContact, "{v}");
    }
    // Dropped from the signed record; the contact still goes.
    for v in ["LOS", "GWAVE"] {
        assert_eq!(p(v), PropForLotw::Drop, "{v}");
    }
    // Kept (in LoTW's list, or no prop mode at all).
    for v in [
        "", "AS", "AUE", "AUR", "BS", "EME", "ES", "F2", "FAI", "ION", "MS", "RS", "SAT", "TEP",
        "TR",
    ] {
        assert_eq!(p(v), PropForLotw::Keep, "{v}");
    }
    // Case does not matter.
    assert_eq!(p("rpt"), PropForLotw::ExcludeContact);
}

#[test]
fn sat_needs_a_name_and_a_name_needs_sat() {
    assert!(lotw_sat_ok(b"SAT", b"AO-91"));
    assert!(lotw_sat_ok(b"", b"")); // neither: fine
    assert!(lotw_sat_ok(b"TR", b"")); // some other prop, no name: fine
    assert!(!lotw_sat_ok(b"SAT", b"")); // SAT, no name: refused
    assert!(!lotw_sat_ok(b"", b"AO-91")); // name, no SAT: refused
    assert!(!lotw_sat_ok(b"TR", b"AO-91")); // name, wrong prop: refused
}

#[test]
fn time_source_round_trips_through_its_letter() {
    for s in [TimeSrc::Gps, TimeSrc::Net, TimeSrc::Held, TimeSrc::Manual] {
        assert_eq!(TimeSrc::from_letter(s.letter()), s);
    }
    assert_eq!(TimeSrc::from_letter(b'g'), TimeSrc::Gps);
    assert_eq!(TimeSrc::from_letter(b'?'), TimeSrc::Manual); // anything else
    assert!(TimeSrc::Gps.trusted() && TimeSrc::Net.trusted());
    assert!(!TimeSrc::Held.trusted() && !TimeSrc::Manual.trusted());
}

#[test]
fn thirty_minute_window() {
    // Same day.
    assert!(within_30_min(20261225, 120000, 20261225, 122959));
    assert!(within_30_min(20261225, 120000, 20261225, 123000)); // exactly 30
    assert!(!within_30_min(20261225, 120000, 20261225, 123001)); // just over
                                                                 // Across midnight.
    assert!(within_30_min(20261225, 235000, 20261226, 1000)); // 00:10:00, 20 min apart
    assert!(!within_30_min(20261225, 230000, 20261226, 10000)); // 01:00:00, 2 h apart
                                                                // A broken clock never matches.
    assert!(!within_30_min(20261225, 250000, 20261225, 120000));
    assert!(!within_30_min(0, 120000, 20261225, 120000));
}
