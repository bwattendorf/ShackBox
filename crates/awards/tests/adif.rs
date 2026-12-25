mod common;

use awards::adif::{
    tqsl_ready, write_header, write_record, write_tqsl_record, Fields, Item, Reader, TqslProblem,
};
use awards::sync::export::export_tqsl;
use awards::{AwardQso, QSL_CARD, QSL_EQSL, QSL_LOTW};
use common::*;

/// The PROP_MODE the TQSL record carries for `q`, or `None` when it writes
/// none (round-tripped through the reader).
fn tqsl_prop(q: &AwardQso) -> Option<Vec<u8>> {
    let mut buf = [0u8; 512];
    let n = write_tqsl_record(q, b"N0CALL", &mut buf).unwrap();
    let got = Reader::new(&buf[..n]).next_record().unwrap();
    let p = got.prop.as_bytes();
    (!p.is_empty()).then(|| p.to_vec())
}

// The TQSL file carries a PROP_MODE only when it is one of ARRL's LoTW
// enumeration; LOS, GWAVE and anything else are dropped (the contact still
// goes in without the field). ARRL "Propagation Mode" enumeration, read
// 2026-12-25 from lotw.arrl.org / adif.org: no LOS or GWAVE.
#[test]
fn tqsl_writes_only_arrl_known_prop_modes() {
    let mk = |p: &[u8]| {
        let mut q = qso("K1ABC", 20261215, 134502, "20M", "SSB");
        q.prop.set(p);
        q.sat.set(b"AO-91"); // so a SAT value is still signable
        q
    };
    for p in [&b"ES"[..], b"SAT", b"EME", b"TR", b"F2", b"AUR", b"MS"] {
        assert_eq!(
            tqsl_prop(&mk(p)).as_deref(),
            Some(p),
            "{p:?} should be kept"
        );
    }
    for p in [&b"LOS"[..], b"GWAVE", b"XYZ", b"INTERNET"] {
        assert_eq!(tqsl_prop(&mk(p)), None, "{p:?} should be dropped");
    }
}

// A contact made through a repeater, the internet, EchoLink or IRLP is left
// out of the TQSL file entirely (counted in `skipped`): the ARRL awards do
// not count relayed contacts.
#[test]
fn tqsl_leaves_out_relayed_contacts() {
    let mut log = vec![];
    for (i, p) in [&b"RPT"[..], b"INTERNET", b"ECH", b"IRL", b"ES"]
        .iter()
        .enumerate()
    {
        let mut q = qso("K1ABC", 20261215, 134502 + i as u32, "20M", "SSB");
        q.id = i as u32 + 1;
        q.prop.set(p);
        log.push(q);
    }
    let mut out = [0u8; 4096];
    let r = export_tqsl(&log, 0, b"N0CALL", true, &mut out).unwrap();
    assert_eq!(r.records, 1, "only the ES contact is signable");
    assert_eq!(r.skipped, 4, "the four relayed contacts are left out");
    assert_eq!(tqsl_ready(&log[0]), Err(TqslProblem::Relayed));
    assert_eq!(tqsl_ready(&log[2]), Err(TqslProblem::Relayed)); // ECH
    assert!(tqsl_ready(&log[4]).is_ok()); // ES
}

fn full() -> AwardQso {
    let mut q = qso("ve3/n0call/p", 20261215, 134502, "", "ft8");
    q.base.set_freq(50_313_000);
    q.base.rst_sent.set(b"-10");
    q.base.rst_rcvd.set(b"-15");
    q.base.name.set(b"Ann <& Bob>");
    q.base.grid.set_upper(b"fn03ab");
    q.id = 4242;
    q.dxcc = 1;
    q.cqz = 4;
    q.ituz = 9;
    q.cont.set(b"NA");
    q.state.set(b"ON");
    q.iota.set(b"NA-001");
    q.pota.set(b"VE-0001,VE-0002@CA-ON");
    q.my_pota.set(b"K-1234");
    q.sota.set(b"VE2/ER-001");
    q.my_sota.set(b"W1/HA-001");
    q.vucc.set(b"FN03,FN04");
    q.prop.set(b"ES");
    q.qsl = QSL_CARD | QSL_LOTW | QSL_EQSL;
    q.base.their_park.set(b"VE-0001");
    q.base.my_park.set(b"K-1234");
    q
}

#[test]
fn a_record_written_then_read_back_is_the_same() {
    let mut buf = [0u8; 1024];
    for q in [full(), qso("N0CALL", 20260101, 0, "2M", "FM")] {
        let n = write_record(&q, b"N0CALL", &mut buf).unwrap();
        let mut r = Reader::new(&buf[..n]);
        assert_eq!(r.next_record(), Some(q));
        assert_eq!(r.next_record(), None);
    }
}

#[test]
fn a_record_too_big_for_the_buffer_is_refused_whole() {
    let q = full();
    let mut buf = [0u8; 1024];
    let n = write_record(&q, b"N0CALL", &mut buf).unwrap();
    for cap in [0, 1, n / 2, n - 1] {
        assert_eq!(
            write_record(&q, b"N0CALL", &mut buf[..cap]),
            None,
            "cap {cap}"
        );
    }
    let mut h = [0u8; 100];
    let hn = write_header(&mut h).unwrap();
    assert!(h[..hn].ends_with(b"<EOH>\n"));
    assert_eq!(write_header(&mut h[..hn - 1]), None);
}

