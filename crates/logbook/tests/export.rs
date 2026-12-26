//! Log export to the upload formats (LOG app, order part 5): plain ADIF by
//! date range, POTA, WWFF, SOTA and TQSL. Tests the pure logic; the LOG app
//! loops over the tidied records and, for the grouped formats, once per
//! group. Each export is read back by the crate's own reader and checked.

use logbook::adif::Reader;
use logbook::export::{
    in_range, pota_required, write_header, write_record, wwff_filename, Format, PotaField, Written,
};
use logbook::merge::{keep, Resolver, Slot};
use logbook::record::Record;

fn contact(id: u32, call: &[u8], date: u32, time: u32, hz: u32, mode: &[u8]) -> Record {
    let mut r = Record::new();
    r.id = id;
    r.call.set_upper(call);
    r.date = date;
    r.time = time;
    r.set_freq(hz);
    r.mode.set_upper(mode);
    r.rst_sent.set(b"599");
    r.rst_rcvd.set(b"599");
    r
}

fn written_len(w: Written) -> usize {
    match w {
        Written::Bytes(n) => n,
        other => panic!("expected bytes, got {other:?}"),
    }
}

// ---- date range ----

#[test]
fn date_range_is_inclusive_and_open_bounds_are_zero() {
    assert!(in_range(20261225, 20261201, 20261231));
    assert!(in_range(20261201, 20261201, 20261231)); // low edge
    assert!(in_range(20261231, 20261201, 20261231)); // high edge
    assert!(!in_range(20261130, 20261201, 20261231));
    assert!(!in_range(20270101, 20261201, 20261231));
    // Open bounds.
    assert!(in_range(20200101, 0, 20261231));
    assert!(in_range(20991231, 20261201, 0));
    assert!(in_range(20261225, 0, 0));
}

// ---- POTA required fields and refusal reason ----

#[test]
fn pota_required_names_the_missing_field() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"FT8");
    r.set_my_park(b"US-1234");
    r.station_callsign.set_upper(b"K2XYZ");
    assert_eq!(pota_required(&r, b""), Ok(()));

    // STATION_CALLSIGN comes from my_call when the record has none.
    let mut no_stn = r;
    no_stn.station_callsign.set(b"");
    assert_eq!(pota_required(&no_stn, b"K2XYZ"), Ok(()));
    assert_eq!(pota_required(&no_stn, b""), Err(PotaField::StationCall));

    let mut no_call = r;
    no_call.call.set(b"");
    assert_eq!(pota_required(&no_call, b""), Err(PotaField::Call));

    let mut no_date = r;
    no_date.date = 0;
    assert_eq!(pota_required(&no_date, b""), Err(PotaField::Date));

    let mut no_band = r;
    no_band.set_freq(0);
    assert_eq!(pota_required(&no_band, b""), Err(PotaField::Band));

    let mut no_mode = r;
    no_mode.mode.set(b"");
    assert_eq!(pota_required(&no_mode, b""), Err(PotaField::Mode));

    let mut no_park = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"FT8");
    no_park.station_callsign.set_upper(b"K2XYZ");
    assert_eq!(pota_required(&no_park, b""), Err(PotaField::MyPark));
}

// ---- WWFF file name ----

#[test]
fn wwff_filename_is_call_at_reference_date() {
    let mut out = [0u8; 64];
    let n = wwff_filename(b"K1ABC", b"KFF-1234", 20261225, &mut out).unwrap();
    assert_eq!(&out[..n], b"K1ABC@KFF-123420261225.adi");

    // A buffer too small is refused, not truncated.
    let mut tiny = [0u8; 8];
    assert_eq!(
        wwff_filename(b"K1ABC", b"KFF-1234", 20261225, &mut tiny),
        None
    );
}

// ---- plain ADIF (full), read back by the crate's reader ----

#[test]
fn full_export_header_is_adif_318() {
    let mut out = [0u8; 128];
    let n = write_header(Format::Full, &mut out).unwrap();
    let head = &out[..n];
    assert!(
        head.windows(14).any(|w| w == b"<ADIF_VER:5>3."),
        "header missing ADIF_VER"
    );
    assert!(
        head.windows(5).any(|w| w == b"3.1.8"),
        "header is not ADIF 3.1.8"
    );
}

