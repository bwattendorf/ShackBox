//! DV code plugs (crates/codeplug, the merged code-plug work): the binary
//! `CODEPLUG.BIN` reader a block at a time, the CSV tokenizer, the five-file
//! loader, and every importer (CHIRP, Icom repeater/memory, AnyTone, GD-77,
//! DVRef, the people/destinations directory). Random, truncated and
//! bit-flipped files, read a block at a time from a flaky card, must never
//! panic, hang or read out of bounds, and nothing a load places may run
//! past the caller's book. Made-up calls and IDs only; nothing transmits.
#![allow(clippy::unwrap_used, dead_code)]

use codeplug::compile::BLOCK;
use codeplug::csv::Record;
use codeplug::{
    anytone, bands::Bands, bands::Region, chirpcsv, csv, directory, dm32, dvref, gd77, icom,
    icommem, Book, Channel, Dest, Files, Group, Options, Person, Sink, Store, Zone, MAX_CHANNELS,
    MAX_DESTS, MAX_RXGROUPS, MAX_ZONES,
};
use std::hint::black_box;

// ---- a tiny valid CODEPLUG.BIN, as a mutation seed ----

const CHANNELS: &[u8] =
    b"CH,NAME,SITE,MODE,RX,TX,CODE,DEST,RXGROUP,RPT1,RPT2,TXTONE,RXTONE,SKIP,LAT,LON,COMMENT\n\
1,Q1RPT FM,Q1RPT,FM,146.940,-0.6,,,,,,100.0,100.0,,10.5,-30.25,test\n\
2,DMR A,Q1RPT,DMR,440.100,5.0,1,Local 9,LOCAL,,,,,,10.5,-30.25,dmr\n\
3,DSTAR,Q2RPT,DSTAR,145.670,-0.6,,,,CQCQCQ,Q2RPT B,,,,11.0,-31.0,dstar\n";
const DESTS: &[u8] = b"NAME,MODE,ID,TYPE,NETWORK,MODULE,HOST,PORT\n\
Local 9,DMR,9,GROUP,BM,,,\n\
Parrot,DMR,9990,PRIVATE,BM,,,\n";
const RXGROUPS: &[u8] = b"GROUP,DEST\nLOCAL,Local 9\n";
const ZONES: &[u8] = b"ZONE,CH\nTest Site,1\nTest Site,2\n";
const PEOPLE: &[u8] = b"CALL,DMR_ID,NXDN_ID,P25_ID,NAME,CITY,STATE,COUNTRY\n\
W1BAW,3176424,,,ShackBox Project,,,\n\
K1ABC,3100001,,,Made Up,Town,RI,United States\n";

struct Space {
    ch: Vec<Channel>,
    ds: Vec<Dest>,
    gr: Vec<Group>,
    zn: Vec<Zone>,
    pp: Vec<Person>,
}

