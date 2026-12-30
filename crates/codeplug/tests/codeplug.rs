//! Host tests: our five files, the importers, the card file and its reader,
//! against the goldens in tests/golden (shared with web/test/codeplug.test.js).
//! `UPDATE_GOLDEN=1 cargo test -p codeplug` rewrites them.

use codeplug::compile::{self, ID_DMR, ID_NXDN, ID_P25};
use codeplug::csv::Record;
use codeplug::reader::{self, Bad, Mem, Reader};
use codeplug::{
    anytone, bands::Bands, bands::Region, chirpcsv, dm32, gd77, icom, Book, Channel, Dest, File,
    Files, Group, Options, Person, Problem, Sink, Store, Zone, MAX_CHANNELS, MAX_DESTS, MAX_PEOPLE,
    MAX_RXGROUPS, MAX_ZONES,
};
use std::path::PathBuf;

fn dir() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests")
}

fn data(p: &str) -> Vec<u8> {
    std::fs::read(dir().join("data").join(p)).unwrap_or_else(|e| panic!("{p}: {e}"))
}

fn golden(name: &str, got: &[u8]) {
    let p = dir().join("golden").join(name);
    if std::env::var_os("UPDATE_GOLDEN").is_some() {
        std::fs::create_dir_all(p.parent().unwrap()).unwrap();
        std::fs::write(&p, got).unwrap();
        return;
    }
    let want = std::fs::read(&p).unwrap_or_else(|e| panic!("{name}: {e} (UPDATE_GOLDEN=1)"));
    if want != got {
        panic!(
            "{name} differs from the golden:\n--- got\n{}\n--- want\n{}",
            String::from_utf8_lossy(got),
            String::from_utf8_lossy(&want)
        );
    }
}

struct Space {
    ch: Vec<Channel>,
    ds: Vec<Dest>,
    gr: Vec<Group>,
    zn: Vec<Zone>,
    pp: Vec<Person>,
}

impl Space {
    fn new(people: usize) -> Self {
        Space {
            ch: vec![Channel::EMPTY; MAX_CHANNELS],
            ds: vec![Dest::EMPTY; MAX_DESTS],
            gr: vec![Group::EMPTY; MAX_RXGROUPS],
            zn: vec![Zone::EMPTY; MAX_ZONES],
            pp: vec![Person::EMPTY; people],
        }
    }
    fn book(&mut self) -> Book<'_> {
        Book::new(Store {
            channels: &mut self.ch,
            dests: &mut self.ds,
            groups: &mut self.gr,
            zones: &mut self.zn,
            people: &mut self.pp,
        })
    }
}

fn opts() -> Options {
    Options::new(Bands::new(Region::Us))
}

fn line(p: &Problem) -> String {
    let with = if p.with != 0 {
        format!(" {}", p.with)
    } else {
        String::new()
    };
    format!(
        "{}:{}: {} {}{with}\n",
        p.file.text(),
        p.line,
        p.why as u8,
        p.why.text()
    )
}

/// The five files as one text, for a golden.
fn dump(book: &Book) -> Vec<u8> {
    let mut out = Vec::new();
    let mut buf = vec![0u8; 64 << 20];
    type W = fn(&Book, &mut [u8]) -> Option<usize>;
    let ws: [(&str, W); 5] = [
        ("CHANNELS.CSV", codeplug::write_channels),
        ("DESTINATIONS.CSV", codeplug::write_dests),
        ("RXGROUPS.CSV", codeplug::write_rxgroups),
        ("ZONES.CSV", codeplug::write_zones),
        ("PEOPLE.CSV", codeplug::write_people),
    ];
    for (name, w) in ws {
        let n = w(book, &mut buf).expect("fits");
        out.extend_from_slice(format!("==> {name}\r\n").as_bytes());
        out.extend_from_slice(&buf[..n]);
    }
    out
}

fn compile_vec(book: &Book) -> Vec<u8> {
    let mut out = vec![0u8; compile::size(book)];
    let mut scratch = vec![0u64; compile::scratch_len(book)];
    let n = compile::compile(book, &mut scratch, &mut out).expect("compiles");
    assert_eq!(n, out.len());
    out
}

fn shared(book: &Book) -> String {
    let mut scratch = vec![0u64; compile::scratch_len(book)];
    let mut s = String::new();
    compile::shared_ids(book, &mut scratch, &mut |l| {
        s += &format!("people:{l}: 45 ID on two callsigns\n")
    })
    .unwrap();
    s
}

