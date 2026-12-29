//! The CHIRP import on hand-written fixtures (tests/data, written from
//! CHIRP's public documentation; made-up channel names) and generated
//! files: every duplex kind, tone mode and cross mode, the modes, the
//! refusals, the band edges, the format's edges, and a fuzz.

use chirp::bands::{stock_coverage, Bands, Region, JP, US};
use chirp::*;

const FULL: &[u8] = include_bytes!("data/full.csv");
const BAD: &[u8] = include_bytes!("data/bad.csv");
const REORDERED: &[u8] = include_bytes!("data/reordered.csv");
const HEAD: &str = "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE\r\n";

fn us() -> Options {
    Options {
        bands: Bands::new(Region::Us),
    }
}

/// Every row of `csv`, fed `chunk` bytes at a time.
fn rows_chunked(csv: &[u8], opts: Options, chunk: usize) -> (Vec<Row>, Header) {
    let mut rd = Reader::new(opts);
    let mut out = Vec::new();
    for piece in csv.chunks(chunk.max(1)) {
        let mut rest = piece;
        while !rest.is_empty() {
            let (used, row) = rd.feed(rest, &stock_coverage);
            assert!(used > 0 && used <= rest.len());
            rest = &rest[used..];
            out.extend(row);
        }
    }
    while let Some(r) = rd.end(&stock_coverage) {
        out.push(r);
    }
    (out, rd.header())
}

fn rows(csv: &[u8], opts: Options) -> Vec<Row> {
    let (r, h) = rows_chunked(csv, opts, csv.len());
    assert_eq!(h, Header::Ok);
    r
}

fn chan(rows: &[Row], ch: u8) -> Channel {
    rows.iter()
        .find_map(|r| r.chan.filter(|c| c.ch == ch))
        .unwrap_or_else(|| panic!("channel {ch} not imported"))
}

fn tone(t: u16) -> Sq {
    Sq::Tone(t)
}

fn dcs(code: u16, inverted: bool) -> Sq {
    Sq::Dcs { code, inverted }
}

#[test]
fn every_row_of_the_full_fixture() {
    let r = rows(FULL, us());
    assert_eq!(r.len(), 28);
    // line numbers: the header is line 1
    for (i, row) in r.iter().enumerate() {
        assert_eq!(row.report.line, i as u32 + 2);
        assert_eq!(row.report.ch, i as u8 + 1);
    }
    let c = chan(&r, 1);
    assert_eq!(
        (c.rx_hz, c.tx_hz, c.duplex, c.mode, c.tx_sq, c.rx_sq),
        (
            146_520_000,
            146_520_000,
            Duplex::Simplex,
            Mode::Fm,
            Sq::None,
            Sq::None
        )
    );
    assert_eq!(c.name(), b"Simplex Two");
    assert_eq!(c.drops, DROP_POWER, "a Power value is never imported");
    assert_eq!(c.rx_only, Why::None);

    let c = chan(&r, 2);
    assert_eq!(
        (c.tx_hz, c.offset_hz, c.duplex, c.tx_sq, c.rx_sq),
        (147_930_000, 600_000, Duplex::Plus, tone(1000), Sq::None)
    );
    let c = chan(&r, 3);
    assert_eq!(
        (c.tx_hz, c.duplex, c.tx_sq, c.rx_sq, c.narrow, c.skip),
        (
            146_340_000,
            Duplex::Minus,
            tone(1230),
            tone(1230),
            true,
            Skip::Skip
        )
    );
    let c = chan(&r, 4);
    assert_eq!(
        (c.tx_hz, c.tx_sq, c.rx_sq, c.skip),
        (
            447_100_000,
            dcs(0o023, false),
            dcs(0o023, true),
            Skip::Priority
        )
    );
    let c = chan(&r, 5);
    assert_eq!(
        (c.tx_hz, c.offset_hz, c.duplex, c.rx_only),
        (437_800_000, 437_800_000, Duplex::Split, Why::None)
    );
    let c = chan(&r, 6);
    assert_eq!(
        (c.tx_hz, c.duplex, c.rx_only),
        (0, Duplex::Off, Why::DuplexOff)
    );
    assert_eq!(r[5].report.outcome, Outcome::RxOnly);

    // the cross modes
    assert_eq!(
        (chan(&r, 7).tx_sq, chan(&r, 7).rx_sq),
        (tone(1000), tone(1318))
    );
    assert_eq!(
        (chan(&r, 8).tx_sq, chan(&r, 8).rx_sq),
        (tone(1000), dcs(0o754, true))
    );
    assert_eq!(
        (chan(&r, 9).tx_sq, chan(&r, 9).rx_sq),
        (dcs(0o125, false), tone(1413))
    );
    assert_eq!(
        (chan(&r, 10).tx_sq, chan(&r, 10).rx_sq),
        (Sq::None, tone(1679))
    );
    assert_eq!(
        (chan(&r, 11).tx_sq, chan(&r, 11).rx_sq),
        (Sq::None, dcs(0o411, true))
    );
    assert_eq!(
        (chan(&r, 12).tx_sq, chan(&r, 12).rx_sq),
        (dcs(0o265, true), Sq::None)
    );
    assert_eq!(
        (chan(&r, 13).tx_sq, chan(&r, 13).rx_sq),
        (dcs(0o031, true), dcs(0o612, false))
    );

    // the modes
    let modes = [
        (14, Mode::Usb),
        (15, Mode::Lsb),
        (16, Mode::Cw),
        (17, Mode::Am),
        (18, Mode::Dv),
        (19, Mode::Ysf),
        (20, Mode::Wfm),
        (25, Mode::Rtty),
        (27, Mode::Dmr),
    ];
    for (ch, m) in modes {
        assert_eq!(chan(&r, ch).mode, m, "channel {ch}");
    }
    assert_eq!(chan(&r, 18).drops & DROP_DSTAR, 0, "kept");
    assert_ne!(chan(&r, 18).route[0], chirp::dstar::NO_CALL);
    assert_eq!(chan(&r, 17).drops & DROP_DSTAR, 0);

    // receive-only, each with its reason
    assert_eq!(chan(&r, 20).rx_only, Why::ModeRxOnly);
    assert_eq!(chan(&r, 21).rx_only, Why::RxOutsideBand);
    assert_eq!(chan(&r, 22).rx_only, Why::RxOutsideBand);
    assert_eq!(chan(&r, 23).rx_only, Why::TxOutsideBand);
    assert_eq!(
        chan(&r, 24).rx_only,
        Why::TxOutsideBand,
        "147.9 + 0.6 is past 148"
    );
    for row in &r {
        let want = if row.report.why == Why::None {
            Outcome::Imported
        } else {
            Outcome::RxOnly
        };
        assert_eq!(row.report.outcome, want);
        assert!(row.chan.is_some());
    }
    assert_eq!(
        r.iter()
            .filter(|x| x.report.outcome == Outcome::RxOnly)
            .count(),
        6
    );

    // a quoted name with a comma and quotes: kept printable, comma as space
    let c = chan(&r, 26);
    assert_eq!(c.name(), b"Quoted  \"name\"");
    assert_eq!(c.drops & DROP_NAME, DROP_NAME);
    assert_eq!(chan(&r, 28).comment(), b"Club net Tuesdays 8pm");
}

