//! ADIF MODE and SUBMODE for the log's mode names.
//!
//! The log keeps one short name per contact ([`crate::Qso::mode`], up to 8
//! characters): an ADIF mode ("CW", "FT8"), an ADIF submode ("FT4",
//! "PSK31", "USB", "DMR") or one of a few ShackBox names ("DV", "YSF",
//! "P25", "NXDN"). [`to_adif`] gives the MODE and SUBMODE to write for it,
//! [`from_adif`] turns a file's MODE and SUBMODE back into the name.
//!
//! The tables are ADIF 3.1.8's Mode Enumeration (III.B.10) and Submode
//! Enumeration (III.B.25), https://adif.org/318/ADIF_318.htm, read
//! 2026-12-20 (see docs/PROVENANCE.md). The rules used from it:
//!
//! - Import-only (deprecated) values are accepted when reading but never
//!   written (II.B). Every import-only MODE is also a submode in III.B.25
//!   (PSK31 is PSK/PSK31, DSTAR is DIGITALVOICE/DSTAR ...), so such a name
//!   is written as that mode and submode.
//! - MODE is an Enumeration, SUBMODE a String whose description says "use
//!   enumeration values for interoperability" (III.C.1). A digital voice
//!   system with no submode of its own (P25, NXDN) is written as MODE
//!   DIGITALVOICE with the system's name as SUBMODE; "DV" (digital voice,
//!   system not known) is DIGITALVOICE alone; "YSF" is the C4FM submode.
//! - Enumeration values are case-insensitive (III.A).
//!
//! A name found in none of these is written as MODE unchanged: nothing
//! ShackBox logs does that (the tests list every name it uses).

use crate::Field;

/// III.B.10 Mode Enumeration, the values that may be written.
pub const MODES: [&str; 49] = [
    "AM",
    "ARDOP",
    "ATV",
    "CHIP",
    "CLO",
    "CONTESTI",
    "CW",
    "DIGITALVOICE",
    "DOMINO",
    "DYNAMIC",
    "FAX",
    "FM",
    "FSK441",
    "FSK",
    "FT8",
    "HELL",
    "ISCAT",
    "JT4",
    "JT6M",
    "JT9",
    "JT44",
    "JT65",
    "MFSK",
    "MSK144",
    "MTONE",
    "MT63",
    "OFDM",
    "OLIVIA",
    "OPERA",
    "PAC",
    "PAX",
    "PKT",
    "PSK",
    "PSK2K",
    "Q15",
    "QRA64",
    "ROS",
    "RTTY",
    "RTTYM",
    "SSB",
    "SSTV",
    "T10",
    "THOR",
    "THRB",
    "TOR",
    "V4",
    "VOI",
    "WINMOR",
    "WSPR",
];

/// III.B.10 Mode Enumeration, the import-only values (read, never written).
pub const IMPORT_ONLY: [&str; 42] = [
    "AMTORFEC", "ASCI", "C4FM", "CHIP64", "CHIP128", "DOMINOF", "DSTAR", "FMHELL", "FSK31", "GTOR",
    "HELL80", "HFSK", "JT4A", "JT4B", "JT4C", "JT4D", "JT4E", "JT4F", "JT4G", "JT65A", "JT65B",
    "JT65C", "MFSK8", "MFSK16", "PAC2", "PAC3", "PAX2", "PCW", "PSK10", "PSK31", "PSK63", "PSK63F",
    "PSK125", "PSKAM10", "PSKAM31", "PSKAM50", "PSKFEC31", "PSKHELL", "QPSK31", "QPSK63",
    "QPSK125", "THRBX",
];