fn own_files() -> [Vec<u8>; 5] {
    [
        data("own/CHANNELS.CSV"),
        data("own/DESTINATIONS.CSV"),
        data("own/RXGROUPS.CSV"),
        data("own/ZONES.CSV"),
        data("own/PEOPLE.CSV"),
    ]
}

fn load_own(book: &mut Book, f: &[Vec<u8>; 5]) -> (String, codeplug::Summary) {
    let mut rec = Box::new(Record::new());
    let mut probs = String::new();
    let sum = codeplug::load(
        &Files {
            channels: &f[0],
            dests: &f[1],
            rxgroups: &f[2],
            zones: &f[3],
            people: &f[4],
        },
        book,
        &opts(),
        &mut rec,
        &mut |p| probs += &line(&p),
    );
    (probs, sum)
}

#[test]
fn own_files_load_report_and_round_trip() {
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    let f = own_files();
    let (mut probs, sum) = load_own(&mut book, &f);
    probs += &shared(&book);
    probs += &format!("{sum:?}\n");
    golden("own.problems", probs.as_bytes());
    let text = dump(&book);
    golden("own.csv", &text);
    let bin = compile_vec(&book);
    golden("own.bin", &bin);

    // write, load again: the same files, and nothing refused
    let mut buf = vec![0u8; 1 << 20];
    let mut again: [Vec<u8>; 5] = Default::default();
    type W = fn(&Book, &mut [u8]) -> Option<usize>;
    let ws: [W; 5] = [
        codeplug::write_channels,
        codeplug::write_dests,
        codeplug::write_rxgroups,
        codeplug::write_zones,
        codeplug::write_people,
    ];
    for (i, w) in ws.iter().enumerate() {
        let n = w(&book, &mut buf).unwrap();
        again[i] = buf[..n].to_vec();
    }
    let mut sp2 = Space::new(1000);
    let mut b2 = sp2.book();
    let (p2, _) = load_own(&mut b2, &again);
    assert!(
        p2.lines()
            .all(|l| l.contains(" 5") && l.contains("RX only")),
        "round trip refused: {p2}"
    );
    assert_eq!(dump(&b2), text);
    assert_eq!(compile_vec(&b2), bin);
}

#[test]
fn reader_lookups() {
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    let f = own_files();
    load_own(&mut book, &f);
    let bin = compile_vec(&book);
    let mut r = Reader::open(Mem(&bin)).unwrap();
    r.verify().unwrap();

    let c = r.channel(4).unwrap().unwrap();
    assert_eq!(reader::text(&c.name), b"Q1RPT REF");
    assert_eq!(reader::text(&c.dest_text), b"REF999 C");
    assert_eq!(c.module, b'C');
    assert_eq!(c.dest_id, 999);
    assert_eq!(reader::text(&c.rpt1), b"Q1RPT  B");
    assert_eq!(reader::text(&c.site), b"Q1RPT");
    assert!(r.channel(14).unwrap().is_none());

    let d = r.dest(chirp::Mode::Dmr as u8, 1, 9).unwrap().unwrap();
    assert_eq!(reader::text(&d.name), b"Local 9");
    assert_eq!(reader::text(&d.network), b"BM");
    let d = r.dest(chirp::Mode::Ysf as u8, 4, 99999).unwrap().unwrap();
    assert_eq!(reader::text(&d.host), b"fcs.example.invalid");
    assert_eq!(d.port, 62500);
    assert!(r.dest(chirp::Mode::Dmr as u8, 1, 8).unwrap().is_none());

    let p = r.person_by_id(ID_DMR, 9990004).unwrap().unwrap();
    assert_eq!(reader::text(&p.call), b"Q1AAA");
    assert_eq!(p.n_dmr, 3);
    let p = r.person_by_id(ID_NXDN, 12345).unwrap().unwrap();
    assert_eq!(reader::text(&p.call), b"Q1BBB");
    assert!(
        r.person_by_id(ID_NXDN, 12346).unwrap().is_none(),
        "first NXDN ID kept, the other reported"
    );
    let p = r.person_by_id(ID_P25, 1234567).unwrap().unwrap();
    assert_eq!(reader::text(&p.call), b"Q2CCC");
    assert!(r.person_by_id(ID_DMR, 1).unwrap().is_none());
    let p = r.person_by_call(b"W1BAW").unwrap().unwrap();
    assert_eq!(p.dmr[0], 3176424);
    let mut out = [reader::PersonRec::default(); 8];
    let n = r.people_by_call(b"Q1", 0, &mut out).unwrap();
    assert_eq!(n, 2);
    assert_eq!(reader::text(&out[1].call), b"Q1BBB");
    let n = r.people_by_call(b"Q", 1, &mut out).unwrap();
    assert_eq!(n, 3);

    let s = r.site(b"Q1RPT").unwrap().unwrap();
    assert_eq!(s.n, 4);
    assert!(s.has_pos);
    let chans: Vec<u16> = (0..s.n).map(|k| r.site_channel(&s, k).unwrap()).collect();
    assert_eq!(chans, [1, 2, 3, 4]);
    assert!(r.site(b"Q9NONE").unwrap().is_none());

    let z = r.zone(1).unwrap();
    assert_eq!(reader::text(&z.name), b"Digital");
    let zc: Vec<u16> = (0..z.n).map(|k| r.zone_channel(&z, k).unwrap()).collect();
    assert_eq!(zc, [5, 6, 7, 8]);

    let mut near = [reader::Near::default(); 3];
    let n = r.near(10_400_000, -30_300_000, 1, &mut near).unwrap();
    assert_eq!(n, 3);
    assert_eq!(near[0].ch, 1);
    assert!(near[0].km < 15, "{}", near[0].km);

    // damage: refused with a reason
    let mut bad = bin.clone();
    let last = bad.len() - 3;
    bad[last] ^= 1;
    let mut r = Reader::open(Mem(&bad)).unwrap();
    assert_eq!(r.verify(), Err(Bad::Crc));
    let mut bad = bin.clone();
    bad[0] = b'X';
    assert_eq!(Reader::open(Mem(&bad)).err(), Some(Bad::Magic));
    let mut bad = bin.clone();
    bad[4] = 9;
    assert_eq!(Reader::open(Mem(&bad)).err(), Some(Bad::Version));
    assert_eq!(
        Reader::open(Mem(&bin[..bin.len() - 512]))
            .ok()
            .map(|mut r| r.verify()),
        Some(Err(Bad::Read))
    );
    let mut bad = bin.clone();
    bad[8] ^= 1;
    assert_eq!(Reader::open(Mem(&bad)).err(), Some(Bad::Geometry));
}

