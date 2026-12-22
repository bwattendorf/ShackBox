//! Confirmation import from ADIF downloads, and the ADIF for TQSL. Made-up
//! logs (W1BAW is the project owner's own call; the others are made up).

mod common;

use awards::adif::{self, tqsl_ready, write_tqsl_record, Reader, TqslProblem};
use awards::sync::confirm;
use awards::sync::export::{export, export_tqsl, ExportError};
use awards::tracker::{Award, Awards, Slot};
use awards::{AwardQso, QSL_CARD, QSL_EQSL, QSL_LOTW};
use common::*;

fn numbered(id: u32, call: &str, date: u32, time: u32, band: &str, mode: &str) -> AwardQso {
    let mut q = qso(call, date, time, band, mode);
    q.id = id;
    q
}

fn text(out: &[u8], n: usize) -> &str {
    std::str::from_utf8(&out[..n]).unwrap()
}

#[test]
fn sat_name_round_trip() {
    let mut q = numbered(7, "K1ABC", 20261201, 123000, "2M", "FM");
    q.prop.set_upper(b"SAT");
    q.sat.set_upper(b"so-50");
    let mut out = [0u8; 512];
    let n = adif::write_record(&q, b"W1BAW", &mut out).unwrap();
    assert!(text(&out, n).contains("<SAT_NAME:5>SO-50"));
    let back = Reader::new(&out[..n]).next_record().unwrap();
    assert_eq!(back, q);
}

#[test]
fn tqsl_readiness() {
    let good = numbered(1, "K1ABC", 20261201, 123000, "20M", "FT8");
    assert_eq!(tqsl_ready(&good), Ok(()));
    let mut q = good;
    q.base.call.set_upper(b"K1 ABC");
    assert_eq!(tqsl_ready(&q), Err(TqslProblem::Call));
    for (date, time) in [
        (0, 0),
        (19451031, 0),
        (20261301, 0),
        (20261200, 0),
        (20261201, 240000),
        (20261201, 126000),
        (20261201, 123060),
    ] {
        let mut q = good;
        q.base.date = date;
        q.base.time = time;
        assert_eq!(tqsl_ready(&q), Err(TqslProblem::DateTime), "{date} {time}");
    }
    let mut q = good;
    q.base.date = 19451101;
    assert_eq!(tqsl_ready(&q), Ok(()));
    let mut q = good;
    q.base.band.set(b"");
    assert_eq!(tqsl_ready(&q), Err(TqslProblem::Band));
    q.base.set_freq(14_074_000);
    assert_eq!(tqsl_ready(&q), Ok(()));
    let mut q = good;
    q.base.mode.set(b"");
    assert_eq!(tqsl_ready(&q), Err(TqslProblem::Mode));
    let mut q = good;
    q.prop.set_upper(b"SAT");
    assert_eq!(tqsl_ready(&q), Err(TqslProblem::SatName));
    q.sat.set_upper(b"AO-91");
    assert_eq!(tqsl_ready(&q), Ok(()));
}

#[test]
fn tqsl_record_has_only_lotw_fields() {
    let mut q = numbered(3, "VE3ABC", 20261201, 2359, "20M", "FT4");
    q.base.set_freq(14_080_000);
    q.base.rst_sent.set(b"-10");
    q.base.grid.set_upper(b"FN03");
    q.qsl = QSL_CARD | QSL_LOTW;
    q.state.set_upper(b"ON");
    q.dxcc = 1;
    let mut out = [0u8; 512];
    let n = write_tqsl_record(&q, b"W1BAW", &mut out).unwrap();
    let t = text(&out, n);
    for f in [
        "<CALL:6>VE3ABC",
        "<QSO_DATE:8>20261201",
        "<TIME_ON:6>002359",
        "<BAND:3>20M",
        "<FREQ:9>14.080000",
        "<MODE:4>MFSK",
        "<SUBMODE:3>FT4",
        "<STATION_CALLSIGN:5>W1BAW",
        "<EOR>",
    ] {
        assert!(t.contains(f), "{f} missing in {t}");
    }
    for f in [
        "RST_SENT",
        "GRIDSQUARE",
        "QSL_RCVD",
        "STATE",
        "DXCC",
        "APP_SHACKBOX_ID",
        "PROP_MODE",
        "SAT_NAME",
    ] {
        assert!(!t.contains(f), "{f} in {t}");
    }
    // Reads back as the same contact, through awards and through logbook.
    let back = Reader::new(&out[..n]).next_record().unwrap();
    assert_eq!(back.base.call, q.base.call);
    assert_eq!(
        (back.base.date, back.base.time, back.base.freq_hz),
        (q.base.date, q.base.time, q.base.freq_hz)
    );
    assert_eq!(back.base.mode.as_bytes(), b"FT4");
    let lb = logbook::adif::Reader::new(&out[..n]).next_record().unwrap();
    assert_eq!(lb.call.as_bytes(), b"VE3ABC");
    assert_eq!(lb.mode.as_bytes(), b"FT4");
    assert_eq!(lb.band.as_bytes(), b"20M");
    // Too small a buffer: None, never a part record.
    assert_eq!(write_tqsl_record(&q, b"W1BAW", &mut out[..n - 1]), None);
}