impl Space {
    fn new() -> Self {
        Space {
            ch: vec![Channel::EMPTY; MAX_CHANNELS],
            ds: vec![Dest::EMPTY; MAX_DESTS],
            gr: vec![Group::EMPTY; MAX_RXGROUPS],
            zn: vec![Zone::EMPTY; MAX_ZONES],
            pp: vec![Person::EMPTY; 1000],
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

fn valid_bin() -> Vec<u8> {
    let mut sp = Space::new();
    let mut book = sp.book();
    let mut rec = Box::new(Record::new());
    let files = Files {
        channels: CHANNELS,
        dests: DESTS,
        rxgroups: RXGROUPS,
        zones: ZONES,
        people: PEOPLE,
    };
    let _ = codeplug::load(&files, &mut book, &opts(), &mut rec, &mut |_p| {});
    let mut out = vec![0u8; codeplug::compile::size(&book)];
    let mut scratch = vec![0u64; codeplug::compile::scratch_len(&book)];
    let n = codeplug::compile::compile(&book, &mut scratch, &mut out).expect("compiles");
    out.truncate(n);
    out
}

// A whole file in memory, read a block at a time, optionally cut short
// after `cut` bytes (a flaky card) to exercise the read-error paths.
struct Blocks<'a> {
    data: &'a [u8],
    cut: usize,
}
impl codeplug::reader::Source for Blocks<'_> {
    fn read(&mut self, n: u32, buf: &mut [u8; BLOCK]) -> bool {
        let start = (n as usize).saturating_mul(BLOCK);
        if start >= self.cut {
            return false;
        }
        let end = start
            .saturating_add(BLOCK)
            .min(self.data.len())
            .min(self.cut);
        let Some(src) = self.data.get(start..end) else {
            return false;
        };
        if src.len() != BLOCK {
            return false; // a short tail block is a read failure
        }
        buf.copy_from_slice(src);
        true
    }
}

#[test]
fn reader_on_mutated_files() {
    let seed = valid_bin();
    // Sanity: the seed opens and verifies, so mutations start from a real
    // file.
    {
        let mut r = codeplug::reader::Reader::open(Blocks {
            data: &seed,
            cut: seed.len(),
        })
        .expect("the seed opens");
        r.verify().expect("the seed verifies");
    }
    fuzzkit::bytes("codeplug_reader", 150_000, &[&seed], 20_000, |b| {
        let src = Blocks {
            data: b,
            cut: b.len(),
        };
        if let Ok(mut r) = codeplug::reader::Reader::open(src) {
            let _ = black_box(r.verify());
            walk(&mut r);
        }
    });
}

#[test]
fn reader_queries_on_valid_file_with_fuzzed_args() {
    // The valid file (and a randomly truncated copy of it) read with fuzzed
    // indices, ids, calls and positions: the deepest code, never panicking.
    let seed = valid_bin();
    fuzzkit::run(
        fuzzkit::Config::new("codeplug_query", 200_000),
        {
            move |rng: &mut fuzzkit::Rng| {
                let cut = if rng.one_in(3) {
                    rng.range(0, seed.len())
                } else {
                    seed.len()
                };
                let args: Vec<u32> = (0..rng.range(1, 12)).map(|_| rng.u32()).collect();
                (seed.clone(), cut, args)
            }
        },
        |case: &(Vec<u8>, usize, Vec<u32>), rng| {
            let (data, cut, args) = case;
            let src = Blocks { data, cut: *cut };
            let Ok(mut r) = codeplug::reader::Reader::open(src) else {
                return;
            };
            for &a in args {
                let _ = black_box(r.channel_at(a));
                let _ = black_box(r.channel((a & 0xFFFF) as u16));
                let _ = black_box(r.zone(a));
                let _ = black_box(r.group(a));
                let _ = black_box(r.dest_at(a));
                let _ = black_box(r.person_at(a));
                let _ = black_box(r.site_at(a));
                let _ = black_box(r.dest((a & 7) as u8, (a >> 3 & 7) as u8, a));
                let _ = black_box(r.person_by_id((a & 7) as u8, a));
                let _ = black_box(r.lower_bound((a as usize) % 10, b"K1ABC"));
            }
            // calls and positions
            for call in [&b"W1BAW"[..], b"K1ABC", b"", b"/////////////////", b"ZZ9ZZ"] {
                let _ = black_box(r.person_by_call(call));
                let _ = black_box(r.site(call));
                let mut pbuf = [codeplug::reader::PersonRec::default(); 4];
                if let Ok(k) = r.people_by_call(call, 0, &mut pbuf) {
                    assert!(k <= pbuf.len());
                }
            }
            let lat = rng.u32() as i32;
            let lon = rng.u32() as i32;
            let mut near = [codeplug::reader::Near::default(); 8];
            if let Ok(k) = r.near(lat, lon, rng.u32() as i32, &mut near) {
                assert!(k <= near.len());
            }
        },
        |case: &(Vec<u8>, usize, Vec<u32>)| format!("cut {} args {:?}", case.1, case.2),
    );
}

fn walk<S: codeplug::reader::Source>(r: &mut codeplug::reader::Reader<S>) {
    for s in 0..10 {
        let _ = black_box(r.count(s));
    }
    for i in 0..6u32 {
        let _ = black_box(r.channel_at(i));
        let _ = black_box(r.dest_at(i));
        let _ = black_box(r.person_at(i));
        let _ = black_box(r.zone(i));
        let _ = black_box(r.group(i));
        let _ = black_box(r.site_at(i));
    }
    let _ = black_box(r.channel(1));
    let _ = black_box(r.person_by_call(b"W1BAW"));
    let _ = black_box(r.site(b"Q1RPT"));
}

// ---- the CSV tokenizer ----

#[test]
fn csv_tokenizer() {
    let seeds: Vec<&[u8]> = vec![
        b"a,b,c\n1,2,3\n",
        b"\"quoted, field\",\"line\nbreak\",plain\r\n",
        b"# comment\nx;y;z\n",
        CHANNELS,
        PEOPLE,
    ];
    fuzzkit::bytes("codeplug_csv", 200_000, &seeds, 6000, |b| {
        let delim = csv::sniff_delim(b);
        for comments in [true, false] {
            let mut recs = csv::Records::new(b, delim, comments);
            let mut rec = Record::new();
            let mut guard = 0u32;
            while let Some(r) = recs.next_into(&mut rec) {
                let _ = black_box(&r);
                // Reading every field of the record must stay in bounds.
                for i in 0..rec.len() + 1 {
                    let _ = black_box(rec.get(i).len());
                }
                guard += 1;
                if guard > 200_000 {
                    break;
                }
            }
        }
    });
}

// ---- the importers ----

#[test]
fn text_importers() {
    let seeds: Vec<&[u8]> = vec![
        // CHIRP CSV
        b"Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE\n1,Test,146.940,-,0.600,Tone,100.0,100.0,023,NN,023,Tone->Tone,FM,5.00,,5W,c,,,,\n",
        // Icom repeater CSV and memory CSV
        b"Group No,Group Name,Name,Sub Name,Repeater Call Sign,Gateway Call Sign,Frequency,Dup,Offset,Mode,TONE,Repeater Tone,RPT1USE,Position,Latitude,Longitude,UTC Offset\n1,Fav,Test,RI,W1ABC  B,W1ABC  G,146.940000,DUP-,0.600000,DV,,88.5Hz,YES,Approximate,41.5,-71.4,-5:00\n",
        b"CH No,Frequency,Dup,Offset,Mode,Name,TONE\n0,146.520000,,,FM,Simplex,\n",
        // AnyTone / GD-77 contact + tg lists
        b"No.,Radio ID,Name,Call Type,Call Alert\n1,9,Local 9,Group Call,None\n",
        b"TG List Name,Contact\nLOCAL,Local 9\n",
        // DVRef hosts
        b"US-Test 12345 host.example.net 42000\n",
        b"K1ABC,3100001,Made Up,,,Town,RI,United States,,,\n",
    ];
    fuzzkit::bytes("codeplug_importers", 150_000, &seeds, 8000, |b| {
        let mut sp = Space::new();
        let mut book = sp.book();
        let mut rec = Box::new(Record::new());
        let mut report = |_p: codeplug::Problem| {};
        let mut sink = Sink::new(&mut report);
        let o = opts();
        chirpcsv::import(b, &mut book, &o, &mut rec, &mut sink);
        book.clear();
        icom::import(b, &mut book, &o, &mut rec, &mut sink);
        book.clear();
        icommem::import(b, &mut book, &o, &mut rec, &mut sink);
        book.clear();
        directory::import_people(b, directory::IdIs::Dmr, &mut book, &mut rec, &mut sink);
        book.clear();
        directory::import_people(b, directory::IdIs::Nxdn, &mut book, &mut rec, &mut sink);
        book.clear();
        directory::import_dests(b, &mut book, &mut rec, &mut sink);
        book.clear();
        for s in [dvref::Source::Ysf, dvref::Source::P25, dvref::Source::Nxdn] {
            dvref::import(b, s, &mut book, &mut sink);
            book.clear();
        }
        assert!(book.channels().len() <= MAX_CHANNELS);
    });
}

#[test]
fn multi_file_importers_and_load() {
    // AnyTone and GD-77 take four files each, and the five-file loader:
    // feed the same fuzzed bytes to every slot.
    let seeds: Vec<&[u8]> = vec![CHANNELS, DESTS, RXGROUPS, ZONES, PEOPLE];
    fuzzkit::bytes("codeplug_multifile", 100_000, &seeds, 6000, |b| {
        let o = opts();
        {
            let mut sp = Space::new();
            let mut book = sp.book();
            let mut rec = Box::new(Record::new());
            let mut report = |_p: codeplug::Problem| {};
            let mut sink = Sink::new(&mut report);
            anytone::import(
                &anytone::Files {
                    channel: b,
                    talkgroups: b,
                    zone: b,
                    digital_contacts: b,
                },
                &mut book,
                &o,
                &mut rec,
                &mut sink,
            );
        }
        {
            let mut sp = Space::new();
            let mut book = sp.book();
            let mut rec = Box::new(Record::new());
            let mut report = |_p: codeplug::Problem| {};
            let mut sink = Sink::new(&mut report);
            gd77::import(
                &gd77::Files {
                    channels: b,
                    contacts: b,
                    tg_lists: b,
                    zones: b,
                },
                &mut book,
                &o,
                &mut rec,
                &mut sink,
            );
        }
        {
            let mut sp = Space::new();
            let mut book = sp.book();
            let mut rec = Box::new(Record::new());
            let mut report = |_p: codeplug::Problem| {};
            let mut sink = Sink::new(&mut report);
            dm32::import(
                &dm32::Files {
                    channels: b,
                    talkgroups: b,
                    contacts: b,
                    rx_groups: b,
                    zones: b,
                },
                &mut book,
                &o,
                &mut rec,
                &mut sink,
            );
        }
        {
            let mut sp = Space::new();
            let mut book = sp.book();
            let mut rec = Box::new(Record::new());
            let _ = codeplug::load(
                &Files {
                    channels: b,
                    dests: b,
                    rxgroups: b,
                    zones: b,
                    people: b,
                },
                &mut book,
                &o,
                &mut rec,
                &mut |_p| {},
            );
            assert!(book.channels().len() <= MAX_CHANNELS);
        }
    });
}