#[test]
fn every_bad_row_is_skipped_with_its_line_and_reason() {
    let r = rows(BAD, us());
    let want = [
        (2, 1, Outcome::Imported, Why::None),
        (3, 0, Outcome::Skipped, Why::Location),
        (4, 0, Outcome::Skipped, Why::Location),
        (5, 0, Outcome::Skipped, Why::Location),
        (6, 1, Outcome::Skipped, Why::LocationRepeat),
        (7, 2, Outcome::Skipped, Why::Frequency),
        (8, 3, Outcome::Skipped, Why::Frequency),
        (9, 4, Outcome::Skipped, Why::Frequency),
        (10, 5, Outcome::Skipped, Why::NotCovered),
        (11, 6, Outcome::Skipped, Why::NotCovered),
        (12, 7, Outcome::Skipped, Why::Mode),
        (13, 8, Outcome::Skipped, Why::Mode),
        (14, 9, Outcome::Skipped, Why::Mode),
        (15, 10, Outcome::Skipped, Why::Duplex),
        (16, 11, Outcome::Skipped, Why::Offset),
        (17, 12, Outcome::Skipped, Why::Offset),
        (18, 13, Outcome::Skipped, Why::Offset),
        (19, 14, Outcome::Skipped, Why::ToneMode),
        (20, 15, Outcome::Skipped, Why::Tone),
        (21, 16, Outcome::Skipped, Why::Tone),
        (22, 17, Outcome::Skipped, Why::Dcs),
        (23, 18, Outcome::Skipped, Why::Dcs),
        (24, 19, Outcome::Skipped, Why::Polarity),
        (25, 20, Outcome::Skipped, Why::CrossMode),
        (26, 21, Outcome::Skipped, Why::CrossMode),
        (27, 22, Outcome::Skipped, Why::Skip),
        (28, 23, Outcome::Skipped, Why::Frequency),
        (29, 24, Outcome::Skipped, Why::CrossMode),
    ];
    let got: Vec<_> = r
        .iter()
        .map(|x| (x.report.line, x.report.ch, x.report.outcome, x.report.why))
        .collect();
    assert_eq!(got, want);
    for x in &r[1..] {
        assert!(x.chan.is_none());
    }
}

