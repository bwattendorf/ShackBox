//! Text and network formats: Winlink (B2F lines, proposals, messages,
//! LZHUF, the session), web mic packets, PSKReporter grids, the call
//! lookups (QRZ, HamQTH, RadioID, aprs.fi) and their cache, the Winlink
//! gateway lists, and the user's own card files: net lists, macros, keyer
//! memories, voice memories, Morse trainer files, saved settings.
#![allow(clippy::unwrap_used, dead_code)]

use std::hint::black_box;

#[path = "../../winlink/tests/common/mod.rs"]
mod wl_common;

// ---- Winlink ----

#[test]
fn winlink_lines_and_messages() {
    let seeds: Vec<&[u8]> = vec![
        b"[WL2K-5.0-B2FWIHJM$]",
        b"FC EM OUTMSG000001 1234 567 0",
        b"FS +-=!A",
        b"Mid: ABCDEFGHIJKL\r\nDate: 2026/12/20 12:34\r\nType: Private\r\nFrom: W1BAW\r\nTo: K1ABC\r\nSubject: Test\r\nMbo: W1BAW\r\nBody: 11\r\nFile: 3 a.txt\r\n\r\nHello there\r\nabc",
        b"2026/12/20 12:34",
    ];
    fuzzkit::bytes("winlink_text", 200_000, &seeds, 3000, |b| {
        let _ = black_box((winlink::proto::sid_has_b2f(b), winlink::proto::is_sid(b)));
        let _ = black_box(winlink::proto::parse_proposal(b));
        let mut ans = [winlink::store::Answer::Accept; winlink::proto::MAX_PROPS];
        let _ = black_box(winlink::proto::parse_answers(b, &mut ans));
        if let Ok(m) = winlink::message::parse(b) {
            let _ = black_box(m.from());
        }
        let _ = black_box(winlink::message::Date::parse(b));
        let mut sum = winlink::proto::PropSum::default();
        sum.add_line(b);
        let _ = black_box(sum.value());
    });
}

#[test]
fn lzhuf_decompress() {
    let mut z = Box::new(winlink::lzhuf::Lzhuf::new());
    let mut seeds = Vec::new();
    for text in [
        &b"Hello Winlink from W1BAW, a made-up message body.\r\n"[..],
        &[b'A'; 3000],
        b"",
    ] {
        let mut out = vec![0u8; 8000];
        if let Ok(n) = winlink::lzhuf::compress(&mut z, text, &mut out) {
            seeds.push(out[..n].to_vec());
        }
    }
    let r: Vec<&[u8]> = seeds.iter().map(|v| v.as_slice()).collect();
    fuzzkit::bytes("lzhuf", 20_000, &r, 8000, |b| {
        let mut z = Box::new(winlink::lzhuf::Lzhuf::new());
        let _ = black_box(winlink::lzhuf::header(b));
        let _ = black_box(winlink::lzhuf::check_crc(b));
        for cap in [0usize, 10, 70_000] {
            let mut out = vec![0u8; cap];
            if let Ok(n) = winlink::lzhuf::decompress(&mut z, b, &mut out) {
                assert!(n <= cap);
            }
        }
    });
}

#[test]
fn winlink_session_on_received_bytes() {
    let seeds: Vec<&[u8]> = vec![
        b"Welcome\r\n[WL2K-5.0-B2FWIHJM$]\r\n;PQ: 23753528\r\nCMS>\r\n",
        b"FC EM INMSG0000001 100 80 0\rF> 3F\r",
        b"FS +\r",
        b"FQ\r",
        b"FF\r",
        b"\x01\x05title\x000\x00\x02\x10abcdefghijklmnop\x04\x00",
    ];
    fuzzkit::run(
        fuzzkit::Config::new("winlink_session", 10_000),
        {
            let seeds: Vec<Vec<u8>> = seeds.iter().map(|s| s.to_vec()).collect();
            move |rng: &mut fuzzkit::Rng| {
                (0..rng.range(1, 30))
                    .map(|_| fuzzkit::gen_bytes(rng, &seeds, 600))
                    .collect::<Vec<_>>()
            }
        },
        |chunks: &Vec<Vec<u8>>, rng| {
            let role = if rng.one_in(2) {
                winlink::session::Role::Client
            } else {
                winlink::session::Role::Gateway
            };
            let mut cfg = winlink::session::Config::new(role, b"W1BAW");
            cfg.set_challenge(b"23753528");
            let mut s = Box::new(winlink::session::Session::new(cfg));
            let mut st = wl_common::MemStore::default();
            let mut now = 0u64;
            s.start(now, &mut st);
            let mut out = [0u8; 1024];
            for c in chunks {
                s.on_rx(c, &mut st);
                now += rng.below(20_000) as u64;
                s.tick(now, rng.one_in(2));
                for _ in 0..64 {
                    if s.poll_tx(&mut out, &mut st) == 0 {
                        break;
                    }
                }
                while let Some(e) = s.next_event() {
                    let _ = black_box(e);
                }
                let _ = black_box((s.error_text(), s.remote_call(), s.progress()));
            }
        },
        |chunks: &Vec<Vec<u8>>| {
            chunks
                .iter()
                .map(|f| fuzzkit::show_bytes(f))
                .collect::<Vec<_>>()
                .join("\n")
        },
    );
}

