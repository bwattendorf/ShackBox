//! The band, MODE and SUBMODE values against the published ADIF
//! specification: ADIF 3.1.8 (released 2026-10-12),
//! https://adif.org/318/ADIF_318.htm, read 2026-12-20.
//!
//! The expected values below were typed from the specification's tables
//! (section numbers in the comments), not from this crate's code.

use logbook::adif::{write_record, Reader};
use logbook::{band, mode_group, ModeGroup, Qso};

/// ADIF 3.1.8 III.B.4 Band Enumeration: (band, lower MHz, upper MHz) as
/// the spec gives them, edges in Hz. Only the bands whose upper edge fits
/// a `u32` of Hz (the log's frequency type, up to 4294.967295 MHz) are
/// here; the rest (6cm and up) cannot be reached from a frequency.
const SPEC_BANDS: [(&str, u32, u32); 24] = [
    ("2190m", 135_700, 137_800),
    ("630m", 472_000, 479_000),
    ("560m", 501_000, 504_000),
    ("160m", 1_800_000, 2_000_000),
    ("80m", 3_500_000, 4_000_000),
    ("60m", 5_060_000, 5_450_000),
    ("40m", 7_000_000, 7_300_000),
    ("30m", 10_100_000, 10_150_000),
    ("20m", 14_000_000, 14_350_000),
    ("17m", 18_068_000, 18_168_000),
    ("15m", 21_000_000, 21_450_000),
    ("12m", 24_890_000, 24_990_000),
    ("10m", 28_000_000, 29_700_000),
    ("8m", 40_000_000, 45_000_000),
    ("6m", 50_000_000, 54_000_000),
    ("5m", 54_000_001, 69_900_000),
    ("4m", 70_000_000, 71_000_000),
    ("2m", 144_000_000, 148_000_000),
    ("1.25m", 222_000_000, 225_000_000),
    ("70cm", 420_000_000, 450_000_000),
    ("33cm", 902_000_000, 928_000_000),
    ("23cm", 1_240_000_000, 1_300_000_000),
    ("13cm", 2_300_000_000, 2_450_000_000),
    ("9cm", 3_300_000_000, 3_500_000_000),
    // The next band, 6cm, starts at 5650 MHz: beyond a u32 of Hz.
];

#[test]
fn every_band_the_spec_lists_is_named_at_both_edges_and_not_past_them() {
    for &(name, lo, hi) in SPEC_BANDS.iter() {
        // III.A: enumeration values are case-insensitive.
        for hz in [lo, (lo / 2).saturating_add(hi / 2), hi] {
            assert!(
                band::name(hz).eq_ignore_ascii_case(name),
                "{hz} Hz: got {:?}, spec says {name}",
                band::name(hz)
            );
        }
        let below = band::name(lo - 1);
        let above = band::name(hi + 1);
        assert!(
            !below.eq_ignore_ascii_case(name),
            "{} Hz is below {name}",
            lo - 1
        );
        assert!(
            !above.eq_ignore_ascii_case(name),
            "{} Hz is above {name}",
            hi + 1
        );
    }
}

#[test]
fn every_band_name_we_give_is_a_spec_band_containing_the_frequency() {
    // Walk the spectrum the radio can tune (and a bit more) in 1 kHz steps:
    // whatever name comes back must be the spec's band for that frequency.
    let mut hz = 0u32;
    while hz <= 1_400_000_000 {
        let n = band::name(hz);
        if !n.is_empty() {
            let spec = SPEC_BANDS
                .iter()
                .find(|b| b.0.eq_ignore_ascii_case(n))
                .unwrap_or_else(|| panic!("{n} is not a spec band"));
            assert!(hz >= spec.1 && hz <= spec.2, "{hz} Hz named {n}");
        }
        hz += if hz < 1_000_000 { 100 } else { 1_000 };
    }
}

fn qso(mode: &str) -> Qso {
    let mut q = Qso::new();
    q.call.set_upper(b"K1ABC");
    q.date = 20261220;
    q.time = 120000;
    q.set_freq(14_074_000);
    q.mode.set_upper(mode.as_bytes());
    q
}