#[test]
fn tqsl_export_skips_what_tqsl_cannot_sign() {
    let mut sat = numbered(4, "K2DEF", 20261202, 1500, "2M", "FM");
    sat.prop.set_upper(b"SAT");
    let mut bad_call = numbered(2, "K1ABC", 20261202, 1000, "40M", "CW");
    bad_call.base.call.set(b"");
    let log = [
        numbered(5, "N1XYZ", 20261202, 1600, "20M", "SSB"),
        bad_call,
        numbered(1, "W2ABC", 20261202, 900, "40M", "CW"),
        sat,
        numbered(3, "G4ABC", 20261202, 1100, "20M", "FT8"),
    ];
    let mut out = [0u8; 4096];
    let r = export_tqsl(&log, 0, b"W1BAW", true, &mut out).unwrap();
    assert_eq!(
        (
            r.records,
            r.skipped,
            r.first_skipped,
            r.through,
            r.remaining
        ),
        (3, 2, 2, 5, 0)
    );
    let t = text(&out, r.bytes);
    assert!(t.contains("<EOH>"));
    let calls: Vec<String> = {
        let mut rd = Reader::new(t.as_bytes());
        std::iter::from_fn(|| rd.next_record())
            .map(|q| q.base.call.as_str().to_string())
            .collect()
    };
    assert_eq!(calls, ["W2ABC", "G4ABC", "N1XYZ"]);
    // From a marker, and in pieces: each once, in order.
    let mut seen = Vec::new();
    let mut since = 0;
    loop {
        let mut small = [0u8; 200];
        let r = export_tqsl(&log, since, b"", false, &mut small).unwrap();
        let mut rd = Reader::new(&small[..r.bytes]);
        while let Some(q) = rd.next_record() {
            seen.push(q.base.call.as_str().to_string());
        }
        since = r.through;
        if r.remaining == 0 {
            break;
        }
    }
    assert_eq!(seen, ["W2ABC", "G4ABC", "N1XYZ"]);
    // The plain export still writes everything numbered.
    let r = export(&log, 0, b"", false, &mut out).unwrap();
    assert_eq!((r.records, r.skipped), (5, 0));
    // Errors carry over.
    let dup = [
        numbered(1, "W2ABC", 20261202, 900, "40M", "CW"),
        numbered(1, "W2ABC", 20261202, 901, "40M", "CW"),
    ];
    assert_eq!(
        export_tqsl(&dup, 0, b"", false, &mut out),
        Err(ExportError::DuplicateId(1))
    );
    assert_eq!(
        export_tqsl(&log, 0, b"", true, &mut out[..10]),
        Err(ExportError::BufferTooSmall)
    );
}

fn log() -> Vec<AwardQso> {
    vec![
        numbered(1, "K1ABC", 20261201, 120000, "20M", "CW"),
        numbered(2, "VE3ABC", 20261201, 130000, "20M", "SSB"),
        numbered(3, "G4ABC", 20261201, 235000, "40M", "FT8"),
        numbered(4, "G4ABC", 20261202, 1000, "40M", "FT8"),
        numbered(5, "DL1ABC", 20261202, 140000, "15M", "FT4"),
    ]
}