// ---- web mic, PSKReporter, hamclock, VARA seeds ----

#[test]
fn webmic_packets() {
    fuzzkit::bytes("webmic", 100_000, &[], 2000, |b| {
        let _ = black_box(winlink_free_webmic(b));
    });
}

fn winlink_free_webmic(b: &[u8]) -> bool {
    let ok = webmic::parse(b).is_ok();
    let mut s = Box::new(webmic::Stream::<4096>::new(webmic::Config::DEFAULT));
    let mut t = 0;
    for piece in b.chunks(97) {
        t += 40;
        let _ = black_box(s.push(t, true, piece));
    }
    ok
}

#[test]
fn small_text_fields() {
    fuzzkit::text(
        "small_fields",
        200_000,
        &["FN42", "FN42ab", "20261220T123456Z", "W1BAW"],
        40,
        |s| {
            let _ = black_box(pskreport::grid::Grid::parse(s));
            let _ = black_box(hamclock::time::parse_tag(s.as_bytes()));
            let _ = black_box(vara::store::load_seeds(s.as_bytes()));
            let _ = black_box(weather::time::parse_iso(s.as_bytes()));
        },
    );
}

// ---- call lookups ----

#[test]
fn lookup_answers() {
    let seeds: Vec<&[u8]> = vec![
        b"<?xml version=\"1.0\"?><QRZDatabase><Session><Key>abc123</Key><Count>1</Count></Session><Callsign><call>W1BAW</call><fname>Test</fname><name>Op</name><addr2>Town</addr2><state>RI</state><country>United States</country><grid>FN42</grid><lat>42.0</lat><lon>-71.0</lon></Callsign></QRZDatabase>",
        b"<?xml version=\"1.0\"?><HamQTH><session><session_id>0123456789abcdef</session_id></session><search><callsign>W1BAW</callsign><nick>T</nick><grid>FN42</grid><latitude>42.0</latitude><longitude>-71.0</longitude></search></HamQTH>",
        b"{\"count\":1,\"results\":[{\"id\":3100001,\"callsign\":\"W1BAW\",\"fname\":\"Test\",\"city\":\"Town\",\"state\":\"RI\",\"country\":\"United States\"}]}",
        b"{\"command\":\"get\",\"result\":\"ok\",\"what\":\"loc\",\"found\":1,\"entries\":[{\"name\":\"W1BAW-9\",\"lat\":\"42.0\",\"lng\":\"-71.0\",\"time\":\"1766246000\",\"lasttime\":\"1766246000\",\"comment\":\"x\"}]}",
        b"{\"result\":\"ok\",\"what\":\"wx\",\"found\":1,\"entries\":[{\"name\":\"W1BAW\",\"time\":\"1766246000\",\"temp\":\"5.0\",\"pressure\":\"1013\",\"humidity\":\"50\",\"wind_speed\":\"3\"}]}",
    ];
    fuzzkit::bytes("lookups", 50_000, &seeds, 8000, |b| {
        let _ = black_box(lookups::qrz::parse_session(b));
        let _ = black_box(lookups::qrz::parse_call(b));
        let _ = black_box(lookups::hamqth::parse_session(b));
        let _ = black_box(lookups::hamqth::parse_call(b));
        let _ = black_box(lookups::aprsfi::parse_loc(b));
        let _ = black_box(lookups::aprsfi::parse_wx(b));
        let mut users = [lookups::record::DmrUser::default(); 4];
        if let Ok(n) = lookups::radioid::parse_users(b, &mut users) {
            assert!(n <= users.len());
        }
        let _ = black_box(lookups::cache::Entry::unpack(b));
        let s = String::from_utf8_lossy(b);
        let _ = black_box(lookups::secret::Secret::<64>::parse(&s));
        let _ = black_box(lookups::text::Text::<32>::from_str_lossy(&s));
    });
}

// ---- Winlink gateway lists ----

struct Sink(usize);
impl wlgw::json::Sink for Sink {
    fn open(&mut self, depth: usize, key: &[u8], _array: bool) {
        self.0 += depth + key.len();
    }
    fn close(&mut self, depth: usize, _array: bool) {
        self.0 += depth;
    }
    fn scalar(
        &mut self,
        depth: usize,
        key: &[u8],
        _kind: wlgw::json::Kind,
        value: &[u8],
        _cut: bool,
    ) {
        self.0 += depth + key.len() + value.len();
    }
}

