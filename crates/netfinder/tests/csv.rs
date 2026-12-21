//! CSV import/export of the net list. Every net here is MADE UP (names,
//! frequencies, calls and times); no real net directory's data is used.

use netfinder::csv::{
    import, write_header, write_row, Buf, Importer, RowError, KEPT_ERRORS, MAX_RECORD,
};
use netfinder::sched::{Kind, Meeting};
use netfinder::{zones, Book, Mode, Net, Repeat, TzSel, Zone, LAST_WEEK};
use tz::rules::days_from_civil;
use tz::Rule;

const UTC: Zone = Zone {
    std_min: 0,
    rule: Rule::None,
};

fn t(y: i32, m: u32, d: u32, h: i64, min: i64) -> i64 {
    days_from_civil(y, m, d) * 86_400 + h * 3600 + min * 60
}

/// As a Google Sheet's "publish to web as CSV" writes it: header row,
/// quotes only where needed, doubled quotes, CRLF, a line break inside a
/// quoted cell, extra columns and empty rows at the end.
const SHEET: &str = "Name,Frequency,Mode,Offset,Tone,Days,Time,Duration,TimeZone,NetControl,Notes,Follow,Remind,Sheet column\r\n\
Example RV Travelers Net,14.2665,SSB,,,Daily,18:00,60,UTC,N0CALL,Made-up net for tests,Y,10,x\r\n\
\"Sample County ARES, Weekly\",146.94,FM,-0.6,100.0,Mon,20:00,45,America/New_York,,\"Check-ins: say \"\"for the net\"\"\",N,,\r\n\
Imaginary Traffic Net,3.9165,SSB,,,Mon-Fri,1830,30,ET,,\"two\r\nlines\",n,0,\r\n\
Pretend DMR Net,446.075,DMR,,,2nd & 4th Tue,8:00 PM,60,LOCAL,,,yes,15,\r\n\
Fictional QRP Net,7.040,CW,,,Last Sun,2100Z,90,,,,,,\r\n\
,,,,,,,,,,,,,\r\n\
,,,,,,,,,,,,,\r\n";

#[test]
fn reads_a_published_sheet() {
    let mut b: Book<16> = Book::new();
    let imp = import(SHEET.as_bytes(), &mut b);
    assert_eq!(
        (imp.added, imp.folded, imp.errors),
        (5, 0, 0),
        "{:?}",
        imp.error(0)
    );
    let n = b.nets();
    assert_eq!(n[0].name.as_str(), "Example RV Travelers Net");
    assert_eq!((n[0].freq_hz, n[0].mode), (14_266_500, Mode::Usb));
    assert_eq!(
        (n[0].follow, n[0].remind_min, n[0].net_control.as_str()),
        (true, 10, "N0CALL")
    );
    assert_eq!(n[1].name.as_str(), "Sample County ARES, Weekly");
    assert_eq!(
        (n[1].offset_hz, n[1].tone_dhz, n[1].dur_min),
        (-600_000, 1000, 45)
    );
    assert_eq!(n[1].notes.as_str(), "Check-ins: say \"for the net\"");
    assert_eq!(n[1].tz, TzSel::Named(zones::find(b"ET").unwrap()));
    assert_eq!(n[1].repeat, Repeat::Weekly(0b10));
    assert_eq!(
        (n[2].mode, n[2].start_min, n[2].notes.as_str()),
        (Mode::Lsb, 18 * 60 + 30, "two  lines")
    );
    assert_eq!(n[2].repeat, Repeat::Weekly(0b0111110));
    assert_eq!(
        n[3].repeat,
        Repeat::Monthly {
            weeks: 0b1010,
            weekday: 2
        }
    );
    assert_eq!((n[3].start_min, n[3].tz), (20 * 60, TzSel::Radio));
    assert_eq!(
        n[4].repeat,
        Repeat::Monthly {
            weeks: LAST_WEEK,
            weekday: 0
        }
    );
    assert_eq!(
        (n[4].start_min, n[4].tz, n[4].dur_min),
        (21 * 60, TzSel::Utc, 90)
    );
}