/// III.B.25 Submode Enumeration: (submode, its mode).
pub const SUBMODES: [(&str, &str); 188] = [
    ("8PSK125", "PSK"),
    ("8PSK125F", "PSK"),
    ("8PSK125FL", "PSK"),
    ("8PSK250", "PSK"),
    ("8PSK250F", "PSK"),
    ("8PSK250FL", "PSK"),
    ("8PSK500", "PSK"),
    ("8PSK500F", "PSK"),
    ("8PSK1000", "PSK"),
    ("8PSK1000F", "PSK"),
    ("8PSK1200F", "PSK"),
    ("AMTORFEC", "TOR"),
    ("ASCI", "RTTY"),
    ("C4FM", "DIGITALVOICE"),
    ("CHIP64", "CHIP"),
    ("CHIP128", "CHIP"),
    ("DMR", "DIGITALVOICE"),
    ("DOM-M", "DOMINO"),
    ("DOM4", "DOMINO"),
    ("DOM5", "DOMINO"),
    ("DOM8", "DOMINO"),
    ("DOM11", "DOMINO"),
    ("DOM16", "DOMINO"),
    ("DOM22", "DOMINO"),
    ("DOM44", "DOMINO"),
    ("DOM88", "DOMINO"),
    ("DOMINOEX", "DOMINO"),
    ("DOMINOF", "DOMINO"),
    ("DSTAR", "DIGITALVOICE"),
    ("FMHELL", "HELL"),
    ("FREEDATA", "DYNAMIC"),
    ("FREEDV", "DIGITALVOICE"),
    ("FSK31", "PSK"),
    ("FSKH105", "HELL"),
    ("FSKH245", "HELL"),
    ("FSKHELL", "HELL"),
    ("FSQCALL", "MFSK"),
    ("FST4", "MFSK"),
    ("FST4W", "MFSK"),
    ("FT2", "MFSK"),
    ("FT4", "MFSK"),
    ("GTOR", "TOR"),
    ("HELL80", "HELL"),
    ("HELLX5", "HELL"),
    ("HELLX9", "HELL"),
    ("HFSK", "HELL"),
    ("ISCAT-A", "ISCAT"),
    ("ISCAT-B", "ISCAT"),
    ("JS8", "MFSK"),
    ("JT4A", "JT4"),
    ("JT4B", "JT4"),
    ("JT4C", "JT4"),
    ("JT4D", "JT4"),
    ("JT4E", "JT4"),
    ("JT4F", "JT4"),
    ("JT4G", "JT4"),
    ("JT9-1", "JT9"),
    ("JT9-2", "JT9"),
    ("JT9-5", "JT9"),
    ("JT9-10", "JT9"),
    ("JT9-30", "JT9"),
    ("JT9A", "JT9"),
    ("JT9B", "JT9"),
    ("JT9C", "JT9"),
    ("JT9D", "JT9"),
    ("JT9E", "JT9"),
    ("JT9E FAST", "JT9"),
    ("JT9F", "JT9"),
    ("JT9F FAST", "JT9"),
    ("JT9G", "JT9"),
    ("JT9G FAST", "JT9"),
    ("JT9H", "JT9"),
    ("JT9H FAST", "JT9"),
    ("JT65A", "JT65"),
    ("JT65B", "JT65"),
    ("JT65B2", "JT65"),
    ("JT65C", "JT65"),
    ("JT65C2", "JT65"),
    ("JTMS", "MFSK"),
    ("JTTY", "MFSK"),
    ("LSB", "SSB"),
    ("M17", "DIGITALVOICE"),
    ("MFSK4", "MFSK"),
    ("MFSK8", "MFSK"),
    ("MFSK11", "MFSK"),
    ("MFSK16", "MFSK"),
    ("MFSK22", "MFSK"),
    ("MFSK31", "MFSK"),
    ("MFSK32", "MFSK"),
    ("MFSK64", "MFSK"),
    ("MFSK64L", "MFSK"),
    ("MFSK128", "MFSK"),
    ("MFSK128L", "MFSK"),
    ("NAVTEX", "TOR"),
    ("OLIVIA 4/125", "OLIVIA"),
    ("OLIVIA 4/250", "OLIVIA"),
    ("OLIVIA 8/250", "OLIVIA"),
    ("OLIVIA 8/500", "OLIVIA"),
    ("OLIVIA 16/500", "OLIVIA"),
    ("OLIVIA 16/1000", "OLIVIA"),
    ("OLIVIA 32/1000", "OLIVIA"),
    ("OPERA-BEACON", "OPERA"),
    ("OPERA-QSO", "OPERA"),
    ("PAC2", "PAC"),
    ("PAC3", "PAC"),
    ("PAC4", "PAC"),
    ("PAX2", "PAX"),
    ("PCW", "CW"),
    ("PSK10", "PSK"),
    ("PSK31", "PSK"),
    ("PSK63", "PSK"),
    ("PSK63F", "PSK"),
    ("PSK63RC10", "PSK"),
    ("PSK63RC20", "PSK"),
    ("PSK63RC32", "PSK"),
    ("PSK63RC4", "PSK"),
    ("PSK63RC5", "PSK"),
    ("PSK125", "PSK"),
    ("PSK125RC10", "PSK"),
    ("PSK125RC12", "PSK"),
    ("PSK125RC16", "PSK"),
    ("PSK125RC4", "PSK"),
    ("PSK125RC5", "PSK"),
    ("PSK250", "PSK"),
    ("PSK250RC2", "PSK"),
    ("PSK250RC3", "PSK"),
    ("PSK250RC5", "PSK"),
    ("PSK250RC6", "PSK"),
    ("PSK250RC7", "PSK"),
    ("PSK500", "PSK"),
    ("PSK500RC2", "PSK"),
    ("PSK500RC3", "PSK"),
    ("PSK500RC4", "PSK"),
    ("PSK800RC2", "PSK"),
    ("PSK1000", "PSK"),
    ("PSK1000RC2", "PSK"),
    ("PSKAM10", "PSK"),
    ("PSKAM31", "PSK"),
    ("PSKAM50", "PSK"),
    ("PSKFEC31", "PSK"),
    ("PSKHELL", "HELL"),
    ("QPSK31", "PSK"),
    ("Q65", "MFSK"),
    ("QPSK63", "PSK"),
    ("QPSK125", "PSK"),
    ("QPSK250", "PSK"),
    ("QPSK500", "PSK"),
    ("QRA64A", "QRA64"),
    ("QRA64B", "QRA64"),
    ("QRA64C", "QRA64"),
    ("QRA64D", "QRA64"),
    ("QRA64E", "QRA64"),
    ("RIBBIT_PIX", "OFDM"),
    ("RIBBIT_SMS", "OFDM"),
    ("ROS-EME", "ROS"),
    ("ROS-HF", "ROS"),
    ("ROS-MF", "ROS"),
    ("SCAMP_FAST", "FSK"),
    ("SCAMP_OO", "MTONE"),
    ("SCAMP_OO_SLW", "MTONE"),
    ("SCAMP_SLOW", "FSK"),
    ("SCAMP_VSLOW", "FSK"),
    ("SIM31", "PSK"),
    ("SITORB", "TOR"),
    ("SLOWHELL", "HELL"),
    ("THOR-M", "THOR"),
    ("THOR4", "THOR"),
    ("THOR5", "THOR"),
    ("THOR8", "THOR"),
    ("THOR11", "THOR"),
    ("THOR16", "THOR"),
    ("THOR22", "THOR"),
    ("THOR25X4", "THOR"),
    ("THOR50X1", "THOR"),
    ("THOR50X2", "THOR"),
    ("THOR100", "THOR"),
    ("THRBX", "THRB"),
    ("THRBX1", "THRB"),
    ("THRBX2", "THRB"),
    ("THRBX4", "THRB"),
    ("THROB1", "THRB"),
    ("THROB2", "THRB"),
    ("THROB4", "THRB"),
    ("USB", "SSB"),
    ("VARA HF", "DYNAMIC"),
    ("VARA SATELLITE", "DYNAMIC"),
    ("VARA FM 1200", "DYNAMIC"),
    ("VARA FM 9600", "DYNAMIC"),
];