fn import_text(f: impl FnOnce(&mut Book, &mut Record, &mut Sink)) -> (Vec<u8>, Vec<u8>) {
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    let mut rec = Box::new(Record::new());
    let mut probs = String::new();
    let mut put = |p: Problem| probs += &line(&p);
    let mut sink = Sink::new(&mut put);
    f(&mut book, &mut rec, &mut sink);
    book.finish(&mut sink);
    let sum = sink.sum;
    probs += &shared(&book);
    probs += &format!("{sum:?}\n");
    let mut out = probs.into_bytes();
    out.extend_from_slice(&dump(&book));
    (out, compile_vec(&book))
}

#[test]
fn anytone_import() {
    let ch = data("anytone/Channel.CSV");
    let tg = data("anytone/TalkGroups.CSV");
    let zn = data("anytone/Zone.CSV");
    let dc = data("anytone/DigitalContactList.CSV");
    let (t, bin) = import_text(|b, r, s| {
        anytone::import(
            &anytone::Files {
                channel: &ch,
                talkgroups: &tg,
                zone: &zn,
                digital_contacts: &dc,
            },
            b,
            &opts(),
            r,
            s,
        )
    });
    golden("anytone.txt", &t);
    golden("anytone.bin", &bin);
}

#[test]
fn dm32_import() {
    let ch = data("dm32/Channels.csv");
    let tg = data("dm32/Talkgroups.csv");
    let ct = data("dm32/Contacts.csv");
    let rg = data("dm32/RXGroupLists.csv");
    let zn = data("dm32/Zones.csv");
    let (t, bin) = import_text(|b, r, s| {
        dm32::import(
            &dm32::Files {
                channels: &ch,
                talkgroups: &tg,
                contacts: &ct,
                rx_groups: &rg,
                zones: &zn,
            },
            b,
            &opts(),
            r,
            s,
        )
    });
    golden("dm32.txt", &t);
    golden("dm32.bin", &bin);
}

#[test]
fn gd77_import() {
    let ch = data("gd77/Channels.csv");
    let ct = data("gd77/Contacts.csv");
    let tg = data("gd77/TG_Lists.csv");
    let zn = data("gd77/Zones.csv");
    let (t, _) = import_text(|b, r, s| {
        gd77::import(
            &gd77::Files {
                channels: &ch,
                contacts: &ct,
                tg_lists: &tg,
                zones: &zn,
            },
            b,
            &opts(),
            r,
            s,
        )
    });
    golden("gd77.txt", &t);
}