#[test]
fn same_result_in_any_piece_size() {
    let mut whole: Book<16> = Book::new();
    import(SHEET.as_bytes(), &mut whole);
    for size in [1usize, 2, 3, 7, 64] {
        let mut b: Book<16> = Book::new();
        let mut imp = Importer::new();
        for piece in SHEET.as_bytes().chunks(size) {
            imp.feed(piece, &mut b);
        }
        imp.finish(&mut b);
        assert_eq!(b.nets(), whole.nets(), "piece size {size}");
    }
}

#[test]
fn bad_rows_are_skipped_with_their_line_numbers() {
    let csv = "\u{feff}Name,Frequency,Days,Time,TimeZone,Mode,Tone\n\
Good One,146.52,Mon,20:00,,,\n\
,146.52,Mon,20:00,,,\n\
No Freq,abc,Mon,20:00,,,\n\
Bad Days,146.52,Someday,20:00,,,\n\
Bad Time,146.52,Mon,25:00,,,\n\
Bad Zone,146.52,Mon,20:00,Mars/Base,,\n\
Bad Mode,146.52,Mon,20:00,,Smoke,\n\
Bad Tone,146.52,Mon,20:00,,,12\n\
\"Multi\nline name\",146.52,Mon,20:00,,,\n\
Good Two,7.2,Tue,1900,,,\n";
    let mut b: Book<16> = Book::new();
    let imp = import(csv.as_bytes(), &mut b);
    assert_eq!(imp.added, 3);
    assert_eq!(b.nets()[1].name.as_str(), "Multi line name");
    let errs: Vec<(u32, RowError)> = (0..imp.errors as usize)
        .filter_map(|i| imp.error(i))
        .collect();
    assert_eq!(
        errs,
        [
            (3, RowError::Name),
            (4, RowError::Frequency),
            (5, RowError::Days),
            (6, RowError::Time),
            (7, RowError::TimeZone),
            (8, RowError::Mode),
            (9, RowError::Tone),
        ]
    );
}

#[test]
fn too_long_rows_too_many_fields_and_a_full_list() {
    let long_name = "x".repeat(MAX_RECORD + 10);
    let csv = format!(
        "Name,Frequency,Days,Time\nA,1,Mon,1:00\n{long_name},1,Mon,1:00\n{}\nB,2,Mon,1:00\nC,3,Mon,1:00\n",
        ",".repeat(40)
    );
    let mut b: Book<2> = Book::new();
    let imp = import(csv.as_bytes(), &mut b);
    assert_eq!(imp.added, 2);
    assert_eq!(imp.error(0), Some((3, RowError::TooLong)));
    assert_eq!(imp.error(1), Some((4, RowError::TooLong)));
    assert_eq!(imp.error(2), Some((6, RowError::Full)));
}

#[test]
fn header_missing_a_column_stops_the_import() {
    let mut b: Book<4> = Book::new();
    let imp = import(b"Name,Frequency,Time\nA,1,1:00\n", &mut b);
    assert_eq!((imp.added, imp.errors), (0, 1));
    assert_eq!(imp.error(0), Some((1, RowError::Header)));
}

#[test]
fn no_header_reads_the_documented_order_and_no_final_line_end() {
    let mut b: Book<4> = Book::new();
    let imp = import(b"Net,7.1885,LSB,,,Sat,12:00,60,UTC", &mut b);
    assert_eq!((imp.added, imp.errors), (1, 0));
    assert_eq!(b.nets()[0].name.as_str(), "Net");
    assert_eq!(b.nets()[0].mode, Mode::Lsb);
}