/// The value of field `name` in one ADIF record, if present.
fn field(rec: &[u8], name: &str) -> Option<String> {
    let s = std::str::from_utf8(rec).unwrap();
    let mut rest = s;
    while let Some(lt) = rest.find('<') {
        let gt = rest[lt..].find('>').unwrap() + lt;
        let tag = &rest[lt + 1..gt];
        let mut parts = tag.split(':');
        let n = parts.next().unwrap();
        let after = &rest[gt + 1..];
        match parts.next() {
            Some(len) => {
                let len: usize = len.parse().unwrap();
                if n.eq_ignore_ascii_case(name) {
                    return Some(after[..len].to_string());
                }
                rest = &after[len..];
            }
            None => rest = after,
        }
    }
    None
}

fn written(mode: &str) -> (String, Option<String>) {
    let mut buf = [0u8; 600];
    let n = write_record(&qso(mode), b"W1BAW", &mut buf).unwrap();
    (
        field(&buf[..n], "MODE").unwrap(),
        field(&buf[..n], "SUBMODE"),
    )
}

/// (ShackBox mode name, ADIF MODE, ADIF SUBMODE) from III.B.10 Mode
/// Enumeration and III.B.25 Submode Enumeration.
const SPEC_PAIRS: &[(&str, &str, Option<&str>)] = &[
    ("CW", "CW", None),
    ("AM", "AM", None),
    ("FM", "FM", None),
    ("SSB", "SSB", None),
    ("USB", "SSB", Some("USB")),
    ("LSB", "SSB", Some("LSB")),
    ("FT8", "FT8", None),
    ("FT4", "MFSK", Some("FT4")),
    ("JS8", "MFSK", Some("JS8")),
    ("Q65", "MFSK", Some("Q65")),
    ("FST4", "MFSK", Some("FST4")),
    ("WSPR", "WSPR", None),
    ("JT65", "JT65", None),
    ("JT65B", "JT65", Some("JT65B")),
    ("JT9", "JT9", None),
    ("MSK144", "MSK144", None),
    ("PSK31", "PSK", Some("PSK31")),
    ("PSK63", "PSK", Some("PSK63")),
    ("PSK125", "PSK", Some("PSK125")),
    ("QPSK31", "PSK", Some("QPSK31")),
    ("RTTY", "RTTY", None),
    ("SSTV", "SSTV", None),
    ("PKT", "PKT", None),
    ("ARDOP", "ARDOP", None),
    ("OLIVIA", "OLIVIA", None),
    ("HELL", "HELL", None),
    ("FMHELL", "HELL", Some("FMHELL")),
    ("HELL80", "HELL", Some("HELL80")),
    ("FSKH245", "HELL", Some("FSKH245")),
    ("SLOWHELL", "HELL", Some("SLOWHELL")),
    ("NAVTEX", "TOR", Some("NAVTEX")),
    ("FAX", "FAX", None),
    ("DSTAR", "DIGITALVOICE", Some("DSTAR")),
    ("DMR", "DIGITALVOICE", Some("DMR")),
    ("C4FM", "DIGITALVOICE", Some("C4FM")),
    ("M17", "DIGITALVOICE", Some("M17")),
    ("FREEDV", "DIGITALVOICE", Some("FREEDV")),
];

#[test]
fn modes_are_written_as_the_spec_mode_and_submode() {
    for &(ours, mode, sub) in SPEC_PAIRS {
        let (m, s) = written(ours);
        assert_eq!(
            (m.as_str(), s.as_deref()),
            (mode, sub),
            "{ours}: written as MODE {m} SUBMODE {s:?}"
        );
    }
}

/// ShackBox names with no ADIF value of their own. MODE is an Enumeration
/// (III.C.1), so it must be the family's mode, DIGITALVOICE; SUBMODE is a
/// String (III.C.1: "use enumeration values for interoperability"), so the
/// system's name goes there when the Submode enumeration has none.
#[test]
fn shackbox_names_without_an_adif_value_use_digitalvoice() {
    for (ours, sub) in [
        ("DV", None),
        ("YSF", Some("C4FM")),
        ("P25", Some("P25")),
        ("NXDN", Some("NXDN")),
    ] {
        let (m, s) = written(ours);
        assert_eq!((m.as_str(), s.as_deref()), ("DIGITALVOICE", sub), "{ours}");
    }
}

