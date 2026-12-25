//! The journal: CRC-32, writing a record as one ADIF line, and the
//! chunk-fed reader that skips what is broken.

use logbook::journal::{crc32, write_record, JournalReader, MAX_RECORD};
use logbook::record::{Record, TimeSrc, CONF_CARD, CONF_EQSL, CONF_LOTW};

// A deterministic record from a seed, so a test can make 50,000 without
// holding them all: write them, read them back, and compare the k-th read
// to make(k). Each is a realistic single contact (one kind of activity),
// so every one stays well under 512 bytes; across the corpus every field of
// point 1 is exercised. The every-field round trip (which needs all fields
// at once, over 512 bytes) is a separate test with a bigger buffer.
fn make(i: u32) -> Record {
    let mut r = Record::new();
    r.id = i + 1;
    r.rev = (i % 3) as u16;
    r.deleted = i.is_multiple_of(97);
    r.tsrc = match i % 4 {
        0 => TimeSrc::Gps,
        1 => TimeSrc::Net,
        2 => TimeSrc::Held,
        _ => TimeSrc::Manual,
    };
    // A call built from the seed (letters and digits, 3..=6 long).
    let mut call = [0u8; 6];
    let n = 4 + (i % 3) as usize;
    call[0] = b'K';
    call[1] = b'A' + (i % 26) as u8;
    call[2] = b'0' + (i % 10) as u8;
    for (k, c) in call.iter_mut().enumerate().take(n).skip(3) {
        *c = b'A' + ((i / 26 + k as u32) % 26) as u8;
    }
    r.call.set_upper(&call[..n]);
    r.date = 20260000 + 100 * (1 + i % 12) + 1 + i % 28;
    r.time = 10000 * (i % 24) + 100 * (i % 60) + i % 60;
    r.set_freq(14_000_000 + (i % 350_000));
    match i % 6 {
        0 => {
            r.mode.set_upper(b"CW");
        }
        1 => {
            r.mode.set_upper(b"FT8");
        }
        2 => {
            r.mode.set_upper(b"SSB");
            r.submode.set_upper(b"USB");
        }
        3 => {
            r.mode.set_upper(b"DIGITALVOICE");
            r.submode.set_upper(b"DMR");
        }
        4 => {
            r.mode.set_upper(b"MFSK");
            r.submode.set_upper(b"FT4");
        }
        _ => {
            r.mode.set_upper(b"RTTY");
        }
    }
    r.rst_sent.set(b"599");
    r.rst_rcvd.set(b"579");
    r.grid.set_upper(b"FN42");
    r.station_callsign.set_upper(b"K1ABC");
    r.my_gridsquare.set_upper(b"FN42");

    // One kind of activity per contact, so the line stays realistic (under a
    // card sector); the heavier fields are spread across the variants so the
    // corpus still exercises every one.
    match i % 8 {
        0 => {
            r.set_their_park(b"US-1234");
            r.state.set_upper(b"MA");
            r.dxcc = 291;
        }
        1 => {
            r.set_my_park(b"US-5678");
            r.set_their_park(b"US-1234"); // park to park
        }
        2 => {
            r.set_their_sota(b"W1/AM-001");
            r.set_my_sota(b"W1/MB-002"); // fills my_sota_ref + my_sig pair
            r.my_state.set_upper(b"MA");
        }
        3 => {
            r.set_their_wwff(b"KFF-0001");
            r.set_my_wwff(b"KFF-1234");
        }
        4 => {
            r.prop_mode.set_upper(b"SAT");
            r.sat_name.set_upper(b"AO-91");
            r.set_freq_rx(145_900_000);
        }
        5 => {
            r.prop_mode.set_upper(b"RPT");
            r.tx_pwr.set(b"5");
            r.operator.set_upper(b"K1XYZ");
            r.my_dxcc = 291;
        }
        6 => {
            r.name.set(b"Pat");
            r.vucc_grids.set_upper(b"FN42,FN43");
            r.iota.set_upper(b"NA-001");
            r.cq_zone = 5;
            r.itu_zone = 8;
            r.cont.set_upper(b"NA");
            r.comment.set(b"nice signal");
        }
        _ => {
            r.cnty.set(b"MA,Franklin");
            r.contest_id.set_upper(b"CQ-WW-CW");
            r.my_cnty.set(b"MA,Hampshire");
            r.my_iota.set_upper(b"NA-001");
            r.my_cq_zone = 5;
            r.my_itu_zone = 8;
        }
    }
    if i.is_multiple_of(2) {
        r.conf |= CONF_CARD;
    }
    if i.is_multiple_of(3) {
        r.conf |= CONF_LOTW;
    }
    if i.is_multiple_of(5) {
        r.conf |= CONF_EQSL;
    }
    r
}

fn write_all(n: u32) -> Vec<u8> {
    let mut file = Vec::new();
    let mut line = [0u8; MAX_RECORD];
    for i in 0..n {
        let r = make(i);
        // A realistic single contact fits in one card sector: the writer is
        // given only a MAX_RECORD buffer, so None here would mean too big.
        let len = write_record(&r, &mut line).expect("a realistic contact fits in a sector");
        file.extend_from_slice(&line[..len]);
    }
    file
}