#[test]
fn full_export_round_trips_through_the_reader() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"FT8");
    r.grid.set_upper(b"FN42");
    r.name.set(b"PAT");
    let mut out = [0u8; 512];
    let n = written_len(write_record(&r, Format::Full, b"K2XYZ", &mut out));

    let mut rd = Reader::new(&out[..n]);
    let q = rd.next_record().expect("one record");
    assert_eq!(q.call.as_bytes(), b"K1ABC");
    assert_eq!(q.date, 20261225);
    assert_eq!(q.time, 143000);
    assert_eq!(q.band.as_bytes(), b"20M");
    assert_eq!(q.mode.as_bytes(), b"FT8");
    assert_eq!(q.grid.as_bytes(), b"FN42");
    assert_eq!(q.name.as_bytes(), b"PAT");
    assert!(rd.next_record().is_none());
    // STATION_CALLSIGN was written from my_call.
    assert!(out[..n].windows(5).any(|w| w == b"K2XYZ"));
}

#[test]
fn too_small_a_buffer_is_reported_not_truncated() {
    let r = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"FT8");
    let mut tiny = [0u8; 8];
    assert!(matches!(
        write_record(&r, Format::Full, b"K2XYZ", &mut tiny),
        Written::TooSmall
    ));
}

// ---- POTA ----

#[test]
fn pota_export_carries_my_sig_and_is_read_back() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"FT8");
    r.set_my_park(b"US-1234");
    let mut out = [0u8; 512];
    let n = written_len(write_record(&r, Format::Pota, b"K2XYZ", &mut out));
    let text = &out[..n];
    assert!(contains(text, b"<MY_SIG:4>POTA"), "no MY_SIG POTA");
    assert!(contains(text, b"<MY_SIG_INFO:7>US-1234"), "no MY_SIG_INFO");
    // The crate reader reads MY_SIG POTA into my_park.
    let mut rd = Reader::new(text);
    let q = rd.next_record().expect("one record");
    assert_eq!(q.my_park.as_bytes(), b"US-1234");
}

// ---- SOTA ----

#[test]
fn sota_export_carries_both_sota_refs() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"CW");
    r.set_my_sota(b"W1/HA-001");
    r.set_their_sota(b"W2/GC-002");
    let mut out = [0u8; 512];
    let n = written_len(write_record(&r, Format::Sota, b"K2XYZ", &mut out));
    let text = &out[..n];
    assert!(
        contains(text, b"<MY_SOTA_REF:9>W1/HA-001"),
        "no MY_SOTA_REF"
    );
    assert!(contains(text, b"<SOTA_REF:9>W2/GC-002"), "no SOTA_REF");
}

// ---- WWFF ----

#[test]
fn wwff_export_carries_the_wwff_sig() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"SSB");
    r.set_my_wwff(b"KFF-1234");
    let mut out = [0u8; 512];
    let n = written_len(write_record(&r, Format::Wwff, b"K2XYZ", &mut out));
    let text = &out[..n];
    assert!(contains(text, b"<MY_SIG:4>WWFF"), "no MY_SIG WWFF");
    assert!(contains(text, b"<MY_SIG_INFO:8>KFF-1234"), "no MY_SIG_INFO");
}

// ---- TQSL (only what LoTW takes) ----

#[test]
fn tqsl_leaves_out_a_contact_lotw_counts_for_nothing() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"FM");
    r.prop_mode.set_upper(b"RPT"); // worked through a repeater
    let mut out = [0u8; 512];
    assert!(matches!(
        write_record(&r, Format::Tqsl, b"K2XYZ", &mut out),
        Written::Skipped
    ));
}

#[test]
fn tqsl_drops_a_prop_mode_lotw_does_not_know_but_keeps_the_contact() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 50_125_000, b"SSB");
    r.prop_mode.set_upper(b"LOS");
    let mut out = [0u8; 512];
    let n = written_len(write_record(&r, Format::Tqsl, b"K2XYZ", &mut out));
    let text = &out[..n];
    assert!(contains(text, b"<CALL:5>K1ABC"), "contact dropped");
    assert!(!contains(text, b"<PROP_MODE:"), "PROP_MODE LOS was kept");
}