#[test]
fn icom_import() {
    let f = data("icom/RPT.csv");
    let (t, _) = import_text(|b, r, s| icom::import(&f, b, &opts(), r, s));
    golden("icom.txt", &t);
}

#[test]
fn chirp_import() {
    let f = data("chirp/chirp.csv");
    let (t, bin) = import_text(|b, r, s| chirpcsv::import(&f, b, &opts(), r, s));
    golden("chirp.txt", &t);
    golden("chirp.bin", &bin);
}

#[test]
fn icom_memory_import() {
    let f = data("icommem/MEM.csv");
    let (t, _) = import_text(|b, r, s| codeplug::icommem::import(&f, b, &opts(), r, s));
    golden("icommem.txt", &t);
}

#[test]
fn chirp_export() {
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    let f = own_files();
    load_own(&mut book, &f);
    let mut buf = vec![0u8; 1 << 20];
    let n = codeplug::chirpcsv::write(&book, &mut buf).expect("fits");
    golden("own.chirp.csv", &buf[..n]);

    // round trip: every exported row is valid CHIRP (no refusals; only
    // notes >= 40 are allowed, e.g. a WFM channel reported receive-only).
    let mut sp2 = Space::new(1000);
    let mut b2 = sp2.book();
    let mut rec = Box::new(Record::new());
    let mut whys: Vec<u8> = Vec::new();
    {
        let mut put = |p: Problem| whys.push(p.why as u8);
        let mut sink = Sink::new(&mut put);
        codeplug::chirpcsv::import(&buf[..n], &mut b2, &opts(), &mut rec, &mut sink);
        b2.finish(&mut sink);
    }
    assert!(
        whys.iter().all(|&w| w >= 40),
        "chirp round trip refused a row: {whys:?}"
    );
    // the digital-voice network modes are left out of a CHIRP export: the
    // export has one data line per analog or D-STAR channel, no more.
    use chirp::Mode;
    let exported = book
        .channels()
        .iter()
        .filter(|c| {
            matches!(
                c.mode,
                Mode::Fm
                    | Mode::Wfm
                    | Mode::Am
                    | Mode::Usb
                    | Mode::Lsb
                    | Mode::Cw
                    | Mode::Rtty
                    | Mode::Dv
            )
        })
        .count();
    let text = String::from_utf8(buf[..n].to_vec()).unwrap();
    let data_lines = text.split("\r\n").filter(|l| !l.is_empty()).count() - 1;
    assert_eq!(data_lines, exported, "CHIRP export line count");
    assert!(exported < book.channels().len(), "some modes were skipped");
}

#[test]
fn anytone_export() {
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    load_own(&mut book, &own_files());
    type W = fn(&Book, &mut [u8]) -> Option<usize>;
    let ws: [(&str, W); 3] = [
        ("Channel.CSV", anytone::write_channels),
        ("TalkGroups.CSV", anytone::write_talkgroups),
        ("Zone.CSV", anytone::write_zones),
    ];
    let mut buf = vec![0u8; 1 << 20];
    let mut out = Vec::new();
    let mut files: [Vec<u8>; 3] = Default::default();
    for (i, (name, w)) in ws.iter().enumerate() {
        let n = w(&book, &mut buf).expect("fits");
        out.extend_from_slice(format!("==> {name}\r\n").as_bytes());
        out.extend_from_slice(&buf[..n]);
        files[i] = buf[..n].to_vec();
    }
    golden("own.anytone.txt", &out);

    // round trip: AnyTone export read back refuses nothing (notes >= 40 ok)
    let mut sp2 = Space::new(1000);
    let mut b2 = sp2.book();
    let mut rec = Box::new(Record::new());
    let mut whys: Vec<u8> = Vec::new();
    {
        let mut put = |p: Problem| whys.push(p.why as u8);
        let mut sink = Sink::new(&mut put);
        anytone::import(
            &anytone::Files {
                channel: &files[0],
                talkgroups: &files[1],
                zone: &files[2],
                digital_contacts: &[],
            },
            &mut b2,
            &opts(),
            &mut rec,
            &mut sink,
        );
        b2.finish(&mut sink);
    }
    assert!(
        whys.iter().all(|&w| w >= 40),
        "AnyTone round trip refused a row: {whys:?}"
    );
    // only analog FM and DMR are written
    use chirp::Mode;
    let exported = book
        .channels()
        .iter()
        .filter(|c| matches!(c.mode, Mode::Fm | Mode::Dmr))
        .count();
    let data_lines = String::from_utf8(files[0].clone())
        .unwrap()
        .split("\r\n")
        .filter(|l| !l.is_empty())
        .count()
        - 1;
    assert_eq!(data_lines, exported, "AnyTone channel count");
}