#[test]
fn columns_in_any_order_and_other_header_names() {
    let csv = "Time (24h),Day,Freq (MHz),Net Name,Zone,NCS\r\n19:30,Thursday,145.33,Made-up Club Net,PT,N0CALL\r\n";
    let mut b: Book<4> = Book::new();
    let imp = import(csv.as_bytes(), &mut b);
    // "Time (24h)" is not a known name, so the header lacks Time.
    assert_eq!(imp.error(0), Some((1, RowError::Header)));
    let csv = csv.replace("Time (24h)", "Start Time");
    let mut b: Book<4> = Book::new();
    let imp = import(csv.as_bytes(), &mut b);
    assert_eq!((imp.added, imp.errors), (1, 0));
    let n = b.nets()[0];
    assert_eq!(
        (n.freq_hz, n.start_min, n.repeat),
        (145_330_000, 19 * 60 + 30, Repeat::Weekly(1 << 4))
    );
    assert_eq!(n.net_control.as_str(), "N0CALL");
    assert_eq!(n.mode, Mode::Fm);
}

#[test]
fn unterminated_quote_at_end_is_reported() {
    let mut b: Book<4> = Book::new();
    let imp = import(
        b"Name,Frequency,Days,Time\nA,1,Mon,1:00\n\"B,2,Mon,1:00\n",
        &mut b,
    );
    assert_eq!(imp.added, 1);
    assert_eq!(imp.error(0), Some((3, RowError::Unterminated)));
}

#[test]
fn errors_are_counted_past_the_kept_ones() {
    let mut csv = String::from("Name,Frequency,Days,Time\n");
    for _ in 0..20 {
        csv.push_str("X,bad,Mon,1:00\n");
    }
    let mut b: Book<4> = Book::new();
    let imp = import(csv.as_bytes(), &mut b);
    assert_eq!(imp.errors, 20);
    assert!(imp.error(KEPT_ERRORS - 1).is_some());
    assert!(imp.error(KEPT_ERRORS).is_none());
}

#[test]
fn importing_twice_folds_duplicates() {
    let mut b: Book<16> = Book::new();
    import(SHEET.as_bytes(), &mut b);
    let imp = import(SHEET.as_bytes(), &mut b);
    assert_eq!((imp.added, imp.folded), (0, 5));
    assert_eq!(b.len(), 5);
}

fn export<const N: usize>(b: &Book<N>) -> Vec<u8> {
    let mut out = vec![0u8; 8192];
    let mut w = Buf::new(&mut out);
    write_header(&mut w);
    for n in b.nets() {
        write_row(&mut w, n);
    }
    assert!(!w.over);
    let len = w.len;
    out.truncate(len);
    out
}

#[test]
fn export_reads_back_the_same() {
    let mut b: Book<16> = Book::new();
    import(SHEET.as_bytes(), &mut b);
    let mut extra = b.nets()[0];
    extra.name = netfinder::Text::new(b" lead, \"quoted\" ");
    extra.tz = TzSel::Fixed(-330);
    extra.repeat = Repeat::Monthly {
        weeks: 0b100101,
        weekday: 6,
    };
    extra.offset_hz = 5_000_000;
    extra.tone_dhz = 885;
    b.add(extra).unwrap();
    let text = export(&b);
    let mut c: Book<16> = Book::new();
    let imp = import(&text, &mut c);
    assert_eq!(imp.errors, 0, "{}", String::from_utf8_lossy(&text));
    assert_eq!(b.nets(), c.nets());
    // and exporting again gives the same bytes
    assert_eq!(export(&c), text);
}

#[test]
fn export_says_when_the_buffer_is_too_small() {
    let mut b: Book<4> = Book::new();
    import(SHEET.as_bytes(), &mut b);
    let mut small = [0u8; 20];
    let mut w = Buf::new(&mut small);
    write_row(&mut w, &b.nets()[0]);
    assert!(w.over);
    assert_eq!(w.len, 20);
}

