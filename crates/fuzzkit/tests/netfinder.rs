//! Net finder (crates/netfinder): the CSV net-list importer (whole and fed
//! in odd chunks), the field parsers, the round-trip writer, and the
//! schedule (next occurrence, on-now, upcoming, events) with its DST zone
//! maths. Random, truncated and bit-flipped input must never panic, hang
//! or place a net past the caller's book; the schedule must not loop. Only
//! made-up nets; nothing transmits or tunes.
#![allow(clippy::unwrap_used, dead_code)]

use netfinder::sched::{Event, Kind, Meeting};
use netfinder::{Book, Zone};
use std::hint::black_box;

const CAP: usize = 64;

fn seeds() -> Vec<&'static [u8]> {
    vec![
        netfinder::csv::HEADER.as_bytes(),
        b"Name,Frequency,Mode,Offset,Tone,Days,Time,Duration,TimeZone,NetControl,Notes,Follow,Remind\nARES 2m,146.940,FM,-0.6,100.0,Sun,20:00,60,America/New_York,W1BAW,weekly net,1,5\n",
        b"HF Rag,3.940,LSB,,,daily,07:30,90,UTC,,,0,0\n",
        b"VHF,146.52,FM,0,,Mon Wed Fri,19:00,30,America/Chicago,K1ABC,,1,10\n",
        b"Odd,7.2635,USB,+0.0,67.0,last Sat,09:00,,Z,,note with, comma,1,0\n",
    ]
}

#[test]
fn csv_import_whole() {
    let seeds = seeds();
    fuzzkit::bytes("netfinder_csv", 200_000, &seeds, 6000, |b| {
        let mut book = Box::new(Book::<CAP>::new());
        let imp = netfinder::csv::import(b, &mut book);
        assert!(
            book.len() <= CAP,
            "importer placed more nets than the book holds"
        );
        // Reading back every placed net and its accessors must not panic.
        for n in book.nets() {
            let _ = black_box((
                n.is_valid(),
                n.name.as_bytes().len(),
                n.notes.as_bytes().len(),
            ));
        }
        // Kept errors are readable.
        for i in 0..netfinder::csv::KEPT_ERRORS {
            let _ = black_box(imp.error(i));
        }
    });
}

#[test]
fn csv_import_in_chunks() {
    // The streaming importer fed the same bytes in odd pieces must reach
    // the same bound and never loop.
    let seeds = seeds();
    fuzzkit::run(
        fuzzkit::Config::new("netfinder_stream", 100_000),
        {
            let seeds: Vec<Vec<u8>> = seeds.iter().map(|s| s.to_vec()).collect();
            move |rng: &mut fuzzkit::Rng| {
                let bytes = fuzzkit::gen_bytes(rng, &seeds, 6000);
                let cuts = rng.chunks(bytes.len());
                (bytes, cuts)
            }
        },
        |case: &(Vec<u8>, Vec<usize>), _| {
            let (bytes, cuts) = case;
            let mut book = Box::new(Book::<CAP>::new());
            let mut imp = netfinder::csv::Importer::new();
            let mut at = 0;
            for &n in cuts {
                let piece = bytes.get(at..at + n).unwrap_or(&[]);
                imp.feed(piece, &mut book);
                at += n;
            }
            imp.finish(&mut book);
            assert!(book.len() <= CAP);
        },
        |case: &(Vec<u8>, Vec<usize>)| fuzzkit::show_bytes(&case.0),
    );
}

#[test]
fn field_parsers() {
    fuzzkit::text(
        "netfinder_fields",
        300_000,
        &[
            "146.940",
            "7.2635",
            "-0.6",
            "+5",
            ".5",
            "1.0000001",
            "FM",
            "LSB",
            "USB",
            "DMR",
            "Sun",
            "Mon Wed Fri",
            "daily",
            "last Sat",
            "20:00",
            "07:30",
            "America/New_York",
            "UTC",
            "Z",
        ],
        40,
        |s| {
            let b = s.as_bytes();
            let _ = black_box(netfinder::csv::parse_mhz(b));
            let _ = black_box(netfinder::csv::parse_mode(b, 146_940_000));
            let _ = black_box(netfinder::csv::parse_mode(b, 0));
            let _ = black_box(netfinder::csv::parse_days(b));
            let _ = black_box(netfinder::csv::parse_time(b));
            let _ = black_box(netfinder::csv::parse_zone(b));
        },
    );
}

