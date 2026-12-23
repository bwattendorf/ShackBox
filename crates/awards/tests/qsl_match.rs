//! Matching confirmation ADIF downloads (LoTW reports and QRZ Logbook
//! exports) to the logged contacts: a clean match, a near-miss outside
//! the time window, a match by mode family, satellite contacts matched by
//! SAT_NAME, a confirmation for a contact never logged (reported), the
//! worked-vs-confirmed counts, and a fuzz of the ADIF reader.
//!
//! Made-up calls and grids only (W1BAW is Bruce's own; FN42 is a test
//! grid). Nothing here touches the network.

mod common;

use awards::sync::{confirm, lotw};
use awards::tracker::{Award, Awards, Slot};
use awards::{AwardQso, QSL_CARD, QSL_EQSL, QSL_LOTW};
use common::{qso, table};

/// A satellite contact: `PROP_MODE` SAT and a `SAT_NAME`.
fn sat_qso(call: &str, date: u32, time: u32, band: &str, mode: &str, sat: &str) -> AwardQso {
    let mut q = qso(call, date, time, band, mode);
    q.prop.set_upper(b"SAT");
    q.sat.set_upper(sat.as_bytes());
    q
}

// --------------------------------------------------------------- LoTW report

/// A clean LoTW report confirmation marks the one logged contact LoTW.
#[test]
fn lotw_clean_match_marks_confirmed() {
    let report = "LoTW report\n<APP_LoTW_LASTQSL:19>2026-12-20 00:00:00\n<EOH>\n\
<CALL:5>K1ABC<BAND:3>20M<MODE:3>FT8<QSO_DATE:8>20261201<TIME_ON:6>150000\
<QSL_RCVD:1>Y<DXCC:3>291<CQZ:1>5<STATE:2>MA<GRIDSQUARE:4>FN42<EOR>\n";
    let mut log = vec![qso("K1ABC", 20261201, 150500, "20M", "FT8")];
    let a = lotw::apply(report.as_bytes(), &mut log).unwrap();
    assert_eq!((a.qsls, a.confirmed, a.unmatched), (1, 1, 0));
    assert_eq!(log[0].qsl, QSL_LOTW);
    // Empty detail fields are filled from the confirmation.
    assert_eq!(log[0].dxcc, 291);
    assert_eq!(log[0].state.as_bytes(), b"MA");
    assert_eq!(log[0].base.grid.as_bytes(), b"FN42");
    assert_eq!(a.last_qsl.as_bytes(), b"2026-12-20 00:00:00");
}

/// A confirmation outside the 30-minute window matches nothing.
#[test]
fn near_miss_outside_the_window_is_not_matched() {
    // 15:00:00 logged, 15:31:00 confirmed = 31 minutes, just past the window.
    let report = "x<EOH>\n<CALL:5>K1ABC<BAND:3>20M<MODE:3>FT8\
<QSO_DATE:8>20261201<TIME_ON:6>153100<QSL_RCVD:1>Y<EOR>\n";
    let mut log = vec![qso("K1ABC", 20261201, 150000, "20M", "FT8")];
    let mut missed = 0;
    let a = lotw::apply_report(report.as_bytes(), &mut log, |_| missed += 1).unwrap();
    assert_eq!((a.qsls, a.confirmed, a.unmatched), (1, 0, 1));
    assert_eq!(missed, 1);
    assert_eq!(log[0].qsl, 0);

    // One minute inside the window (29 minutes) does match.
    let inside = "x<EOH>\n<CALL:5>K1ABC<BAND:3>20M<MODE:3>FT8\
<QSO_DATE:8>20261201<TIME_ON:6>152900<QSL_RCVD:1>Y<EOR>\n";
    let a = lotw::apply(inside.as_bytes(), &mut log).unwrap();
    assert_eq!(a.confirmed, 1);
    assert_eq!(lotw::WINDOW_MINUTES, 30);
}

/// The mode is matched by family: an FT4 confirmation confirms an FT8
/// contact (both data), but an SSB confirmation does not.
#[test]
fn mode_family_match() {
    let logged = qso("K1ABC", 20261201, 150000, "20M", "FT8");
    let conf_data = "x<EOH>\n<CALL:5>K1ABC<BAND:3>20M<MODE:4>MFSK<SUBMODE:3>FT4\
<QSO_DATE:8>20261201<TIME_ON:6>150200<QSL_RCVD:1>Y<EOR>\n";
    let mut log = vec![logged];
    assert_eq!(
        lotw::apply(conf_data.as_bytes(), &mut log)
            .unwrap()
            .confirmed,
        1
    );

    // A phone confirmation of the same call/band/time does not match a
    // data contact.
    let conf_phone = "x<EOH>\n<CALL:5>K1ABC<BAND:3>20M<MODE:3>SSB\
<QSO_DATE:8>20261201<TIME_ON:6>150200<QSL_RCVD:1>Y<EOR>\n";
    let mut log = vec![logged];
    let a = lotw::apply(conf_phone.as_bytes(), &mut log).unwrap();
    assert_eq!((a.confirmed, a.unmatched), (0, 1));
}