/// A download in the shape of a Club Log or QRZ export (made up).
const DOWNLOAD: &str = "Made-up export\n<ADIF_VER:5>3.1.4<EOH>\n\
<CALL:5>K1ABC<QSO_DATE:8>20261201<TIME_ON:4>1205<BAND:3>20m<MODE:2>CW<QSL_RCVD:1>Y<STATE:2>MA<DXCC:3>291<CQZ:1>5<EOR>\n\
<CALL:6>VE3ABC<QSO_DATE:8>20261201<TIME_ON:4>1300<FREQ:6>14.250<MODE:3>SSB<SUBMODE:3>USB<LOTW_QSL_RCVD:1>Y<EQSL_QSL_RCVD:1>Y<EOR>\n\
<CALL:5>G4ABC<QSO_DATE:8>20261202<TIME_ON:4>0005<BAND:3>40M<MODE:3>FT8<LOTW_QSL_RCVD:1>V<GRIDSQUARE:4>IO91<EOR>\n\
<CALL:6>DL1ABC<QSO_DATE:8>20261202<TIME_ON:4>1400<BAND:3>15M<MODE:4>MFSK<SUBMODE:3>FT4<QSL_RCVD:1>N<EOR>\n\
<CALL:5>ZS1AB<QSO_DATE:8>20261202<TIME_ON:4>1400<BAND:3>15M<MODE:2>CW<QSL_RCVD:1>Y<EOR>\n\
<CALL:5>K1ABC<QSO_DATE:8>20261201<TIME_ON:4>1300<BAND:3>20M<MODE:2>CW<QSL_RCVD:1>Y<EOR>\n";

#[test]
fn confirmations_applied() {
    let mut l = log();
    let r = confirm::apply(DOWNLOAD.as_bytes(), &mut l, QSL_CARD | QSL_LOTW | QSL_EQSL);
    assert_eq!(r.records, 6);
    assert_eq!(r.confirmations, 5);
    assert_eq!((r.card, r.lotw, r.eqsl), (1, 2, 1));
    // ZS1AB is not in the log; the second K1ABC is 55 minutes away.
    assert_eq!(r.unmatched, 2);
    assert_eq!(l[0].qsl, QSL_CARD);
    assert_eq!(l[0].state.as_bytes(), b"MA");
    assert_eq!((l[0].dxcc, l[0].cqz), (291, 5));
    assert_eq!(l[1].qsl, QSL_LOTW | QSL_EQSL);
    // Across midnight, the nearest of two contacts with G4ABC.
    assert_eq!(l[2].qsl, 0);
    assert_eq!(l[3].qsl, QSL_LOTW);
    assert_eq!(l[3].base.grid.as_bytes(), b"IO91");
    // N is not a confirmation.
    assert_eq!(l[4].qsl, 0);

    // Again: nothing new, never removed.
    let again = confirm::apply(DOWNLOAD.as_bytes(), &mut l, QSL_CARD | QSL_LOTW | QSL_EQSL);
    assert_eq!(
        (again.card, again.lotw, again.eqsl, again.already),
        (0, 0, 0, 3)
    );
    let off = "<CALL:5>K1ABC<QSO_DATE:8>20261201<TIME_ON:4>1200<BAND:3>20M<MODE:2>CW<QSL_RCVD:1>N<LOTW_QSL_RCVD:1>N<EOR>";
    confirm::apply(off.as_bytes(), &mut l, QSL_CARD | QSL_LOTW);
    assert_eq!(l[0].qsl, QSL_CARD);

    // Only the kinds trusted from this source.
    let mut l = log();
    let r = confirm::apply(DOWNLOAD.as_bytes(), &mut l, QSL_EQSL);
    assert_eq!((r.confirmations, r.card, r.lotw, r.eqsl), (1, 0, 0, 1));
    assert_eq!(l[1].qsl, QSL_EQSL);
    let r = confirm::apply(DOWNLOAD.as_bytes(), &mut l, 0);
    assert_eq!((r.records, r.confirmations), (6, 0));
}

#[test]
fn headerless_reads_the_same() {
    let body = &DOWNLOAD[DOWNLOAD.find("<EOH>").unwrap() + 5..];
    let (mut a, mut b) = (log(), log());
    let ra = confirm::apply(DOWNLOAD.as_bytes(), &mut a, QSL_CARD | QSL_LOTW);
    let rb = confirm::apply(body.as_bytes(), &mut b, QSL_CARD | QSL_LOTW);
    assert_eq!(ra, rb);
    assert_eq!(a, b);
}