#[test]
fn dvref_import() {
    use codeplug::dvref::{self, Source};
    let ysf = data("dvref/YSFHosts.txt");
    let p25 = data("dvref/P25Hosts.txt");
    let nxdn = data("dvref/NXDNHosts.txt");
    let (t, _) = import_text(|b, _r, s| {
        dvref::import(&ysf, Source::Ysf, b, s);
        dvref::import(&p25, Source::P25, b, s);
        dvref::import(&nxdn, Source::Nxdn, b, s);
    });
    golden("dvref.txt", &t);
}

/// Every source into one book: what merged with what.
#[test]
fn merged_import() {
    let ch = data("anytone/Channel.CSV");
    let tg = data("anytone/TalkGroups.CSV");
    let dc = data("anytone/DigitalContactList.CSV");
    let icf = data("icom/RPT.csv");
    let chf = data("chirp/chirp.csv");
    let ppl = data("own/PEOPLE.CSV");
    let (t, _) = import_text(|b, r, s| {
        anytone::import(
            &anytone::Files {
                channel: &ch,
                talkgroups: &tg,
                zone: &[],
                digital_contacts: &dc,
            },
            b,
            &opts(),
            r,
            s,
        );
        icom::import(&icf, b, &opts(), r, s);
        chirpcsv::import(&chf, b, &opts(), r, s);
        codeplug::directory::import_people(&ppl, codeplug::directory::IdIs::Dmr, b, r, s);
    });
    golden("merged.txt", &t);
}

#[test]
fn bad_header_and_bad_csv() {
    let mut sp = Space::new(10);
    let mut book = sp.book();
    let mut rec = Box::new(Record::new());
    let mut got = Vec::new();
    codeplug::load(
        &Files {
            channels: b"NAME,RX\r\nx,146.52\r\n",
            dests: b"NAME,MODE\r\n\"open,DMR\r\n",
            ..Files::default()
        },
        &mut book,
        &opts(),
        &mut rec,
        &mut |p| got.push((p.file, p.line, p.why)),
    );
    assert_eq!(
        got,
        [
            (File::Destinations, 2, codeplug::Why::Fields),
            (File::Channels, 1, codeplug::Why::Header)
        ]
    );
}

/// Every Why has its own text and code, and from_code goes back.
#[test]
fn why_codes() {
    for c in 0..=255u8 {
        if let Some(w) = codeplug::Why::from_code(c) {
            assert_eq!(w as u8, c);
            assert_ne!(w.text(), "?");
        }
    }
}

/// A channel's transmit rule: a CHANNELS.CSV from before the column and a
/// blank are ALWAYS; the card file keeps it in a byte that was 0 before;
/// CCFREE is DMR's alone.
#[test]
fn transmit_rule() {
    use codeplug::TxRule;
    let load = |head: &str, rows: &str| {
        let mut sp = Space::new(8);
        let mut book = sp.book();
        let f = [
            format!("{head}\r\n{rows}").into_bytes(),
            vec![],
            vec![],
            vec![],
            vec![],
        ];
        let (probs, _) = load_own(&mut book, &f);
        let bin = compile_vec(&book);
        let rules: Vec<_> = book.channels().iter().map(|c| c.tx_rule).collect();
        (probs, rules, bin)
    };
    let (probs, rules, old) = load("CH,NAME,MODE,RX", "1,A,FM,146.52\r\n2,B,DMR,442.0\r\n");
    assert_eq!((probs.as_str(), rules), ("", vec![TxRule::Always; 2]));
    let (probs, rules, bin) = load(
        "CH,NAME,MODE,RX,TXRULE",
        "1,A,FM,146.52,free\r\n2,B,DMR,442.0,CCFREE\r\n3,C,FM,146.52,CCFREE\r\n4,D,FM,146.52,NEVER\r\n",
    );
    assert_eq!(rules, [TxRule::Free, TxRule::CcFree]);
    assert_eq!(probs.matches("transmit rule").count(), 2, "{probs}");
    let at = |i: usize| 512 + 128 * i + 19;
    assert_eq!((bin[at(0)], bin[at(1)]), (1, 2));
    assert_eq!((old[at(0)], old[at(1)]), (0, 0));
    let mut same = old.clone();
    same[at(0)] = 1;
    same[at(1)] = 2;
    assert_eq!(same[512..], bin[512..]);
}