/// A satellite confirmation confirms only the contact through the same
/// satellite, never another bird and never a terrestrial contact.
#[test]
fn satellite_matched_by_sat_name() {
    // Two contacts with the same station, same band/mode/time, different
    // satellites, plus one terrestrial contact with the same call.
    let mut log = vec![
        sat_qso("K7SAT", 20261202, 150000, "2M", "FM", "AO-91"),
        sat_qso("K7SAT", 20261202, 150000, "2M", "FM", "SO-50"),
        qso("K7SAT", 20261202, 150000, "2M", "FM"), // terrestrial
    ];
    let report = "x<EOH>\n<CALL:5>K7SAT<BAND:2>2M<MODE:2>FM\
<QSO_DATE:8>20261202<TIME_ON:6>150100<PROP_MODE:3>SAT<SAT_NAME:5>SO-50\
<QSL_RCVD:1>Y<EOR>\n";
    let a = lotw::apply(report.as_bytes(), &mut log).unwrap();
    assert_eq!((a.qsls, a.confirmed, a.unmatched), (1, 1, 0));
    assert_eq!(log[0].qsl, 0, "AO-91 contact not confirmed");
    assert_eq!(log[1].qsl, QSL_LOTW, "SO-50 contact confirmed");
    assert_eq!(log[2].qsl, 0, "terrestrial contact not confirmed");

    // A satellite confirmation for a bird we never worked matches nothing.
    let mut log2 = vec![sat_qso("K7SAT", 20261202, 150000, "2M", "FM", "AO-91")];
    let mut missed = Vec::new();
    let a = lotw::apply_report(report.as_bytes(), &mut log2, |c| {
        missed.push((c.base.call.as_str().to_string(), c.sat.as_str().to_string()))
    })
    .unwrap();
    assert_eq!((a.confirmed, a.unmatched), (0, 1));
    assert_eq!(missed, [("K7SAT".to_string(), "SO-50".to_string())]);
    assert_eq!(log2[0].qsl, 0);
}

// ------------------------------------------------- QRZ Logbook / ADIF export

/// A QRZ Logbook export (standard confirmation fields) read through
/// `confirm`: each kind marked, matched the nearest contact, unmatched
/// ones reported.
#[test]
fn qrz_export_confirmations_and_unmatched_reported() {
    // A QRZ "confirmed" download carries QSL_RCVD (a QRZ card), plus
    // LOTW_QSL_RCVD and EQSL_QSL_RCVD; header is optional.
    let export = "\
<CALL:5>K1ABC<QSO_DATE:8>20261201<TIME_ON:6>150000<BAND:3>20M<MODE:2>CW\
<QSL_RCVD:1>Y<STATE:2>MA<DXCC:3>291<EOR>\n\
<CALL:5>VE3XX<QSO_DATE:8>20261201<TIME_ON:6>160000<BAND:3>20M<MODE:3>SSB\
<LOTW_QSL_RCVD:1>Y<EQSL_QSL_RCVD:1>Y<DXCC:1>1<EOR>\n\
<CALL:5>G4ZZZ<QSO_DATE:8>20261201<TIME_ON:6>170000<BAND:3>40M<MODE:3>FT8\
<QSL_RCVD:1>Y<EOR>\n";
    let mut log = vec![
        qso("K1ABC", 20261201, 150100, "20M", "CW"),
        qso("VE3XX", 20261201, 160100, "20M", "SSB"),
        // G4ZZZ is NOT in the log.
    ];
    let mut unmatched = Vec::new();
    let r = confirm::apply_report(
        export.as_bytes(),
        &mut log,
        QSL_CARD | QSL_LOTW | QSL_EQSL,
        |c| unmatched.push(c.base.call.as_str().to_string()),
    );
    assert_eq!((r.records, r.confirmations), (3, 3));
    assert_eq!((r.card, r.lotw, r.eqsl), (1, 1, 1));
    assert_eq!(r.unmatched, 1);
    assert_eq!(unmatched, ["G4ZZZ"]);
    assert_eq!(log[0].qsl, QSL_CARD);
    assert_eq!(log[1].qsl, QSL_LOTW | QSL_EQSL);

    // The plain `apply` wrapper reports the same counts.
    let mut log = vec![
        qso("K1ABC", 20261201, 150100, "20M", "CW"),
        qso("VE3XX", 20261201, 160100, "20M", "SSB"),
    ];
    let r2 = confirm::apply(export.as_bytes(), &mut log, QSL_CARD | QSL_LOTW | QSL_EQSL);
    assert_eq!((r2.card, r2.lotw, r2.eqsl, r2.unmatched), (1, 1, 1, 1));
}