#[test]
fn unused_tone_columns_are_not_judged() {
    // CHIRP writes defaults in every tone column; only those the tone mode
    // uses are read, so junk in the others does not skip the row.
    let csv = format!("{HEAD}1,x,146.94,-,0.6,Tone,100.0,junk,999,ZZ,999,nonsense,FM,,,,,,,,\r\n");
    let r = rows(csv.as_bytes(), us());
    assert_eq!(r[0].report.outcome, Outcome::Imported);
    assert_eq!(r[0].chan.map(|c| c.tx_sq), Some(tone(1000)));
}

#[test]
fn tsql_and_rx_dcs_fall_back_to_the_other_column() {
    let csv = "Location,Frequency,Tone,rToneFreq\n1,146.94,TSQL,123.0\n";
    let r = rows(csv.as_bytes(), us());
    assert_eq!(
        r[0].chan.map(|c| (c.tx_sq, c.rx_sq)),
        Some((tone(1230), tone(1230)))
    );
    let csv = "Location,Frequency,Tone,DtcsCode,CrossMode\n1,146.94,Cross,023,->DTCS\n";
    let r = rows(csv.as_bytes(), us());
    assert_eq!(r[0].chan.map(|c| c.rx_sq), Some(dcs(0o023, false)));
}

#[test]
fn reordered_columns_missing_and_extra_ones_bom_quotes_lf() {
    let r = rows(REORDERED, us());
    assert_eq!(r.len(), 3);
    let c = chan(&r, 1);
    assert_eq!((c.rx_hz, c.mode), (146_520_000, Mode::Fm));
    assert_eq!(
        c.name(),
        b"Spaced",
        "blanks at the ends of a quoted name trimmed"
    );
    assert_eq!(c.drops & DROP_NAME, 0);
    // a quoted value over two lines: the next row's line counts both
    let c = chan(&r, 2);
    assert_eq!((c.duplex, c.tx_sq), (Duplex::Simplex, tone(1000)));
    assert_eq!(r[1].report.line, 4);
    assert_eq!(r[2].report.line, 6);
    let c = chan(&r, 3);
    assert_eq!((c.rx_hz, c.mode), (7_074_000, Mode::Usb));
}

#[test]
fn only_location_and_frequency() {
    let r = rows(b"Location,Frequency\r\n7,14.074\r\n", us());
    let c = chan(&r, 7);
    assert_eq!(
        (c.rx_hz, c.mode, c.duplex, c.tx_sq),
        (14_074_000, Mode::Fm, Duplex::Simplex, Sq::None)
    );
}

#[test]
fn line_ends_cr_lf_crlf_and_none_at_the_end() {
    for sep in ["\r\n", "\n", "\r"] {
        let csv =
            format!("Location,Frequency,Name{sep}1,146.52,A{sep}{sep}2,146.55,B{sep}3,146.58,C");
        let r = rows(csv.as_bytes(), us());
        let lines: Vec<_> = r.iter().map(|x| x.report.line).collect();
        assert_eq!(lines, [2, 4, 5], "sep {sep:?}");
        assert_eq!(chan(&r, 3).name(), b"C");
    }
}

#[test]
fn not_chirp_and_empty_files() {
    let not = [
        &b"CH,FREQUENCY,MODE,NAME\r\n1,146.52,FM,x\r\n"[..],
        b"Name,Location,Frequency\n1,2,3\n",
        b"Location,Name,Mode\n1,x,FM\n",
        b"garbage",
    ];
    for f in not {
        let (r, h) = rows_chunked(f, us(), 7);
        assert_eq!(h, Header::NotChirp, "{:?}", core::str::from_utf8(f));
        assert!(r.is_empty());
    }
    for f in [&b""[..], b"\r\n\r\n", b"\xEF\xBB\xBF"] {
        let (r, h) = rows_chunked(f, us(), 1);
        assert_eq!(h, Header::Empty);
        assert!(r.is_empty());
    }
    let (r, h) = rows_chunked(b"Location,Frequency\r\n", us(), 3);
    assert_eq!((r.len(), h), (0, Header::Ok));
}

#[test]
fn any_chunking_gives_the_same_rows() {
    let whole = rows(FULL, us());
    for chunk in [1, 2, 3, 7, 64, 511] {
        assert_eq!(rows_chunked(FULL, us(), chunk).0, whole, "chunk {chunk}");
    }
    let bad = rows(BAD, us());
    assert_eq!(rows_chunked(BAD, us(), 5).0, bad);
}

#[test]
fn overlong_names_comments_and_values() {
    let long = "N".repeat(60);
    let csv = format!(
        "Location,Frequency,Name,Comment,Mode\n1,146.52,{long},{long},FM\n2,146.52,x,y,{long}\n"
    );
    let r = rows(csv.as_bytes(), us());
    let c = chan(&r, 1);
    assert_eq!(c.name().len(), NAME_LEN);
    assert_eq!(c.comment().len(), COMMENT_LEN);
    assert_eq!(
        c.drops & (DROP_NAME | DROP_COMMENT),
        DROP_NAME | DROP_COMMENT
    );
    assert_eq!(
        r[1].report.why,
        Why::Mode,
        "an overlong value in another column is refused, not cut"
    );
}

