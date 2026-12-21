//! The compact MODE and SUBMODE tables give what the tables they replaced
//! gave. The tables below were generated (2026-12-21) from `src/mode.rs`
//! as it was before its tables were packed into strings, and
//! `old_to_adif` / `old_from_adif` are that file's functions on them; the
//! crate's `to_adif` and `from_adif` must answer every name and every
//! MODE/SUBMODE pair the same way.

use logbook::mode::{from_adif, modes, submodes, to_adif};
use logbook::Field;

const MODES_BEFORE: [&str; 49] = [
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

const SUBMODES_BEFORE: [(&str, &str); 188] = [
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

const OURS_BEFORE: [(&str, &str, &str); 4] = [
    ("DV", "DIGITALVOICE", ""),
    ("YSF", "DIGITALVOICE", "C4FM"),
    ("P25", "DIGITALVOICE", "P25"),
    ("NXDN", "DIGITALVOICE", "NXDN"),
];

fn eq(a: &[u8], b: &str) -> bool {
    a.eq_ignore_ascii_case(b.as_bytes())
}

fn old_to_adif(name: &[u8]) -> (Vec<u8>, Vec<u8>) {
    if let Some(m) = MODES_BEFORE.iter().find(|m| eq(name, m)) {
        return (m.as_bytes().to_vec(), Vec::new());
    }
    if let Some(s) = SUBMODES_BEFORE.iter().find(|s| eq(name, s.0)) {
        return (s.1.as_bytes().to_vec(), s.0.as_bytes().to_vec());
    }
    if let Some(o) = OURS_BEFORE.iter().find(|o| eq(name, o.0)) {
        return (o.1.as_bytes().to_vec(), o.2.as_bytes().to_vec());
    }
    (name.to_vec(), Vec::new())
}

fn old_from_adif(mode: &[u8], submode: &[u8]) -> Vec<u8> {
    let mut out: Field<8> = Field::new();
    let fits = !submode.is_empty() && submode.len() <= 8;
    let belongs = SUBMODES_BEFORE
        .iter()
        .any(|s| eq(submode, s.0) && eq(mode, s.1))
        || OURS_BEFORE
            .iter()
            .any(|o| !o.2.is_empty() && eq(submode, o.2) && eq(mode, o.1));
    if fits && belongs {
        out.set_upper(submode);
    } else if eq(mode, "DIGITALVOICE") {
        out.set_upper(b"DV");
    } else {
        out.set_upper(mode);
    }
    out.as_bytes().to_vec()
}

fn new_to_adif(name: &[u8]) -> (Vec<u8>, Vec<u8>) {
    let (m, s) = to_adif(name);
    (m.to_vec(), s.to_vec())
}

fn new_from_adif(mode: &[u8], submode: &[u8]) -> Vec<u8> {
    let mut out: Field<8> = Field::new();
    from_adif(mode, submode, &mut out);
    out.as_bytes().to_vec()
}

/// Every name either table knew, as written and in lower case, and a few
/// that are in neither.
fn names() -> Vec<Vec<u8>> {
    let mut v: Vec<Vec<u8>> = MODES_BEFORE
        .iter()
        .copied()
        .chain(SUBMODES_BEFORE.iter().map(|s| s.0))
        .chain(OURS_BEFORE.iter().flat_map(|o| [o.0, o.1, o.2]))
        .chain([
            "", "XYZ", "PSK", "VARA", "VARA HF ", "USB,", "SSB:USB", "CHIP;", ",", ";", ":",
        ])
        .map(|s| s.as_bytes().to_vec())
        .collect();
    let lower: Vec<Vec<u8>> = v.iter().map(|s| s.to_ascii_lowercase()).collect();
    v.extend(lower);
    v
}

#[test]
fn the_tables_hold_the_same_values_as_before() {
    let now: Vec<&[u8]> = modes().collect();
    let before: Vec<&[u8]> = MODES_BEFORE.iter().map(|m| m.as_bytes()).collect();
    assert_eq!(now, before, "the modes, in the same order");
    let mut now: Vec<(&[u8], &[u8])> = submodes().collect();
    let mut before: Vec<(&[u8], &[u8])> = SUBMODES_BEFORE
        .iter()
        .map(|s| (s.0.as_bytes(), s.1.as_bytes()))
        .collect();
    assert_eq!(now.len(), 188);
    now.sort_unstable();
    before.sort_unstable();
    assert_eq!(now, before);
}

#[test]
fn every_submode_maps_to_the_same_mode_as_before() {
    for (s, m) in SUBMODES_BEFORE {
        assert_eq!(
            new_to_adif(s.as_bytes()),
            (m.as_bytes().to_vec(), s.as_bytes().to_vec()),
            "{s}"
        );
        assert_eq!(
            new_to_adif(s.to_ascii_lowercase().as_bytes()),
            old_to_adif(s.to_ascii_lowercase().as_bytes()),
            "{s}"
        );
        assert_eq!(
            submodes()
                .filter(|n| eq(n.0, s))
                .map(|n| n.1)
                .collect::<Vec<_>>(),
            [m.as_bytes()],
            "{s}"
        );
    }
}

#[test]
fn every_name_is_written_as_before() {
    for n in names() {
        assert_eq!(
            new_to_adif(&n),
            old_to_adif(&n),
            "{}",
            String::from_utf8_lossy(&n)
        );
    }
}

#[test]
fn every_mode_and_submode_pair_reads_back_as_before() {
    let mut modes_in: Vec<Vec<u8>> = names();
    modes_in.push(b"DIGITALVOICE".to_vec());
    let subs = names();
    for m in &modes_in {
        for s in &subs {
            assert_eq!(
                new_from_adif(m, s),
                old_from_adif(m, s),
                "MODE {} SUBMODE {}",
                String::from_utf8_lossy(m),
                String::from_utf8_lossy(s)
            );
        }
    }
}