/// II.B: import-only values "shall not be emitted when exporting". These
/// are the Mode enumeration's import-only rows (III.B.10).
const IMPORT_ONLY_MODES: [&str; 42] = [
    "AMTORFEC", "ASCI", "C4FM", "CHIP64", "CHIP128", "DOMINOF", "DSTAR", "FMHELL", "FSK31", "GTOR",
    "HELL80", "HFSK", "JT4A", "JT4B", "JT4C", "JT4D", "JT4E", "JT4F", "JT4G", "JT65A", "JT65B",
    "JT65C", "MFSK8", "MFSK16", "PAC2", "PAC3", "PAX2", "PCW", "PSK10", "PSK31", "PSK63", "PSK63F",
    "PSK125", "PSKAM10", "PSKAM31", "PSKAM50", "PSKFEC31", "PSKHELL", "QPSK31", "QPSK63",
    "QPSK125", "THRBX",
];

#[test]
fn import_only_mode_values_are_never_written_as_mode() {
    for old in IMPORT_ONLY_MODES {
        let (m, s) = written(old);
        assert_ne!(m, old, "MODE {old} is import-only");
        // Each of them is a submode in III.B.25, which is where it goes.
        assert_eq!(s.as_deref(), Some(old), "{old} keeps its name as SUBMODE");
    }
}

#[test]
fn a_record_from_another_program_reads_back_to_our_mode_name() {
    let text = b"\
<CALL:5>K1ABC <QSO_DATE:8>20261220 <TIME_ON:4>1200 <FREQ:6>14.080 <MODE:4>MFSK <SUBMODE:3>FT4 <EOR>
<CALL:5>K1ABC <QSO_DATE:8>20261220 <TIME_ON:4>1201 <FREQ:7>145.500 <MODE:12>DIGITALVOICE <SUBMODE:3>DMR <EOR>
<CALL:5>K1ABC <QSO_DATE:8>20261220 <TIME_ON:4>1202 <FREQ:7>145.500 <MODE:12>DIGITALVOICE <EOR>
<CALL:5>K1ABC <QSO_DATE:8>20261220 <TIME_ON:4>1203 <FREQ:6>14.072 <MODE:6>OLIVIA <SUBMODE:12>OLIVIA 8/250 <EOR>
<CALL:5>K1ABC <QSO_DATE:8>20261220 <TIME_ON:4>1204 <FREQ:6>14.070 <MODE:5>PSK31 <EOR>
<CALL:5>K1ABC <QSO_DATE:8>20261220 <TIME_ON:4>1205 <FREQ:6>14.200 <MODE:3>ssb <SUBMODE:3>usb <EOR>
<CALL:5>K1ABC <QSO_DATE:8>20261220 <TIME_ON:4>1206 <FREQ:6>14.200 <MODE:2>CW <SUBMODE:3>USB <EOR>
";
    let mut r = Reader::new(text);
    let mut got = Vec::new();
    while let Some(q) = r.next_record() {
        got.push(q.mode.as_str().to_string());
    }
    // An OLIVIA submode too long for the log keeps the mode; a submode that
    // is not one of the mode's (CW with USB) is not taken.
    assert_eq!(got, ["FT4", "DMR", "DV", "OLIVIA", "PSK31", "USB", "CW"]);
}

#[test]
fn what_we_write_reads_back_to_the_same_mode_name() {
    let names = SPEC_PAIRS
        .iter()
        .map(|p| p.0)
        .chain(["DV", "P25", "NXDN"])
        .chain(IMPORT_ONLY_MODES);
    for ours in names {
        let mut buf = [0u8; 600];
        let n = write_record(&qso(ours), b"W1BAW", &mut buf).unwrap();
        let q = Reader::new(&buf[..n]).next_record().unwrap();
        assert_eq!(q.mode.as_str(), ours, "{ours}");
    }
}

#[test]
fn digital_voice_modes_are_phone_for_dupes() {
    // DIGITALVOICE is voice, so every one of its submodes and our own
    // digital voice names count with phone, not data.
    for m in [
        "DV", "DSTAR", "DMR", "C4FM", "M17", "FREEDV", "YSF", "P25", "NXDN",
    ] {
        assert_eq!(mode_group(m.as_bytes()), ModeGroup::Phone, "{m}");
    }
}