#[test]
fn mode_spellings() {
    for (s, m, narrow) in [
        ("fm", Mode::Fm, false),
        ("NFM", Mode::Fm, true),
        ("dn", Mode::Ysf, false),
        ("NXDN-N", Mode::NxdnN, false),
        ("M17", Mode::M17, false),
        ("P25", Mode::P25, false),
        ("", Mode::Fm, false),
    ] {
        assert_eq!(Mode::parse_chirp(s.as_bytes()), Some((m, narrow)), "{s}");
    }
    for s in ["Auto", "DIG", "PKT", "CW-R", "RTTY-R", "NAM", "USB "] {
        assert_eq!(Mode::parse_chirp(s.as_bytes()), None, "{s}");
    }
}

#[test]
fn value_parsers() {
    assert_eq!(parse_mhz(b"146.52"), Some(146_520_000));
    assert_eq!(parse_mhz(b"146"), Some(146_000_000));
    assert_eq!(parse_mhz(b".5"), Some(500_000));
    assert_eq!(parse_mhz(b"0.000000"), Some(0));
    assert_eq!(parse_mhz(b"146.520000000"), Some(146_520_000));
    for s in [
        &b""[..],
        b".",
        b"1.2.3",
        b"-1",
        b"1e3",
        b"4295",
        b"146.5200001",
        b" 1",
    ] {
        assert_eq!(parse_mhz(s), None, "{s:?}");
    }
    assert_eq!(parse_mhz(b"4294.967295"), Some(u32::MAX));
    assert_eq!(parse_tone(b"88.5"), Some(885));
    assert_eq!(parse_tone(b"88.50"), Some(885));
    assert_eq!(parse_tone(b"100"), Some(1000));
    assert_eq!(parse_tone(b"254.1"), Some(2541));
    for s in [&b"150.0"[..], b"88.55", b"88", b"", b"1000.0", b"x"] {
        assert_eq!(parse_tone(s), None, "{s:?}");
    }
    assert_eq!(parse_dcs(b"023"), Some(0o023));
    assert_eq!(parse_dcs(b"23"), Some(0o023));
    assert_eq!(parse_dcs(b"754"), Some(0o754));
    for s in [&b"024"[..], b"0023", b"", b"08", b"999"] {
        assert_eq!(parse_dcs(s), None, "{s:?}");
    }
}

/// A CSV of simplex channels, one per frequency.
fn simplex(freqs: &[u32]) -> String {
    let mut s = String::from("Location,Frequency,Mode\r\n");
    for (i, hz) in freqs.iter().enumerate() {
        s += &format!(
            "{},{}.{:06},{}\r\n",
            i + 1,
            hz / 1_000_000,
            hz % 1_000_000,
            if *hz > 30_000_000 { "FM" } else { "USB" }
        );
    }
    s
}

fn check_edges(region: Region, table: &[bands::Band]) {
    let opts = Options {
        bands: Bands::new(region),
    };
    for band in table {
        // receive edges: simplex, so the transmit frequency is the same
        let f = [band.lo - 1, band.lo, band.hi, band.hi + 1];
        let r = rows(simplex(&f).as_bytes(), opts);
        let inside_any = |hz: u32| table.iter().any(|b| b.lo <= hz && hz <= b.hi);
        for (row, hz) in r.iter().zip(f) {
            let want = if inside_any(hz) {
                Why::None
            } else {
                Why::RxOutsideBand
            };
            assert_eq!(row.report.why, want, "{region:?} {hz}");
        }
        // transmit edges: receive inside the band, split to each edge +-1
        let rx = band.lo;
        let mut csv = String::from("Location,Frequency,Duplex,Offset,Mode\n");
        for (i, tx) in f.iter().enumerate() {
            csv += &format!(
                "{},{}.{:06},split,{}.{:06},CW\n",
                i + 1,
                rx / 1_000_000,
                rx % 1_000_000,
                tx / 1_000_000,
                tx % 1_000_000
            );
        }
        let r = rows(csv.as_bytes(), opts);
        for (row, tx) in r.iter().zip(f) {
            let want = if inside_any(tx) {
                Why::None
            } else {
                Why::TxOutsideBand
            };
            assert_eq!(row.report.why, want, "{region:?} tx {tx}");
            assert_eq!(row.chan.map(|c| c.tx_hz), Some(tx));
        }
    }
}

#[test]
fn band_edges_plus_minus_one_hz_us() {
    check_edges(Region::Us, &US);
}

#[test]
fn band_edges_plus_minus_one_hz_japan() {
    check_edges(Region::Jp, &JP);
}