/// The size of a big card file and the reads a lookup takes.
#[test]
fn scale() {
    for &(people, channels) in &[
        (100_000usize, 10_000usize),
        (300_000, 10_000),
        (500_000, 10_000),
    ] {
        let mut sp = Space::new(people.max(1));
        let mut book = sp.book();
        let o = opts();
        for i in 0..channels {
            let mut row = codeplug::ChanRow::default();
            let ch = format!("{}", i + 1);
            let rx = format!("{}.{:04}", 440 + (i / 2000), (i % 2000) * 5);
            let lat = format!("{}.{}", 30 + (i % 20), i % 997);
            let lon = format!("-{}.{}", 80 + (i % 30), i % 991);
            let site = format!("Q{}S{}", i % 10, i / 4);
            row.set(codeplug::ChanCol::Ch, ch.as_bytes());
            row.set(codeplug::ChanCol::Name, format!("CH {i}").as_bytes());
            row.set(codeplug::ChanCol::Site, site.as_bytes());
            row.set(codeplug::ChanCol::Mode, b"DMR");
            row.set(codeplug::ChanCol::Rx, rx.as_bytes());
            row.set(codeplug::ChanCol::Code, b"1/2");
            row.set(codeplug::ChanCol::Dest, b"91");
            row.set(codeplug::ChanCol::Lat, lat.as_bytes());
            row.set(codeplug::ChanCol::Lon, lon.as_bytes());
            book.add_channel(&row, &o).unwrap();
        }
        for i in 0..people {
            let call = format!(
                "Q{}{}{}",
                i % 10,
                (b'A' + (i / 10 % 26) as u8) as char,
                i / 260
            );
            let id = format!("{}", 1_000_000 + i * 7);
            let nx = if i % 5 == 0 {
                format!("{}", i % 65_000 + 1)
            } else {
                String::new()
            };
            let f: [&[u8]; 8] = [
                call.as_bytes(),
                id.as_bytes(),
                nx.as_bytes(),
                b"",
                b"Some Name",
                b"Some City",
                b"ST",
                b"Country",
            ];
            book.add_person(&f, i as u32 + 2).unwrap();
        }
        let mut put = |_p: Problem| {};
        let mut sink = Sink::new(&mut put);
        book.finish(&mut sink);
        assert_eq!(book.people().len(), people);
        let bin = compile_vec(&book);
        let mut r = Reader::open(Mem(&bin)).unwrap();
        let mut worst = 0;
        let mut total = 0u64;
        let tries = 2000;
        for t in 0..tries {
            let i = (t * 7919) % people;
            let before = r.reads;
            let p = r
                .person_by_id(ID_DMR, (1_000_000 + i * 7) as u32)
                .unwrap()
                .unwrap();
            assert_eq!(p.dmr[0], (1_000_000 + i * 7) as u32);
            let n = r.reads - before;
            worst = worst.max(n);
            total += u64::from(n);
            r = Reader::open(Mem(&bin)).unwrap(); // cold cache each time
        }
        let mut call_worst = 0;
        for t in 0..tries {
            let i = (t * 104_729) % people;
            let call = format!(
                "Q{}{}{}",
                i % 10,
                (b'A' + (i / 10 % 26) as u8) as char,
                i / 260
            );
            let mut r = Reader::open(Mem(&bin)).unwrap();
            let before = r.reads;
            assert!(
                r.person_by_call(call.as_bytes()).unwrap().is_some(),
                "{call}"
            );
            call_worst = call_worst.max(r.reads - before);
        }
        let mut ch_worst = 0;
        for c in (1..=channels as u16).step_by(97) {
            let mut r = Reader::open(Mem(&bin)).unwrap();
            let before = r.reads;
            assert!(r.channel(c).unwrap().is_some());
            ch_worst = ch_worst.max(r.reads - before);
        }
        let mut r = Reader::open(Mem(&bin)).unwrap();
        let before = r.reads;
        let mut near = [reader::Near::default(); 10];
        let n = r.near(35_500_000, -85_500_000, 1, &mut near).unwrap();
        let near_reads = r.reads - before;
        println!(
            "SCALE people {people} channels {channels}: file {} bytes ({:.1} MB), \
             ID lookup worst {worst} reads (mean {:.2}), callsign worst {call_worst}, \
             channel worst {ch_worst}, near (3x3 degrees, {n} found) {near_reads} reads",
            bin.len(),
            bin.len() as f64 / 1e6,
            total as f64 / tries as f64
        );
        assert!(
            worst <= 5 && call_worst <= 4 && ch_worst <= 3,
            "{worst} {call_worst} {ch_worst}"
        );
        let _ = MAX_PEOPLE;
    }
}