#[test]
fn crc32_matches_a_known_vector() {
    // The CRC-32 of "123456789" is 0xCBF43926 (the standard check value).
    assert_eq!(crc32(b"123456789"), 0xCBF4_3926);
    assert_eq!(crc32(b""), 0);
}

#[test]
fn fifty_thousand_records_round_trip() {
    const N: u32 = 50_000;
    let file = write_all(N);
    // Average and worst line length, for the report.
    let worst = {
        let mut line = [0u8; MAX_RECORD];
        (0..N)
            .map(|i| write_record(&make(i), &mut line).unwrap())
            .max()
            .unwrap()
    };
    let avg = file.len() / N as usize;
    eprintln!(
        "record bytes: average {avg}, worst {worst}; file {} bytes",
        file.len()
    );

    // Read back, 512 bytes at a time, and in random chunk sizes.
    for &chunk in &[512usize, 1, 7, 200, 511, 513, 4096] {
        let mut buf = [0u8; 1024];
        let mut r = JournalReader::new(&mut buf);
        let mut k = 0u32;
        let mut pos = 0;
        while pos < file.len() {
            let end = (pos + chunk).min(file.len());
            r.feed(&file[pos..end], |rec| {
                assert_eq!(*rec, make(k), "record {k} differs (chunk {chunk})");
                k += 1;
            });
            pos = end;
        }
        r.finish();
        assert_eq!(k, N, "chunk {chunk}: read {k} of {N}");
        assert_eq!(r.skipped(), 0, "chunk {chunk}: skipped some");
    }
}

#[test]
fn a_cut_loses_only_the_last_record() {
    // Three records, then the file cut at every byte of the last one: the
    // first two always read back; the third reads back once its `<EOR>` is
    // present (the trailing CR LF is cosmetic), and is dropped before that.
    let file = write_all(3);
    let mut line = [0u8; MAX_RECORD];
    let r0 = write_record(&make(0), &mut line).unwrap();
    let r1 = write_record(&make(1), &mut line).unwrap();
    let two = r0 + r1; // bytes of the first two records
                       // The third record is complete at its `<EOR>`, which ends two bytes
                       // before the file's end (the final CR LF).
    let eor3_end = file.len() - 2;

    for cut in two..=file.len() {
        let mut buf = [0u8; 1024];
        let mut r = JournalReader::new(&mut buf);
        let mut got = Vec::new();
        r.feed(&file[..cut], |rec| got.push(*rec));
        r.finish();
        let want = if cut >= eor3_end { 3 } else { 2 };
        assert_eq!(got.len(), want, "cut at {cut}");
        assert_eq!(got[0], make(0));
        assert_eq!(got[1], make(1));
        if want == 3 {
            assert_eq!(got[2], make(2));
        }
    }
}

#[test]
fn corruption_never_panics_and_never_accepts_a_wrong_record() {
    // A file of records (each with its CRC). Flip, drop and insert bytes at
    // random; whatever comes out must be a record we actually wrote,
    // byte-for-byte: the check field catches every change.
    let good: Vec<Record> = (0..40).map(make).collect();
    let file = write_all(40);
    let mut state: u64 = 0x1234_5678_9abc_def0;
    let mut rng = || {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        state
    };
    for _ in 0..10_000 {
        let mut c = file.clone();
        let hits = 1 + (rng() % 6);
        for _ in 0..hits {
            if c.is_empty() {
                break;
            }
            let at = (rng() as usize) % c.len();
            match rng() % 3 {
                0 => c[at] ^= 1 << (rng() % 8), // flip a bit
                1 => {
                    c.remove(at);
                } // drop a byte
                _ => c.insert(at, (rng() % 256) as u8), // insert a byte
            }
        }
        let mut buf = [0u8; 1024];
        let mut r = JournalReader::new(&mut buf);
        let mut out = Vec::new();
        for part in c.chunks(64) {
            r.feed(part, |rec| out.push(*rec));
        }
        r.finish();
        // Every record read must be one we wrote (no field silently wrong).
        for rec in &out {
            assert!(
                good.iter().any(|g| g == rec),
                "a corrupted record was accepted"
            );
        }
    }
}

#[test]
fn an_unnumbered_third_party_record_is_accepted() {
    // No APP_SHACKBOX_* fields, no check: must be read whole.
    let adif = b"<CALL:5>K1ABC <QSO_DATE:8>20261225 <TIME_ON:6>120000 \
                 <BAND:3>20M <MODE:2>CW <EOR>\r\n";
    // The import reader takes a record with no check; our journal reader
    // refuses it (a corruption could have stripped the check).
    let mut buf = [0u8; 1024];
    let mut r = JournalReader::lenient(&mut buf);
    let mut got = Vec::new();
    r.feed(adif, |rec| got.push(*rec));
    r.finish();
    assert_eq!(got.len(), 1);
    assert_eq!(got[0].call.as_bytes(), b"K1ABC");
    assert_eq!(got[0].date, 20261225);
    assert_eq!(r.skipped(), 0);

    let mut buf2 = [0u8; 1024];
    let mut strict = JournalReader::new(&mut buf2);
    let mut n = 0;
    strict.feed(adif, |_| n += 1);
    strict.finish();
    assert_eq!(n, 0, "our journal reader needs the check field");
    assert_eq!(strict.skipped(), 1);
}