#[test]
fn offset_edges_through_plus_and_minus() {
    // 2 m US is 144..=148 MHz: 147.400 + 0.600000 lands on 148.000000
    let csv = "Location,Frequency,Duplex,Offset\n1,147.4,+,0.6\n2,147.4,+,0.600001\n3,144.6,-,0.6\n4,144.6,-,0.600001\n";
    let r = rows(csv.as_bytes(), us());
    let got: Vec<_> = r
        .iter()
        .map(|x| (x.report.why, x.chan.map(|c| c.tx_hz)))
        .collect();
    assert_eq!(
        got,
        [
            (Why::None, Some(148_000_000)),
            (Why::TxOutsideBand, Some(148_000_001)),
            (Why::None, Some(144_000_000)),
            (Why::TxOutsideBand, Some(143_999_999))
        ]
    );
}

#[test]
fn a_stock_plan_narrows_the_region() {
    // plan 0 (Europe): 2 m is 144..146, 70 cm 430..440
    let opts = Options {
        bands: Bands::with_plan(Region::Us, 0).expect("plan 0"),
    };
    let r = rows(
        simplex(&[
            146_000_000,
            146_000_001,
            147_000_000,
            440_000_000,
            440_000_001,
            3_900_000,
        ])
        .as_bytes(),
        opts,
    );
    let got: Vec<_> = r.iter().map(|x| x.report.why).collect();
    assert_eq!(
        got,
        [
            Why::None,
            Why::RxOutsideBand,
            Why::RxOutsideBand,
            Why::None,
            Why::RxOutsideBand,
            Why::None
        ]
    );
    assert!(Bands::with_plan(Region::Us, 5).is_none());
    // the same file on a US radio with no plan: all inside
    let r = rows(
        simplex(&[146_000_001, 147_000_000, 440_000_001]).as_bytes(),
        us(),
    );
    assert!(r.iter().all(|x| x.report.why == Why::None));
}

#[test]
fn the_tables_match_the_firmware() {
    let src = std::fs::read_to_string(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../firmware/src/drivers/tx_guard.c"
    ))
    .expect("tx_guard.c");
    let table = |name: &str| -> Vec<(u32, u32)> {
        let start = src
            .find(&format!("const struct tx_guard_band {name}[] = {{"))
            .expect(name);
        let body = &src[start..];
        let body = &body[..body.find("};").expect("end")];
        // the entries may come from a board file included inside the
        // initializer (cloud/porting-layer: board/ic705/board_tx_bands_*.h)
        let mut lines = String::new();
        for line in body.lines() {
            match line.trim().strip_prefix("#include \"") {
                Some(inc) => {
                    let file = inc.trim_end_matches('"');
                    lines += &std::fs::read_to_string(format!(
                        "{}/../../firmware/src/board/ic705/{file}",
                        env!("CARGO_MANIFEST_DIR")
                    ))
                    .expect(file);
                }
                None => {
                    lines += line;
                    lines.push('\n');
                }
            }
        }
        let mut out = Vec::new();
        let mut skip = false;
        for line in lines.lines() {
            let t = line.trim();
            if t.starts_with("#if") {
                skip = true; // the TX_GUARD_70CM_FROM_420 branch: off by default
                continue;
            }
            if t.starts_with("#else") || t.starts_with("#endif") {
                skip = false;
                continue;
            }
            if skip || !t.starts_with('{') {
                continue;
            }
            let nums: Vec<u32> = t
                .trim_start_matches('{')
                .split(',')
                .take(2)
                .map(|n| n.trim().parse().expect("number"))
                .collect();
            out.push((nums[0], nums[1]));
        }
        out
    };
    let ours = |t: &[bands::Band]| t.iter().map(|b| (b.lo, b.hi)).collect::<Vec<_>>();
    assert_eq!(table("tx_guard_bands"), ours(&US));
    assert_eq!(table("tx_guard_bands_jp"), ours(&JP));
    let hdr = std::fs::read_to_string(concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../firmware/src/drivers/tx_guard.h"
    ))
    .expect("tx_guard.h");
    assert!(
        hdr.contains("#define TX_GUARD_70CM_FROM_420 0"),
        "the default the US copy assumes"
    );
}

#[test]
fn receive_coverage_is_the_callers() {
    let mut rd = Reader::new(us());
    let csv = b"Location,Frequency\n1,146.52\n2,250\n";
    let only_vhf = |hz: u32| (100_000_000..=300_000_000).contains(&hz);
    let mut rest = &csv[..];
    let mut got = Vec::new();
    while !rest.is_empty() {
        let (n, r) = rd.feed(rest, &only_vhf);
        rest = &rest[n..];
        got.extend(r.map(|r| r.report.why));
    }
    assert_eq!(got, [Why::None, Why::RxOutsideBand]);
    assert!(!stock_coverage(250_000_000));
    assert!(
        stock_coverage(30_000)
            && !stock_coverage(29_999)
            && stock_coverage(470_000_000)
            && !stock_coverage(470_000_001)
    );
}