#[test]
fn gateway_lists() {
    let seeds: Vec<&[u8]> = vec![
        b"{\"Channels\":[{\"Callsign\":\"W1BAW-10\",\"Gridsquare\":\"FN42\",\"Frequency\":145010000,\"Mode\":0,\"Baud\":1200,\"Hours\":\"00-23\"}],\"ResponseStatus\":{}}",
        b"W1BAW-10 FN42aa 145010 1200 PKT\r\nK1ABC-10 FN31 7103500 ARDOP 2000\r\n",
        b"[[1,2,[3,{\"a\":[true,false,null,-1.5e3,\"x\\u0041\\\"\"]}]]]",
    ];
    fuzzkit::bytes("wlgw", 50_000, &seeds, 8000, |b| {
        let mut p = wlgw::json::Parser::new();
        let mut sink = Sink(0);
        for piece in b.chunks(61) {
            if p.feed(piece, &mut sink).is_err() {
                break;
            }
        }
        let mut r = wlgw::status::StatusReader::new();
        let _ = r.feed(b, &mut |c| {
            let _ = black_box(c);
        });
        let mut fr = wlgw::file::Reader::new();
        let _ = fr.feed(b, &mut |c| {
            let _ = black_box(c);
        });
        let _ = black_box(wlgw::file::parse_header(&fuzzkit::arr::<
            { wlgw::file::HEADER_LEN },
        >(b)));
        let _ = black_box(wlgw::file::decode(&fuzzkit::arr::<
            { wlgw::file::RECORD_LEN },
        >(b)));
        let _ = black_box(wlgw::catalog::is_item(b));
    });
}

// ---- the user's card files ----

#[test]
fn card_text_files() {
    let seeds: Vec<&[u8]> = vec![
        b"# nets\nARES 2m;146940000;FM;Sun 20:00;tone=100.0\nHF net;3940000;LSB;daily 07:30\n",
        b"F1=CQ CQ DE {MYCALL} {MYCALL} K\nF2={CALL} 5NN {EXCH}\nF3=TU {MYCALL}\n",
        b"CQ POTA DE {MYCALL} K\n{CALL} UR {RST} {RST} BK\n",
        b"VVV\nTHE QUICK BROWN FOX\n\nChapter 2\n",
    ];
    fuzzkit::bytes("card_text", 50_000, &seeds, 6000, |b| {
        let mut nets = Box::new(emergency::netlist::NetList::<8>::new());
        let _ = black_box(nets.load(b));
        let mut m = Box::new(macros::store::Store::new());
        let mut bad = 0u32;
        let _ = black_box(m.load(b, &mut |_, _| bad += 1));
        let s = String::from_utf8_lossy(b);
        let _ = black_box(kmem::check(&s));
        let mut script = cwassist::qso::Script::new();
        for l in s.lines().take(40) {
            let _ = script.push(l);
        }
        let mut w = skimmer::call::Words::new();
        for t in s.split_whitespace().take(500) {
            let _ = black_box(w.feed(t));
        }
        let mut idx = Box::new(morse_trainer::file::FileIndex::new());
        if let Ok(n) = idx.build(b) {
            for i in 0..n.min(50) {
                let _ = black_box(idx.item(b, i));
            }
        }
        let mut book = Box::new(morse_trainer::book::Book::new());
        let mut at = 0;
        while at < b.len() {
            let n = book.push(&b[at..]);
            if n == 0 {
                break;
            }
            at += n;
        }
    });
}

#[test]
fn saved_binary_records() {
    let set = morse_trainer::settings::Settings::default();
    let mut sb = [0u8; morse_trainer::settings::Settings::BYTES];
    set.to_bytes(&mut sb);
    let pr = morse_trainer::progress::Progress::default();
    let mut pb = [0u8; morse_trainer::progress::Progress::BYTES];
    pr.to_bytes(&mut pb);
    let mut rec = voicemem::Recorder::new(b"TEST", 0, 8000, 8000);
    let mut pcmbuf = [0u8; 4000];
    let (n, _) = rec.push(&[1000i16; 2000], &mut pcmbuf);
    let mut tail = [0u8; 64];
    let (_, h) = rec.finish(&mut tail);
    let mut vh = h.to_bytes().to_vec();
    vh.extend_from_slice(&pcmbuf[..n]);
    fuzzkit::bytes("saved_records", 100_000, &[&sb, &pb, &vh], 1000, |b| {
        let _ = black_box(morse_trainer::settings::Settings::from_bytes(b));
        let _ = black_box(morse_trainer::settings::Snapshots::from_bytes(b));
        let _ = black_box(morse_trainer::progress::Progress::from_bytes(b));
        let _ = black_box(voicemem::Header::parse(b));
        if let Ok(mut p) = voicemem::Player::new(b) {
            let mut pcm = [0i16; 300];
            let data = b.get(voicemem::HEADER_LEN..).unwrap_or(&[]);
            let mut at = 0;
            while at < data.len() {
                let (used, made) = p.push(&data[at..], &mut pcm);
                assert!(made <= pcm.len());
                if used == 0 {
                    break;
                }
                at += used;
            }
        }
    });
}