#[test]
fn confirmations_reach_the_awards() {
    let t = table();
    let mut l = log();
    let mut before = Awards::<64, 16, 16, 8>::new();
    for q in &l {
        before.add(q, Some(&t));
    }
    assert_eq!(before.dxcc_current(Slot::Mixed, true), 0);
    confirm::apply(DOWNLOAD.as_bytes(), &mut l, QSL_CARD | QSL_LOTW | QSL_EQSL);
    let mut after = Awards::<64, 16, 16, 8>::new();
    for q in &l {
        after.add(q, Some(&t));
    }
    // USA by card, Canada and England by LoTW; eQSL not taken for DXCC.
    assert_eq!(after.dxcc_current(Slot::Mixed, true), 3);
    assert_eq!(after.dxcc_current(Slot::Mixed, false), 4);
    assert_eq!(after.count(Award::Was, Slot::Mixed, true), 1);
}

/// Every cut and random corruption of the download: no panic, and never
/// a confirmation bit taken away.
#[test]
fn fuzz() {
    let base = DOWNLOAD.as_bytes();
    for cut in 0..=base.len() {
        let mut l = log();
        let r = confirm::apply(&base[..cut], &mut l, 7);
        assert!(r.confirmations <= r.records);
    }
    let mut seed = 0xC0FFEEu32;
    let mut rnd = move || {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        seed
    };
    let alphabet = b"<>:0123456789EORHYVNabc";
    for _ in 0..5000 {
        let mut t = base.to_vec();
        for _ in 0..(rnd() % 8 + 1) {
            let i = rnd() as usize % t.len();
            t[i] = alphabet[rnd() as usize % alphabet.len()];
        }
        let mut l = log();
        for q in l.iter_mut() {
            q.qsl = QSL_CARD;
        }
        confirm::apply(&t, &mut l, 7);
        assert!(l.iter().all(|q| q.qsl & QSL_CARD != 0));
        let mut out = [0u8; 300];
        let _ = export_tqsl(&l, 0, b"W1BAW", true, &mut out);
    }
}

#[test]
fn tqsl_from_file_text_matches_memory() {
    let mut sat = numbered(4, "K2DEF", 20261202, 1500, "2M", "FM");
    sat.prop.set_upper(b"SAT");
    let mut sat_ok = numbered(6, "K3GHI", 20261202, 1700, "70CM", "FM");
    sat_ok.prop.set_upper(b"SAT");
    sat_ok.sat.set_upper(b"SO-50");
    let log = [
        numbered(1, "W2ABC", 20261202, 900, "40M", "CW"),
        numbered(3, "G4ABC", 20261202, 1100, "20M", "FT8"),
        sat,
        numbered(5, "N1XYZ", 20261202, 1600, "20M", "SSB"),
        sat_ok,
    ];
    let mut file = [0u8; 4096];
    let f = export(&log, 0, b"W1BAW", true, &mut file).unwrap();
    let file = &file[..f.bytes];
    for since in [0, 1, 3, 4, 6] {
        for cap in [120usize, 200, 400, 4096] {
            for header in [false, true] {
                let mut a = vec![0u8; cap];
                let mut b = vec![0u8; cap];
                let ra = export_tqsl(&log, since, b"W1BAW", header, &mut a);
                let rb =
                    awards::sync::export::export_tqsl_adif(file, since, b"W1BAW", header, &mut b);
                assert_eq!(ra, rb, "since {since} cap {cap} header {header}");
                if let (Ok(ra), Ok(_)) = (ra, rb) {
                    assert_eq!(&a[..ra.bytes], &b[..ra.bytes]);
                }
            }
        }
    }
    // Out of order and duplicate numbers in a file are refused.
    let bad = "<CALL:5>W2ABC<QSO_DATE:8>20261202<TIME_ON:4>0900<BAND:3>40M<MODE:2>CW<APP_SHACKBOX_ID:1>2<EOR>\
<CALL:5>W2ABC<QSO_DATE:8>20261202<TIME_ON:4>0901<BAND:3>40M<MODE:2>CW<APP_SHACKBOX_ID:1>1<EOR>";
    let mut out = [0u8; 1024];
    assert_eq!(
        awards::sync::export::export_tqsl_adif(bad.as_bytes(), 0, b"", false, &mut out),
        Err(ExportError::OutOfOrder(1))
    );
}