// ------------------------------------------------------------ whole files

/// A convert's result, channels, reports, MEMORY.CSV and MEMEXT.CSV.
type Converted = (
    Result<(Summary, usize), ConvertError>,
    Vec<Channel>,
    Vec<Report>,
    Vec<u8>,
    Vec<u8>,
);

fn convert_all(csv: &[u8], chans: usize, reports: usize, mem: usize, ext: usize) -> Converted {
    let mut rd = Reader::new(us());
    let mut c = vec![Channel::EMPTY; chans];
    let mut r = vec![
        Report {
            line: 0,
            ch: 0,
            outcome: Outcome::Skipped,
            why: Why::None
        };
        reports
    ];
    let mut m = vec![0u8; mem];
    let mut e = vec![0u8; ext];
    let res = convert(
        &mut rd,
        csv,
        &stock_coverage,
        c.as_mut_slice(),
        r.as_mut_slice(),
        &mut m,
        &mut e,
    );
    if let Ok((s, nr)) = res {
        m.truncate(s.mem_len as usize);
        e.truncate(s.ext_len as usize);
        r.truncate(nr);
        c.truncate((s.imported + s.rx_only) as usize);
    }
    (res, c, r, m, e)
}

#[test]
fn convert_the_full_fixture() {
    let (res, chans, reps, mem, ext) = convert_all(FULL, 100, 100, MEM_TEXT_MAX, EXT_TEXT_MAX);
    let (s, _) = res.expect("converts");
    assert_eq!(
        (s.rows, s.imported, s.rx_only, s.skipped, s.reports_lost),
        (28, 22, 6, 0, 0)
    );
    assert_eq!(reps.len(), 28);
    assert!(chans.windows(2).all(|w| w[0].ch < w[1].ch));
    let mem = String::from_utf8(mem).expect("ascii");
    assert!(mem.starts_with(MEM_HEADER));
    let lines: Vec<&str> = mem.lines().filter(|l| !l.starts_with('#')).collect();
    assert_eq!(lines[0], "CH,FREQUENCY,MODE,NAME");
    assert_eq!(lines[1], "1,146.520000,FM,Simplex Two");
    assert_eq!(lines[19], "19,446.000000,YSF,Fusion");
    assert_eq!(lines.len(), 29);
    // what the firmware's memory_parse accepts: 4 fields, a short line
    for l in &lines[1..] {
        assert_eq!(l.split(',').count(), 4, "{l}");
        assert!(l.len() + 2 <= MEM_LINE_MAX && l.len() < 96);
        assert!(Mode::parse_memory(l.split(',').nth(2).unwrap_or("").as_bytes()).is_some());
    }
    let ext = String::from_utf8(ext).expect("ascii");
    assert!(ext.starts_with(EXT_HEADER));
    let want_ext = [
        "2,147.330000,+,0.600000,T100.0,,,,,",
        "3,146.940000,-,0.600000,T123.0,T123.0,S,N,,",
        "4,442.100000,+,5.000000,D023N,D023R,P,,,",
        "5,145.800000,split,437.800000,,,,,,",
        "6,162.550000,off,,,,,,RXONLY:off,",
        "8,146.760000,-,0.600000,T100.0,D754R,,,,",
        "13,147.180000,+,0.600000,D031R,D612N,,,,",
        "20,101.100000,,,,,,,RXONLY:mode,",
        "21,121.500000,,,,,,,RXONLY:rx-band,",
        "23,146.520000,split,152.000000,,,,,RXONLY:tx-band,",
        "28,146.610000,-,0.600000,T103.5,,,,,Club net Tuesdays 8pm",
    ];
    for w in want_ext {
        assert!(ext.lines().any(|l| l == w), "missing {w}\n{ext}");
    }
    // a plain channel needs no extras line
    assert!(!ext.lines().any(|l| l.starts_with("1,")));
    // every extras line reads back to the channel it came from
    let mut n = 0;
    for l in ext.lines() {
        if let Some(back) = parse_ext_line(l.as_bytes()).expect("parses") {
            let orig = chans.iter().find(|c| c.ch == back.ch).expect("its channel");
            let mut o = *orig;
            o.mode = Mode::Fm;
            o.name = [0; NAME_LEN];
            o.name_len = 0;
            o.drops = 0;
            assert_eq!(back, o, "{l}");
            n += 1;
        }
    }
    assert_eq!(n, chans.iter().filter(|c| c.has_extras()).count());
}