/// After importing confirmations the tracker's confirmed counts rise while
/// the worked counts stay, so progress shows worked vs confirmed apart.
#[test]
fn worked_and_confirmed_counts_are_separate() {
    let t = table();
    // Worked: USA (CW), Canada (SSB), England (FT8).
    let log_text = vec![
        qso("K1ABC", 20261201, 150000, "20M", "CW"),
        qso("VE3XX", 20261201, 160000, "20M", "SSB"),
        qso("G4ZZZ", 20261201, 170000, "40M", "FT8"),
    ];
    let mut worked = Awards::<64, 16, 16, 8>::new();
    for q in &log_text {
        worked.add(q, Some(&t));
    }
    assert_eq!(worked.count(Award::Dxcc, Slot::Mixed, false), 3);
    assert_eq!(worked.count(Award::Dxcc, Slot::Mixed, true), 0);
    assert_eq!(worked.count(Award::Was, Slot::Mixed, false), 0);

    // A QRZ export confirms USA by card and Canada by LoTW (not England).
    let export = "\
<CALL:5>K1ABC<QSO_DATE:8>20261201<TIME_ON:6>150000<BAND:3>20M<MODE:2>CW\
<QSL_RCVD:1>Y<STATE:2>MA<EOR>\n\
<CALL:5>VE3XX<QSO_DATE:8>20261201<TIME_ON:6>160000<BAND:3>20M<MODE:3>SSB\
<LOTW_QSL_RCVD:1>Y<EOR>\n";
    let mut log = log_text.clone();
    confirm::apply(export.as_bytes(), &mut log, QSL_CARD | QSL_LOTW);
    let mut after = Awards::<64, 16, 16, 8>::new();
    for q in &log {
        after.add(q, Some(&t));
    }
    // Worked unchanged; confirmed now two entities and one state.
    assert_eq!(after.count(Award::Dxcc, Slot::Mixed, false), 3);
    assert_eq!(after.count(Award::Dxcc, Slot::Mixed, true), 2);
    assert_eq!(after.count(Award::Was, Slot::Mixed, false), 1);
    assert_eq!(after.count(Award::Was, Slot::Mixed, true), 1);
}

// --------------------------------------------------------------------- fuzz

/// Every truncation and many random corruptions of a confirmation file:
/// no panic, no endless loop (the test returns), and confirmations never
/// outnumber records; the unmatched callback count equals the reported
/// `unmatched`.
#[test]
fn fuzz_reader() {
    const LOTW: &str = "L<APP_LoTW_LASTQSL:19>2026-12-20 00:00:00<EOH>\n\
<CALL:5>K1ABC<BAND:3>20M<MODE:3>FT8<QSO_DATE:8>20261201<TIME_ON:6>150000\
<PROP_MODE:3>SAT<SAT_NAME:5>SO-50<QSL_RCVD:1>Y<DXCC:3>291<EOR>\n\
<CALL:5>VE3XX<BAND:3>40M<MODE:2>CW<QSO_DATE:8>20261201<TIME_ON:4>1700<QSL_RCVD:1>Y<EOR>\n";
    let base = LOTW.as_bytes();

    for cut in 0..=base.len() {
        let mut log = vec![qso("K1ABC", 20261201, 150000, "20M", "FT8")];
        // Truncated: a valid report or NotAReport, never a panic.
        let _ = lotw::apply(&base[..cut], &mut log);
        let mut log = vec![qso("K1ABC", 20261201, 150000, "20M", "FT8")];
        let r = confirm::apply(&base[..cut], &mut log, 7);
        assert!(r.confirmations <= r.records);
        assert!(r.unmatched <= r.confirmations);
    }

    let mut seed = 0x1234_5678u32;
    let mut rnd = move || {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        seed
    };
    let alphabet = b"<>:/0123456789ABCEOHRSTYVN -";
    for _ in 0..5000 {
        let mut t = base.to_vec();
        for _ in 0..(rnd() % 10 + 1) {
            let i = rnd() as usize % t.len();
            t[i] = alphabet[rnd() as usize % alphabet.len()];
        }
        let mut log = vec![
            qso("K1ABC", 20261201, 150000, "20M", "FT8"),
            sat_qso("K1ABC", 20261201, 150000, "20M", "FT8", "SO-50"),
        ];
        let mut miss = 0u32;
        let r = confirm::apply_report(&t, &mut log, 7, |_| miss += 1);
        assert!(r.confirmations <= r.records);
        assert_eq!(miss, r.unmatched);
        // A confirmation bit is only ever added, never taken away.
        let mut log2 = vec![{
            let mut q = qso("K1ABC", 20261201, 150000, "20M", "FT8");
            q.qsl = QSL_CARD;
            q
        }];
        confirm::apply(&t, &mut log2, 7);
        assert!(log2[0].qsl & QSL_CARD != 0);
    }
}