#[test]
fn a_header_and_blank_lines_are_passed_over() {
    let adif = b"ShackBox log\n<ADIF_VER:5>3.1.8 <PROGRAMID:14>shackbox-modes <EOH>\n\n\r\n\
                 <CALL:5>K1ABC <MODE:2>CW <APP_SHACKBOX_ID:1>1 <APP_SHACKBOX_REV:1>0 \
                 <APP_SHACKBOX_TSRC:1>G";
    // Finish the record with a correct check so it is accepted.
    let mut r = Record::new();
    r.call.set_upper(b"K1ABC");
    r.mode.set_upper(b"CW");
    r.id = 1;
    r.tsrc = TimeSrc::Gps;
    let mut line = [0u8; MAX_RECORD];
    let n = write_record(&r, &mut line).unwrap();
    let mut file = Vec::new();
    file.extend_from_slice(
        b"ShackBox log\n<ADIF_VER:5>3.1.8 <PROGRAMID:14>shackbox-modes <EOH>\n\n",
    );
    file.extend_from_slice(&line[..n]);
    let _ = adif;

    let mut buf = [0u8; 1024];
    let mut rd = JournalReader::new(&mut buf);
    let mut got = Vec::new();
    rd.feed(&file, |rec| got.push(*rec));
    rd.finish();
    assert_eq!(got.len(), 1);
    assert_eq!(got[0].call.as_bytes(), b"K1ABC");
    assert_eq!(got[0].id, 1);
    assert_eq!(got[0].tsrc, TimeSrc::Gps);
}

#[test]
fn every_point_one_field_round_trips() {
    // One record with every field set to a telling value.
    let mut r = Record::new();
    r.id = 4242;
    r.rev = 7;
    r.deleted = true;
    r.tsrc = TimeSrc::Net;
    r.conf = CONF_CARD | CONF_LOTW | CONF_EQSL;
    r.call.set_upper(b"K1ABC");
    r.date = 20261225;
    r.time = 183015;
    r.set_freq(14_074_000);
    r.set_freq_rx(14_076_500);
    r.mode.set_upper(b"DIGITALVOICE");
    r.submode.set_upper(b"DMR");
    r.rst_sent.set(b"59");
    r.rst_rcvd.set(b"55");
    r.name.set(b"Chris");
    r.grid.set_upper(b"FN42AB");
    r.vucc_grids.set_upper(b"FN42,FN43,FN52,FN53");
    r.state.set_upper(b"MA");
    r.cnty.set(b"MA,Franklin");
    r.dxcc = 291;
    r.cq_zone = 5;
    r.itu_zone = 8;
    r.cont.set_upper(b"NA");
    r.iota.set_upper(b"NA-001");
    r.set_their_park(b"US-1234");
    r.set_my_park(b"US-5678");
    r.sota_ref.set_upper(b"W1/AM-001");
    r.my_sota_ref.set_upper(b"W1/MB-002");
    r.wwff_ref.set_upper(b"KFF-0001");
    r.my_wwff_ref.set_upper(b"KFF-0002");
    r.prop_mode.set_upper(b"SAT");
    r.sat_name.set_upper(b"AO-91");
    r.tx_pwr.set(b"5");
    r.station_callsign.set_upper(b"K1ABC");
    r.operator.set_upper(b"K1XYZ");
    r.my_gridsquare.set_upper(b"FN42");
    r.my_state.set_upper(b"MA");
    r.my_cnty.set(b"MA,Hampshire");
    r.my_dxcc = 291;
    r.my_cq_zone = 5;
    r.my_itu_zone = 8;
    r.my_iota.set_upper(b"NA-002");
    r.contest_id.set_upper(b"CQ-WW-CW");
    r.comment.set(b"first DMR sat");

    // set_their_park/set_my_park leave pota_ref and the sig pair together;
    // overwrite sig with something more specific to prove sig round-trips.
    r.set_their_sota(b"W1/AM-001"); // sig := SOTA, sig_info := the summit
    r.set_my_wwff(b"KFF-0002"); // my_sig := WWFF

    // Every field at once is far more than a real contact carries and runs
    // past one sector, so use a bigger buffer here (the LOG app's). A normal
    // contact stays under MAX_RECORD, which the 50,000-record test enforces.
    let mut line = [0u8; 1536];
    let n = write_record(&r, &mut line).expect("fits the bigger buffer");
    assert!(
        n > MAX_RECORD,
        "this unusually full record ({n} B) is meant to be over a sector"
    );
    let mut buf = [0u8; 1536];
    let mut rd = JournalReader::new(&mut buf);
    let mut got = None;
    rd.feed(&line[..n], |rec| got = Some(*rec));
    rd.finish();
    assert_eq!(got, Some(r), "a full record did not round-trip");
}