#[test]
fn convert_reports_every_row_of_the_bad_fixture() {
    let (res, chans, reps, mem, _) = convert_all(BAD, 100, 100, MEM_TEXT_MAX, EXT_TEXT_MAX);
    let (s, _) = res.expect("converts");
    assert_eq!((s.rows, s.imported, s.skipped), (28, 1, 27));
    assert_eq!(chans.len(), 1);
    assert_eq!(
        reps.iter()
            .filter(|r| r.outcome == Outcome::Skipped)
            .count(),
        27
    );
    assert!(String::from_utf8(mem)
        .expect("ascii")
        .ends_with("1,146.520000,FM,Good One\r\n"));
}

#[test]
fn too_many_rows_for_the_channel_buffer() {
    let (res, chans, reps, mem, _) = convert_all(FULL, 3, 100, MEM_TEXT_MAX, EXT_TEXT_MAX);
    let (s, _) = res.expect("converts");
    assert_eq!((s.imported + s.rx_only, s.skipped), (3, 25));
    assert_eq!(chans.len(), 3);
    assert!(reps[3..]
        .iter()
        .all(|r| r.outcome == Outcome::Skipped && r.why == Why::Full));
    assert_eq!(reps[3].line, 5);
    assert_eq!(
        String::from_utf8(mem)
            .expect("ascii")
            .lines()
            .filter(|l| !l.starts_with('#'))
            .count(),
        4
    );
}

#[test]
fn too_few_reports_and_too_small_texts() {
    let (res, _, reps, _, _) = convert_all(FULL, 100, 5, MEM_TEXT_MAX, EXT_TEXT_MAX);
    assert_eq!(res.map(|(s, _)| s.reports_lost), Ok(23));
    assert_eq!(reps.len(), 5);
    let (res, ..) = convert_all(FULL, 100, 100, 200, EXT_TEXT_MAX);
    assert_eq!(res.map(|_| ()), Err(ConvertError::MemSmall));
    let (res, ..) = convert_all(FULL, 100, 100, MEM_TEXT_MAX, 200);
    assert_eq!(res.map(|_| ()), Err(ConvertError::ExtSmall));
    let (res, ..) = convert_all(b"", 100, 100, MEM_TEXT_MAX, EXT_TEXT_MAX);
    assert_eq!(res.map(|_| ()), Err(ConvertError::Empty));
    let (res, ..) = convert_all(
        b"CH,FREQUENCY\n1,146.52\n",
        100,
        100,
        MEM_TEXT_MAX,
        EXT_TEXT_MAX,
    );
    assert_eq!(res.map(|_| ()), Err(ConvertError::NotChirp));
}

#[test]
fn a_hundred_channels_fit_the_documented_sizes() {
    let mut csv = String::from(HEAD);
    for i in 1..=100 {
        csv += &format!("{i},\"{}\",146.{:06},split,445.000000,Cross,254.1,254.1,754,RR,754,DTCS->DTCS,NFM,5.00,P,,\"{}\",,,,\r\n", "W".repeat(30), i * 10, "C".repeat(50));
    }
    let (res, chans, ..) = convert_all(csv.as_bytes(), 100, 100, MEM_TEXT_MAX, EXT_TEXT_MAX);
    let (s, _) = res.expect("fits");
    assert_eq!(chans.len(), 100);
    assert!(s.mem_len as usize <= MEM_TEXT_MAX && s.ext_len as usize <= EXT_TEXT_MAX);
}

#[test]
fn ext_lines_bad_and_blank() {
    assert_eq!(parse_ext_line(b""), Ok(None));
    assert_eq!(parse_ext_line(b"# x"), Ok(None));
    assert_eq!(
        parse_ext_line(b"CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT"),
        Ok(None)
    );
    for bad in [
        &b"1,146.52,+,,,,,,,"[..],
        b"1,146.52,,,T150.0,,,,,",
        b"1,146.52,,,D024N,,,,,",
        b"1,146.52,,,,,,,RXONLY:off,",
        b"1,146.52,off,,,,,,,",
        b"1,146.52,,,,,,,,,extra",
        b"0,146.52,,,,,,,,",
        b"1,146.52,,,,,X,,,",
        b"1,146.52,,,,,,Y,,",
        b"1,146.52,,,,,,,RXONLY:what,",
    ] {
        assert!(
            parse_ext_line(bad).is_err(),
            "{:?}",
            core::str::from_utf8(bad)
        );
    }
}

// ------------------------------------------------------------ fuzz

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    fn below(&mut self, n: usize) -> usize {
        (self.next() % n as u64) as usize
    }
}