#[test]
fn write_round_trips_and_reimports() {
    // Whatever imports, writing it back and re-importing must stay bounded
    // and never panic (a book -> text -> book cycle).
    let seeds = seeds();
    fuzzkit::bytes("netfinder_write", 100_000, &seeds, 6000, |b| {
        let mut book = Box::new(Book::<CAP>::new());
        let _ = netfinder::csv::import(b, &mut book);
        let mut out = vec![0u8; 16_000];
        let mut w = netfinder::csv::Buf::new(&mut out);
        netfinder::csv::write_header(&mut w);
        for n in book.nets() {
            netfinder::csv::write_row(&mut w, n);
        }
        if !w.over {
            let len = w.len;
            let text = out.get(..len).unwrap_or(&[]).to_vec();
            let mut book2 = Box::new(Book::<CAP>::new());
            let _ = netfinder::csv::import(&text, &mut book2);
            assert!(book2.len() <= CAP);
        }
    });
}

#[test]
fn schedule_never_loops() {
    // Import a book, then run the schedule maths on each net with fuzzed
    // clocks and a fuzzed radio zone. next_start / upcoming / events must
    // terminate (a loop would trip the hang timer) and stay in bounds.
    let seeds = seeds();
    fuzzkit::run(
        fuzzkit::Config::new("netfinder_sched", 150_000),
        {
            let seeds: Vec<Vec<u8>> = seeds.iter().map(|s| s.to_vec()).collect();
            move |rng: &mut fuzzkit::Rng| {
                let bytes = fuzzkit::gen_bytes(rng, &seeds, 4000);
                let now = match rng.below(6) {
                    0 => 0i64,
                    1 => i64::MIN / 2,
                    2 => i64::MAX / 2,
                    3 => -1,
                    4 => 1_766_413_000,
                    _ => rng.next_u64() as i64,
                };
                let span = rng.next_u64() as i64 & 0x000F_FFFF_FFFF;
                let zid = rng.u8();
                (bytes, now, span, zid)
            }
        },
        |case: &(Vec<u8>, i64, i64, u8), _| {
            let (bytes, now, span, zid) = case;
            let mut book = Box::new(Book::<CAP>::new());
            let _ = netfinder::csv::import(bytes, &mut book);
            let radio: Zone =
                netfinder::zones::zone(*zid).unwrap_or(netfinder::zones::zone(0).unwrap_or(Zone {
                    std_min: 0,
                    rule: tz::Rule::None,
                }));
            for n in book.nets() {
                let _ = black_box(netfinder::sched::next_start(n, *now, radio));
                let _ = black_box(netfinder::sched::on_at(n, *now, radio));
                let _ = black_box(netfinder::sched::start_on(n, *now, radio));
            }
            // The whole-book views over a window. The returned count may
            // exceed the output buffer (only out.len() are written), so it
            // is not a bound; the invariant is simply that these terminate
            // and never panic or write past the slice.
            let later = now.saturating_add(span.abs());
            let mut meet = [Meeting { net: 0, start: 0 }; 16];
            let _ = black_box(book.on_now(*now, radio, &mut meet));
            let mut up = [Meeting { net: 0, start: 0 }; 16];
            let _ = black_box(book.upcoming(*now, radio, false, &mut up));
            let _ = black_box(book.upcoming(*now, radio, true, &mut up));
            let mut evs = [Event {
                net: 0,
                kind: Kind::Start,
                at: 0,
                start: 0,
            }; 16];
            let _ = black_box(book.events(*now, later, radio, &mut evs));
            let _ = black_box(book.next_event_at(*now, radio));
        },
        |case: &(Vec<u8>, i64, i64, u8)| {
            format!(
                "now {} span {} z {}: {}",
                case.1,
                case.2,
                case.3,
                fuzzkit::show_bytes(&case.0)
            )
        },
    );
}