#[test]
fn imported_sheet_schedules() {
    let mut b: Book<16> = Book::new();
    import(SHEET.as_bytes(), &mut b);
    // Monday 2026-12-21: the ARES-style net (Monday 20:00 New York) is
    // Tuesday 01:00 UTC; on now at 01:30, gone at 01:45.
    let mut on = [Meeting { net: 0, start: 0 }; 8];
    let k = b.on_now(t(2026, 12, 22, 1, 30), UTC, &mut on);
    assert!(on[..k]
        .iter()
        .any(|m| m.net == 1 && m.start == t(2026, 12, 22, 1, 0)));
    let k = b.on_now(t(2026, 12, 22, 1, 45), UTC, &mut on);
    assert!(!on[..k].iter().any(|m| m.net == 1));
    // The radio in the Mountain zone: the "LOCAL" DMR net, 2nd Tuesday 20:00
    // MST in January 2027 = 12 January 20:00 = 13 January 03:00 UTC.
    let mt = zones::zone(zones::find(b"MT").unwrap()).unwrap();
    let mut up = [Meeting { net: 0, start: 0 }; 2];
    let k = b.upcoming(t(2027, 1, 1, 0, 0), mt, true, &mut up);
    assert_eq!(k, 2);
    // Followed: RV net (daily 18:00 UTC) and the DMR net.
    assert_eq!(
        up[0],
        Meeting {
            net: 0,
            start: t(2027, 1, 1, 18, 0)
        }
    );
    let next_dmr = netfinder::sched::next_start(&b.nets()[3], t(2027, 1, 1, 0, 0), mt);
    assert_eq!(next_dmr, Some(t(2027, 1, 13, 3, 0)));
    // RV net reminder 10 minutes before.
    let mut ev = [netfinder::sched::Event {
        net: 0,
        kind: Kind::Start,
        at: 0,
        start: 0,
    }; 4];
    let k = b.events(t(2027, 1, 1, 17, 49), t(2027, 1, 1, 17, 50), mt, &mut ev);
    assert_eq!(k, 1);
    assert_eq!(
        (ev[0].net, ev[0].kind, ev[0].start),
        (0, Kind::Remind, t(2027, 1, 1, 18, 0))
    );
}

/// xorshift: no dependency, the same bytes every run.
struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
}

#[test]
fn fuzz_never_panics_or_hangs() {
    let alphabet: &[u8] = b",\"\r\n abc019:.-+MonTueDaily2ndLastUTCETFM\xef\xbb\xbf\x00\xff";
    let mut r = Rng(0x5eed_1234_abcd_0001);
    let mut total = 0u64;
    for round in 0..3000 {
        let len = (r.next() % 2000) as usize;
        let mut buf = Vec::with_capacity(len);
        // Half the rounds start from the real sample and mutate it.
        if round % 2 == 0 {
            buf.extend_from_slice(SHEET.as_bytes());
            for _ in 0..(r.next() % 20) {
                if buf.is_empty() {
                    break;
                }
                let i = (r.next() as usize) % buf.len();
                buf[i] = alphabet[(r.next() as usize) % alphabet.len()];
            }
            let cut = (r.next() as usize) % (buf.len() + 1);
            buf.truncate(cut);
        } else {
            for _ in 0..len {
                buf.push(if r.next().is_multiple_of(4) {
                    r.next() as u8
                } else {
                    alphabet[(r.next() as usize) % alphabet.len()]
                });
            }
        }
        let mut b: Book<8> = Book::new();
        let mut imp = Importer::new();
        let step = 1 + (r.next() % 50) as usize;
        for piece in buf.chunks(step) {
            imp.feed(piece, &mut b);
        }
        imp.finish(&mut b);
        // Every net that got in is valid, its schedule answers, and it
        // exports and reads back.
        for n in b.nets() {
            assert!(n.is_valid());
            assert!(netfinder::sched::next_start(n, 0, UTC).is_some());
        }
        let text = export(&b);
        let mut c: Book<8> = Book::new();
        let back = import(&text, &mut c);
        assert_eq!(back.errors, 0, "{}", String::from_utf8_lossy(&text));
        assert_eq!(b.nets(), c.nets());
        total += u64::from(imp.added);
    }
    // The mutated sample must still load something often.
    assert!(total > 500, "only {total} nets in 3000 rounds");
}

#[test]
fn net_struct_defaults() {
    let n = Net::EMPTY;
    assert!(!n.is_valid());
    assert_eq!(n.dur_min, 60);
}