#[test]
fn fuzz_never_panics_and_keeps_its_promises() {
    let mut rng = Rng(0x9E37_79B9_7F4A_7C15);
    let alphabet = b",\"\r\n .-+0123456789ToneDTCS>NRSPsplitofFM\xEF\xBB\xBF\x00\xFF";
    for round in 0..3000 {
        let base: &[u8] = [FULL, BAD, REORDERED][round % 3];
        let mut f = base.to_vec();
        for _ in 0..1 + rng.below(12) {
            let i = rng.below(f.len().max(1));
            match rng.below(4) {
                0 if !f.is_empty() => {
                    let j = i.min(f.len() - 1);
                    f[j] = alphabet[rng.below(alphabet.len())];
                }
                1 => {
                    let j = i.min(f.len());
                    f.insert(j, alphabet[rng.below(alphabet.len())]);
                }
                2 if !f.is_empty() => {
                    let j = i.min(f.len() - 1);
                    f.remove(j);
                }
                _ => {
                    let n = rng.below(8);
                    f.truncate(f.len().saturating_sub(n));
                }
            }
        }
        if round % 10 == 0 {
            f = (0..rng.below(400)).map(|_| rng.next() as u8).collect();
        }
        let chunk = 1 + rng.below(40);
        let (rows, _) = rows_chunked(&f, us(), chunk);
        let mut seen = [false; 101];
        let mut last_line = 0;
        for r in &rows {
            assert!(r.report.line >= 1 && r.report.line >= last_line);
            last_line = r.report.line;
            if let Some(c) = r.chan {
                assert!((1..=100).contains(&c.ch));
                assert!(!seen[c.ch as usize], "a location imported twice");
                seen[c.ch as usize] = true;
                assert!(c.rx_hz != 0 && stock_coverage(c.rx_hz));
                // never marked transmit-capable outside the bands
                if c.rx_only == Why::None {
                    assert!(
                        us().bands.allows(c.rx_hz)
                            && us().bands.allows(c.tx_hz)
                            && c.mode != Mode::Wfm
                    );
                }
                assert!(c
                    .name()
                    .iter()
                    .all(|&b| (b' '..=b'~').contains(&b) && b != b','));
                let mut line = [0u8; EXT_LINE_MAX];
                let n = write_ext_line(&c, &mut line).expect("fits");
                let back = parse_ext_line(&line[..n - 2])
                    .expect("reads back")
                    .expect("a channel");
                assert_eq!(
                    (back.rx_hz, back.tx_hz, back.tx_sq, back.rx_sq, back.rx_only),
                    (c.rx_hz, c.tx_hz, c.tx_sq, c.rx_sq, c.rx_only)
                );
                let mut m = [0u8; MEM_LINE_MAX];
                assert!(write_memory_line(&c, &mut m).is_some());
            } else {
                assert_eq!(r.report.outcome, Outcome::Skipped);
            }
        }
        let _ = parse_ext_line(&f[..f.len().min(200)]);
        let _ = convert_all(
            &f,
            rng.below(30),
            rng.below(30),
            rng.below(5000),
            rng.below(5000),
        );
    }
}

#[test]
fn sort_small_orders_any_input() {
    let mut rng = Rng(7);
    for n in 0..120 {
        let mut v: Vec<u8> = (0..n).map(|_| rng.next() as u8).collect();
        let mut w = v.clone();
        w.sort();
        sort_small(&mut v, |&x| x);
        assert_eq!(v, w);
    }
}

#[test]
fn dstar_routes() {
    let take = |a: &str, b: &str, c: &str| {
        chirp::dstar::route([a.as_bytes(), b.as_bytes(), c.as_bytes()])
            .map(|r| r.map(|v| String::from_utf8(v.to_vec()).unwrap()))
    };
    let none = "\0".repeat(8);
    assert_eq!(
        take("cqcqcq", "W1AW C", "W1AW   G").unwrap(),
        ["CQCQCQ  ", "W1AW   C", "W1AW   G"]
    );
    assert_eq!(take("u", "", "DIRECT").unwrap(), ["       U", &none, &none]);
    assert_eq!(take("", "Q1ABCDEB", "").unwrap()[1], "Q1ABCDEB");
    for (a, b, c) in [
        ("X", "", ""),
        ("CQ#", "", ""),
        ("123456789", "", ""),
        ("", "W1AW", ""),
        ("", "W1AW G", ""),
        ("", "ABCD B", ""),
        ("", "W1AW B", "W1AW B"),
        ("", "", "W1AW G"),
        ("", "W1AW B", "K1AW G"),
    ] {
        assert_eq!(take(a, b, c), None, "{a} {b} {c}");
    }
    // a line out and back
    let mut c = Channel {
        ch: 3,
        rx_hz: 145_670_000,
        tx_hz: 145_670_000,
        ..Channel::EMPTY
    };
    c.route = chirp::dstar::route([b"", b"W1AW C", b"W1AW G"]).unwrap();
    assert!(c.has_extras());
    let mut line = [0u8; EXT_LINE_MAX];
    let n = write_ext_line(&c, &mut line).unwrap();
    assert!(line[..n].ends_with(b",CQCQCQ,W1AW   C,W1AW   G\r\n"));
    assert_eq!(parse_ext_line(&line[..n - 2]), Ok(Some(c)));
    assert!(parse_ext_line(b"3,145.670000,,,,,,,,,,,W1AW G").is_err());
}