#[test]
fn gd77_export() {
    use chirp::Mode;
    use codeplug::gd77;
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    load_own(&mut book, &own_files());
    type W = fn(&Book, &mut [u8]) -> Option<usize>;
    let ws: [(&str, W); 4] = [
        ("Channels.csv", gd77::write_channels),
        ("Contacts.csv", gd77::write_contacts),
        ("TG_Lists.csv", gd77::write_tg_lists),
        ("Zones.csv", gd77::write_zones),
    ];
    let mut buf = vec![0u8; 1 << 20];
    let mut out = Vec::new();
    let mut files: [Vec<u8>; 4] = Default::default();
    for (i, (name, w)) in ws.iter().enumerate() {
        let n = w(&book, &mut buf).expect("fits");
        out.extend_from_slice(format!("==> {name}\r\n").as_bytes());
        out.extend_from_slice(&buf[..n]);
        files[i] = buf[..n].to_vec();
    }
    golden("own.gd77.txt", &out);

    // round trip: the OpenGD77 export read back refuses nothing (only notes
    // >= 40, e.g. a receive-only channel or a dropped field, are allowed)
    let mut sp2 = Space::new(1000);
    let mut b2 = sp2.book();
    let mut rec = Box::new(Record::new());
    let mut whys: Vec<u8> = Vec::new();
    {
        let mut put = |p: Problem| whys.push(p.why as u8);
        let mut sink = Sink::new(&mut put);
        gd77::import(
            &gd77::Files {
                channels: &files[0],
                contacts: &files[1],
                tg_lists: &files[2],
                zones: &files[3],
            },
            &mut b2,
            &opts(),
            &mut rec,
            &mut sink,
        );
        b2.finish(&mut sink);
    }
    assert!(
        whys.iter().all(|&w| w >= 40),
        "OpenGD77 round trip refused a row: {whys:?}"
    );
    // only analog FM/NFM and DMR are written
    let exported = book
        .channels()
        .iter()
        .filter(|c| matches!(c.mode, Mode::Fm | Mode::Dmr))
        .count();
    let data_lines = String::from_utf8(files[0].clone())
        .unwrap()
        .split("\r\n")
        .filter(|l| !l.is_empty())
        .count()
        - 1;
    assert_eq!(data_lines, exported, "OpenGD77 channel count");
}

#[test]
fn icom_export() {
    use chirp::Mode;
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    load_own(&mut book, &own_files());
    let mut buf = vec![0u8; 1 << 20];
    let n = codeplug::icom::write(&book, &mut buf).expect("fits");
    golden("own.icom.csv", &buf[..n]);

    // round trip: the repeater list read back refuses nothing (notes >= 40 ok)
    let mut sp2 = Space::new(1000);
    let mut b2 = sp2.book();
    let mut rec = Box::new(Record::new());
    let mut whys: Vec<u8> = Vec::new();
    {
        let mut put = |p: Problem| whys.push(p.why as u8);
        let mut sink = Sink::new(&mut put);
        codeplug::icom::import(&buf[..n], &mut b2, &opts(), &mut rec, &mut sink);
        b2.finish(&mut sink);
    }
    assert!(
        whys.iter().all(|&w| w >= 40),
        "Icom repeater list round trip refused a row: {whys:?}"
    );
    // only analog FM/NFM and D-STAR become repeater entries
    let exported = book
        .channels()
        .iter()
        .filter(|c| matches!(c.mode, Mode::Fm | Mode::Dv))
        .count();
    let data_lines = String::from_utf8(buf[..n].to_vec())
        .unwrap()
        .split("\r\n")
        .filter(|l| !l.is_empty())
        .count()
        - 1;
    assert_eq!(data_lines, exported, "Icom repeater entry count");
}