#[test]
fn tqsl_keeps_sat_with_its_name() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 145_900_000, b"FM");
    r.prop_mode.set_upper(b"SAT");
    r.sat_name.set_upper(b"SO-50");
    let mut out = [0u8; 512];
    let n = written_len(write_record(&r, Format::Tqsl, b"K2XYZ", &mut out));
    let text = &out[..n];
    assert!(contains(text, b"<PROP_MODE:3>SAT"), "no PROP_MODE SAT");
    assert!(contains(text, b"<SAT_NAME:5>SO-50"), "no SAT_NAME");
}

#[test]
fn tqsl_drops_sat_without_a_name() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 145_900_000, b"FM");
    r.prop_mode.set_upper(b"SAT"); // no SAT_NAME: LoTW refuses the pairing
    let mut out = [0u8; 512];
    let n = written_len(write_record(&r, Format::Tqsl, b"K2XYZ", &mut out));
    let text = &out[..n];
    assert!(contains(text, b"<CALL:5>K1ABC"), "contact dropped");
    assert!(!contains(text, b"<PROP_MODE:"), "unpaired SAT was kept");
}

#[test]
fn tqsl_leaves_out_a_mode_lotw_has_no_name_for() {
    // A mode service_mode() cannot map: LoTW cannot match it.
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"PSK");
    r.submode.set_upper(b"PSK125"); // service_mode: None for PSK125
    let mut out = [0u8; 512];
    assert!(matches!(
        write_record(&r, Format::Tqsl, b"K2XYZ", &mut out),
        Written::Skipped
    ));
}

#[test]
fn tqsl_normal_contact_uses_the_lotw_mode_name() {
    let mut r = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"MFSK");
    r.submode.set_upper(b"FT4");
    let mut out = [0u8; 512];
    let n = written_len(write_record(&r, Format::Tqsl, b"K2XYZ", &mut out));
    assert!(contains(&out[..n], b"<MODE:3>FT4"), "LoTW mode not FT4");
}

// ---- tie it together: a journal with an edit and a delete, exported ----

#[test]
fn export_follows_the_resolver_newest_revision_and_not_deleted() {
    // id 1: logged, then edited (rev 1 wins). id 2: logged, then deleted.
    let mut rev0 = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"FT8");
    rev0.rev = 0;
    let mut rev1 = contact(1, b"K1ABC", 20261225, 143000, 14_074_000, b"FT8");
    rev1.rev = 1;
    rev1.name.set(b"PAT");
    let mut gone0 = contact(2, b"K2XYZ", 20261225, 150000, 7_074_000, b"FT8");
    gone0.rev = 0;
    let mut gone1 = contact(2, b"K2XYZ", 20261225, 150000, 7_074_000, b"FT8");
    gone1.rev = 1;
    gone1.deleted = true;
    let recs = [rev0, rev1, gone0, gone1];

    let mut slots = [Slot::EMPTY; 64];
    let mut res = Resolver::new(&mut slots);
    for r in &recs {
        assert!(res.observe(r.id, r.rev, r.deleted));
    }

    let mut out = [0u8; 2048];
    let mut pos = 0;
    let mut written = 0;
    for r in &recs {
        if !keep(&res, r) {
            continue;
        }
        let n = written_len(write_record(r, Format::Full, b"K2XYZ", &mut out[pos..]));
        pos += n;
        written += 1;
    }
    assert_eq!(written, 1, "only the winning, non-deleted contact exports");

    let mut rd = Reader::new(&out[..pos]);
    let q = rd.next_record().expect("one record");
    assert_eq!(q.call.as_bytes(), b"K1ABC");
    assert_eq!(q.name.as_bytes(), b"PAT", "the edited revision exported");
    assert!(rd.next_record().is_none());
}

fn contains(hay: &[u8], needle: &[u8]) -> bool {
    hay.windows(needle.len()).any(|w| w == needle)
}