#[test]
fn awards_prefix_table_and_lotw_report() {
    let table: &[u8] = b"# entity table\nE,291,5,8,United States,NA\nK,291\nW,291\nN,291\nAA,291\nE,1,5,9,Canada,NA\nVE,1\n=W1BAW,291\n";
    let lotw: &[u8] = b"ARRL Logbook of the World Status Report\n<PROGRAMID:4>LoTW\n<eoh>\n<CALL:5>K1ABC<BAND:3>20M<MODE:3>FT8<QSO_DATE:8>20261215<TIME_ON:6>120000<QSL_RCVD:1>Y<DXCC:3>291<STATE:2>MA<eor>\n";
    fuzzkit::bytes("awards_files", 50_000, &[table, lotw], 6000, |b| {
        let (e, k) = awards::table::PrefixTable::count(b);
        let mut ents = vec![awards::table::Entity::default(); e.min(500)];
        let mut keys = vec![awards::table::Key::default(); k.min(2000)];
        if let Ok(t) = awards::table::PrefixTable::load(b, &mut ents, &mut keys) {
            for c in [&b"W1BAW"[..], b"VE3XYZ", b"", b"/////"] {
                let _ = black_box(t.lookup(c));
            }
        }
        let _ = black_box(awards::sync::lotw::read(b, |q| {
            let _ = black_box(q);
        }));
    });
}

/// Records with a CRC-32 at the end: the CRC made right again after the
/// mutation, so the field checks behind it are reached.
fn fix_tail_crc(v: &mut [u8]) {
    let at = if v.len() == lookups::cache::RECORD_LEN {
        188
    } else {
        v.len().saturating_sub(4)
    };
    if v.len() >= at + 4 && at > 0 {
        let c = fuzzkit::crc32(&v[..at]).to_le_bytes();
        v[at..at + 4].copy_from_slice(&c);
    }
}

#[test]
fn saved_records_behind_their_crc() {
    let set = morse_trainer::settings::Settings::default();
    let mut sb = [0u8; morse_trainer::settings::Settings::BYTES];
    set.to_bytes(&mut sb);
    let mut snaps = morse_trainer::settings::Snapshots::new();
    assert!(snaps.store(0, &set));
    let mut nb = [0u8; morse_trainer::settings::Snapshots::BYTES];
    snaps.to_bytes(&mut nb);
    let pr = morse_trainer::progress::Progress::default();
    let mut pb = [0u8; morse_trainer::progress::Progress::BYTES];
    pr.to_bytes(&mut pb);
    let rec = lookups::qrz::parse_call(b"<QRZDatabase><Callsign><call>W1BAW</call><fname>Test</fname><grid>FN42</grid><lat>42.0</lat><lon>-71.0</lon></Callsign></QRZDatabase>").unwrap();
    let cb = lookups::cache::Entry {
        source: lookups::Service::Qrz,
        fetched_s: 1_766_246_000,
        rec,
    }
    .pack();
    // the fix-up must agree with each record's own CRC, or the test would
    // only ever exercise the CRC check
    for good in [&sb[..], &nb[..], &pb[..], &cb[..]] {
        let mut v = good.to_vec();
        fix_tail_crc(&mut v);
        assert_eq!(
            v, good,
            "the test's CRC fix-up does not match the record's CRC"
        );
    }
    assert!(morse_trainer::progress::Progress::from_bytes(&pb).is_some());
    assert!(lookups::cache::Entry::unpack(&cb).is_some());
    fuzzkit::bytes_fixed(
        "crc_records",
        100_000,
        &[&sb, &nb, &pb, &cb],
        2000,
        |v: &mut Vec<u8>| fix_tail_crc(v),
        |b| {
            let _ = black_box(morse_trainer::settings::Settings::from_bytes(b));
            let _ = black_box(morse_trainer::settings::Snapshots::from_bytes(b));
            let _ = black_box(morse_trainer::progress::Progress::from_bytes(b));
            if let Some(e) = lookups::cache::Entry::unpack(b) {
                // what unpacks packs to a record that unpacks to the same
                // (the reserved bytes 7 and 168..188 are not checked on reading,
                // so the bytes themselves need not come back)
                let p = e.pack();
                let again = lookups::cache::Entry::unpack(&p).expect("a packed record unpacks");
                assert_eq!(again.pack(), p, "cache record does not round-trip");
            }
        },
    );
}