#[test]
fn icommem_export() {
    use chirp::Mode;
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    load_own(&mut book, &own_files());
    let mut buf = vec![0u8; 1 << 20];
    let n = codeplug::icommem::write(&book, &mut buf).expect("fits");
    golden("own.icommem.csv", &buf[..n]);

    // round trip: the memory CSV read back through our own importer refuses
    // nothing (only notes >= 40 are allowed, e.g. a receive-only channel).
    let mut sp2 = Space::new(1000);
    let mut b2 = sp2.book();
    let mut rec = Box::new(Record::new());
    let mut whys: Vec<u8> = Vec::new();
    {
        let mut put = |p: Problem| whys.push(p.why as u8);
        let mut sink = Sink::new(&mut put);
        codeplug::icommem::import(&buf[..n], &mut b2, &opts(), &mut rec, &mut sink);
        b2.finish(&mut sink);
    }
    assert!(
        whys.iter().all(|&w| w >= 40),
        "Icom memory round trip refused a row: {whys:?}"
    );
    // only analog FM/WFM/AM/SSB/CW/RTTY and D-STAR channels are written
    // (the same set CHIRP holds); the digital network modes are left out.
    let exported = book
        .channels()
        .iter()
        .filter(|c| {
            matches!(
                c.mode,
                Mode::Fm
                    | Mode::Wfm
                    | Mode::Am
                    | Mode::Usb
                    | Mode::Lsb
                    | Mode::Cw
                    | Mode::Rtty
                    | Mode::Dv
            )
        })
        .count();
    let data_lines = String::from_utf8(buf[..n].to_vec())
        .unwrap()
        .split("\r\n")
        .filter(|l| !l.is_empty())
        .count()
        - 1;
    assert_eq!(data_lines, exported, "Icom memory channel count");
    assert!(exported < book.channels().len(), "some modes were skipped");
}

#[test]
fn adms_export() {
    use chirp::Mode;
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    load_own(&mut book, &own_files());
    let mut buf = vec![0u8; 1 << 20];
    let n = codeplug::adms::write(&book, &mut buf).expect("fits");
    golden("own.adms.csv", &buf[..n]);

    // No Yaesu importer exists to round-trip against; check the documented
    // shape instead: every line has 19 comma-separated fields and ends in 0.
    let text = String::from_utf8(buf[..n].to_vec()).unwrap();
    let lines: Vec<&str> = text.split("\r\n").filter(|l| !l.is_empty()).collect();
    assert!(!lines.is_empty(), "ADMS export has lines");
    for (i, l) in lines.iter().enumerate() {
        let fields: Vec<&str> = l.split(',').collect();
        assert_eq!(fields.len(), 19, "line {i} has 19 fields: {l}");
        assert_eq!(fields[0], &(i + 1).to_string(), "channel numbered from 1");
        assert_eq!(fields[18], "0", "line {i} ends in zero");
        assert!(
            fields[5] == "FM" || fields[5] == "AM",
            "line {i} mode FM or AM: {l}"
        );
    }
    // only analog FM/NFM and AM channels are written
    let exported = book
        .channels()
        .iter()
        .filter(|c| matches!(c.mode, Mode::Fm | Mode::Am))
        .count();
    assert_eq!(lines.len(), exported, "ADMS channel count");
    assert!(exported < book.channels().len(), "some modes were skipped");
}

#[test]
fn export_report_lists_what_each_target_drops() {
    use chirp::Mode;
    let mut sp = Space::new(1000);
    let mut book = sp.book();
    load_own(&mut book, &own_files());
    let mut buf = vec![0u8; 1 << 16];
    let n = codeplug::export::report(&book, &mut buf).expect("fits");
    golden("own.export_report.txt", &buf[..n]);

    // A DV channel must appear under AnyTone (which cannot hold it) and must
    // NOT appear as "left out" under Icom (which can).
    let text = String::from_utf8(buf[..n].to_vec()).unwrap();
    let dv = book
        .channels()
        .iter()
        .find(|c| c.mode == Mode::Dv)
        .expect("a DV channel");
    let dv_name = String::from_utf8(dv.name.as_bytes().to_vec()).unwrap();
    let left_out = format!("CH {} {}: ", dv.ch, dv_name);
    let anytone = text.split("OpenGD77:").next().unwrap();
    assert!(
        anytone.contains(&format!("{left_out}DV channel left out")),
        "AnyTone section should drop the DV channel:\n{anytone}"
    );
    let icom = text
        .split("Icom repeater list:")
        .nth(1)
        .unwrap()
        .split("Icom memory CSV:")
        .next()
        .unwrap();
    assert!(
        !icom.contains(&format!("{left_out}DV channel left out")),
        "Icom should keep the DV channel:\n{icom}"
    );
    // The Icom memory CSV also keeps a D-STAR channel.
    let icommem = text
        .split("Icom memory CSV:")
        .nth(1)
        .unwrap()
        .split("Yaesu FTM-6000 ADMS:")
        .next()
        .unwrap();
    assert!(
        !icommem.contains(&format!("{left_out}DV channel left out")),
        "Icom memory CSV should keep the DV channel:\n{icommem}"
    );
}