/// ShackBox names that are neither an ADIF mode nor an ADIF submode:
/// (name, MODE, SUBMODE). See the module notes.
const OURS: [(&str, &str, &str); 4] = [
    ("DV", "DIGITALVOICE", ""),
    ("YSF", "DIGITALVOICE", "C4FM"),
    ("P25", "DIGITALVOICE", "P25"),
    ("NXDN", "DIGITALVOICE", "NXDN"),
];

fn eq(a: &[u8], b: &str) -> bool {
    a.eq_ignore_ascii_case(b.as_bytes())
}

/// The ADIF MODE and SUBMODE (empty: none) to write for a log mode name.
pub fn to_adif(name: &[u8]) -> (&[u8], &[u8]) {
    if let Some(m) = MODES.iter().find(|m| eq(name, m)) {
        return (m.as_bytes(), b"");
    }
    if let Some(s) = SUBMODES.iter().find(|s| eq(name, s.0)) {
        return (s.1.as_bytes(), s.0.as_bytes());
    }
    if let Some(o) = OURS.iter().find(|o| eq(name, o.0)) {
        return (o.1.as_bytes(), o.2.as_bytes());
    }
    (name, b"")
}

/// Is `mode` an ADIF mode value (written or import-only)?
pub fn is_adif_mode(mode: &[u8]) -> bool {
    MODES.iter().chain(IMPORT_ONLY.iter()).any(|m| eq(mode, m))
}

/// The log mode name for a file's MODE and SUBMODE (either may be empty).
///
/// The submode is taken when it belongs to that mode (III.B.25, or a
/// DIGITALVOICE system as written by [`to_adif`]) and fits the log's
/// field; otherwise the mode is kept, so nothing is cut short.
pub fn from_adif(mode: &[u8], submode: &[u8], out: &mut Field<8>) {
    let fits = !submode.is_empty() && submode.len() <= 8;
    let belongs = SUBMODES.iter().any(|s| eq(submode, s.0) && eq(mode, s.1))
        || OURS
            .iter()
            .any(|o| !o.2.is_empty() && eq(submode, o.2) && eq(mode, o.1));
    if fits && belongs {
        out.set_upper(submode);
    } else if eq(mode, "DIGITALVOICE") {
        out.set_upper(b"DV");
    } else {
        out.set_upper(mode);
    }
}