#[test]
fn reads_other_programs_spellings() {
    // Lower-case names, type letters in tags, a header with text and a
    // stray "<", four-digit time, SIG/SIG_INFO for POTA, V as confirmed,
    // a band and no frequency, unknown fields.
    let text = b"Exported <by> something\n<adif_ver:5>3.1.4 <eoh>\n\
        <call:5>k1abc <qso_date:8:d>20261201 <time_on:4>1234 <band:3>20m <mode:3>SSB \
        <sig:4>POTA <sig_info:6>k-0001 <my_sig:4>pota <my_sig_info:6>K-1234 \
        <qsl_rcvd:1>V <lotw_qsl_rcvd:1>N <eqsl_qsl_rcvd:1>Y <app_other_x:3>abc \
        <cqz:2>05 <ituz:3>100 <dxcc:3>291 <eor>\n";
    let mut r = Reader::new(text);
    let q = r.next_record().unwrap();
    assert_eq!(q.base.call.as_bytes(), b"K1ABC");
    assert_eq!(q.base.time, 123400);
    assert_eq!(q.base.band.as_bytes(), b"20M");
    assert_eq!(q.pota.as_bytes(), b"K-0001");
    assert_eq!(q.my_pota.as_bytes(), b"K-1234");
    assert_eq!(q.base.their_park.as_bytes(), b"K-0001");
    assert_eq!(q.qsl, QSL_CARD | QSL_EQSL);
    assert_eq!(q.cqz, 5);
    assert_eq!(q.ituz, 0, "out of range zone is dropped");
    assert_eq!(q.dxcc, 291);
    assert_eq!(r.next_record(), None);
}

/// MODE and SUBMODE as ADIF 3.1.8 lists them (III.B.10, III.B.25,
/// https://adif.org/318/ADIF_318.htm): FT4 is MFSK/FT4, DMR is
/// DIGITALVOICE/DMR, USB is SSB/USB; and they read back to the log's name.
#[test]
fn modes_are_written_with_their_adif_submode_and_read_back() {
    let mut buf = [0u8; 1024];
    for (ours, want) in [
        ("FT4", "<MODE:4>MFSK <SUBMODE:3>FT4 "),
        ("DMR", "<MODE:12>DIGITALVOICE <SUBMODE:3>DMR "),
        ("USB", "<MODE:3>SSB <SUBMODE:3>USB "),
        ("FT8", "<MODE:3>FT8 "),
    ] {
        let q = qso("K1ABC", 20261220, 120000, "20M", ours);
        let n = write_record(&q, b"N0CALL", &mut buf).unwrap();
        let text = String::from_utf8_lossy(&buf[..n]).to_string();
        assert!(text.contains(want), "{ours}: {text}");
        assert_eq!(Reader::new(&buf[..n]).next_record(), Some(q), "{ours}");
    }
    let other = b"<CALL:5>K1ABC <QSO_DATE:8>20261220 <TIME_ON:4>1200 <BAND:2>2m \
        <MODE:12>DIGITALVOICE <SUBMODE:4>C4FM <EOR>";
    let q = Reader::new(other).next_record().unwrap();
    assert_eq!(q.base.mode.as_bytes(), b"C4FM");
}

#[test]
fn pota_ref_wins_over_sig_info() {
    let text = b"<CALL:5>K1ABC<POTA_REF:13>K-0001,K-0002<SIG:4>POTA<SIG_INFO:6>K-9999<EOR>";
    let q = Reader::new(text).next_record().unwrap();
    assert_eq!(q.pota.as_bytes(), b"K-0001,K-0002");
    assert_eq!(q.base.their_park.as_bytes(), b"K-0001");
}

#[test]
fn a_record_cut_short_is_not_returned() {
    let mut buf = [0u8; 1024];
    let n = write_record(&full(), b"N0CALL", &mut buf).unwrap();
    for cut in 0..n - 2 {
        let mut r = Reader::new(&buf[..cut]);
        assert_eq!(r.next_record(), None, "cut at {cut}");
    }
}

#[test]
fn field_lengths_count_bytes_so_values_may_hold_anything() {
    let text = b"<NAME:9>a<b>c<EOR> <CALL:5>K1ABC<EOR>";
    let items: Vec<_> = Fields::new(text).collect();
    assert_eq!(items[0], Item::Field(b"NAME", b"a<b>c<EOR"));
    assert_eq!(items[1], Item::Field(b"CALL", b"K1ABC"));
    assert_eq!(items[2], Item::Eor);
    assert_eq!(items.len(), 3, "the record of the NAME value never ends");
}

#[test]
fn random_bytes_never_panic() {
    let mut seed = 0x9e37_79b9u32;
    let mut rnd = || {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        seed
    };
    let mut buf = [0u8; 1024];
    let n = write_record(&full(), b"N0CALL", &mut buf).unwrap();
    for _ in 0..5000 {
        let mut b = buf[..n].to_vec();
        for _ in 0..(rnd() % 6) {
            let i = rnd() as usize % b.len();
            b[i] = rnd() as u8;
        }
        let mut r = Reader::new(&b);
        while r.next_record().is_some() {}
    }
}
