//! Packet links and small frame formats: AX.25 connected mode, the BBS,
//! IL2P and FX.25, CI-V, NMEA from the GPS, D-STAR DR headers, P25
//! trunking blocks, MarsChat, ARDOP station fields and Reed-Solomon, the
//! Field Day network and the awards tables and sync protocol.
#![allow(clippy::unwrap_used, dead_code)]

use std::hint::black_box;

fn ax25_frames() -> Vec<Vec<u8>> {
    use aprs::ax25::{encode_frame, encode_ui, Addr, Fields};
    let a = Addr::parse("W1BAW-1").unwrap();
    let b = Addr::parse("K1ABC").unwrap();
    let mut v = Vec::new();
    let mut out = [0u8; 400];
    let n = encode_ui(&a, &b, &[], b"hello", &mut out).unwrap();
    v.push(out[..n].to_vec());
    // SABM, UA, DISC, RR, an I frame, FRMR: control bytes on a two-address frame
    for (ctl, info) in [
        (0x3Fu8, &b""[..]),
        (0x73, b""),
        (0x53, b""),
        (0x21, b""),
        (0x00, b"L\r"),
        (0x10, b"R 1\r"),
        (0x87, b"\x00\x00\x00"),
        (0x6F, b""),
    ] {
        let mut out = [0u8; 400];
        let f = Fields {
            dst: &a,
            src: &b,
            digis: &[],
            cr: aprs::ax25::CmdResp::Command,
            control: ctl,
            pid: if ctl & 1 == 0 { Some(0xF0) } else { None },
            info,
        };
        if let Some(n) = encode_frame(&f, &mut out) {
            v.push(out[..n].to_vec());
        }
    }
    v
}

#[test]
fn ax25_link_and_bbs() {
    let seeds = ax25_frames();
    fuzzkit::run(
        fuzzkit::Config::new("ax25link", 20_000),
        {
            let seeds = seeds.clone();
            move |rng: &mut fuzzkit::Rng| {
                (0..rng.range(1, 40))
                    .map(|_| fuzzkit::gen_bytes(rng, &seeds, 400))
                    .collect::<Vec<_>>()
            }
        },
        |frames: &Vec<Vec<u8>>, rng| {
            let me = aprs::ax25::Addr::parse("W1BAW-1").unwrap();
            let mut cfg = ax25link::Config::DEFAULT;
            cfg.extended = rng.one_in(2);
            let mut l = Box::new(ax25link::Link::new(me, cfg));
            l.listen(true);
            let mut bbs = bbs::session::Session::new(
                bbs::parse_call(b"W1BAW-1").unwrap(),
                bbs::parse_call(b"W1BAW").unwrap(),
            );
            let mut store = Box::new(bbs::store::MemStore::<8>::new());
            let mut buf = [0u8; 512];
            for f in frames {
                l.rx_frame(f);
                while let Some(e) = l.poll_event() {
                    let _ = black_box(e);
                }
                let n = l.read(&mut buf);
                if n > 0 {
                    if !bbs.active() {
                        bbs.start(store.as_ref(), bbs::parse_call(b"K1ABC").unwrap());
                    }
                    let _ = black_box(bbs.feed(store.as_mut(), &buf[..n]));
                    let mut o = [0u8; 256];
                    while bbs.take_output(&mut o) > 0 {}
                }
                l.tick(rng.below(10_000) as u32);
                while let Some(n) = l.poll_tx(&mut buf) {
                    assert!(n <= buf.len());
                }
            }
        },
        |frames: &Vec<Vec<u8>>| {
            frames
                .iter()
                .map(|f| fuzzkit::show_bytes(f))
                .collect::<Vec<_>>()
                .join("\n")
        },
    );
}

#[test]
fn bbs_commands() {
    let s: &[u8] = b"L\rR 1\rS W1BAW\rSubject here\rText line\r/EX\rK 1\rH\rB\r";
    fuzzkit::bytes(
        "bbs_feed",
        50_000,
        &[s, b"S K1ABC-15\r\r\r/EX\rR 99999999999\r"],
        3000,
        |b| {
            let mut bbs = bbs::session::Session::new(
                bbs::parse_call(b"W1BAW-1").unwrap(),
                bbs::parse_call(b"W1BAW").unwrap(),
            );
            let mut store = Box::new(bbs::store::MemStore::<4>::new());
            bbs.start(store.as_ref(), bbs::parse_call(b"K1ABC").unwrap());
            let mut out = [0u8; 256];
            let mut at = 0;
            let mut stuck = 0;
            while at < b.len() {
                let n = bbs.feed(store.as_mut(), &b[at..]);
                at += n;
                let t = bbs.take_output(&mut out);
                assert!(t <= out.len());
                stuck = if n == 0 && t == 0 { stuck + 1 } else { 0 };
                assert!(stuck < 3, "the BBS takes no input and gives no output");
            }
            let _ = black_box(bbs::parse_call(b));
        },
    );
}

/// CRC-16/X.25 as fdnet's wire format uses it (written here again, so the
/// test does not lean on the crate's own copy).
fn crc16_x25(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &b in data {
        crc ^= u16::from(b);
        for _ in 0..8 {
            crc = if crc & 1 != 0 {
                (crc >> 1) ^ 0x8408
            } else {
                crc >> 1
            };
        }
    }
    !crc
}

fn bytes_to_bits(b: &[u8], msb: bool) -> Vec<u8> {
    b.iter()
        .flat_map(|x| {
            (0..8).map(move |k| {
                if msb {
                    (x >> (7 - k)) & 1
                } else {
                    (x >> k) & 1
                }
            })
        })
        .collect()
}

#[test]
fn il2p_header_and_receiver() {
    let frames = ax25_frames();
    let mut seeds = Vec::new();
    let mut headers = Vec::new();
    for f in &frames {
        let mut out = [0u8; 2000];
        for crc in [false, true] {
            if let Ok(e) = il2p::tx::encode(f, crc, &mut out) {
                let mut bits = vec![0u8; 64];
                for msb in [true, false] {
                    bits.extend(bytes_to_bits(&out[..e.len], msb));
                }
                seeds.push(bits);
                headers.push(out[..e.len.min(40)].to_vec());
            }
        }
    }
    let r: Vec<&[u8]> = headers.iter().map(|v| v.as_slice()).collect();
    fuzzkit::bytes("il2p_header", 200_000, &r, 40, |b| {
        let mut out = [0u8; 1100];
        let _ = black_box(il2p::header::parse(
            &fuzzkit::arr::<{ il2p::header::HEADER_LEN }>(b),
            &mut out,
        ));
        let _ = black_box(il2p::hamming::decode_crc(&fuzzkit::arr::<4>(b)));
    });
    fuzzkit::bits("il2p_rx", 20_000, &seeds, 20_000, |bits| {
        for crc in [false, true] {
            let mut rx = Box::new(il2p::rx::Receiver::new());
            rx.set_trailing_crc(crc);
            rx.set_sync_errors(1);
            for &b in bits {
                if let Some(e) = rx.push(b) {
                    let _ = black_box(e);
                    let _ = black_box(rx.frame().len());
                }
            }
        }
    });
}

#[test]
fn fx25_receiver_and_rs() {
    let frames = ax25_frames();
    let mut seeds = Vec::new();
    for f in &frames {
        for check in [16, 32, 64] {
            let mut out = [0u8; 400];
            if let Ok(e) = fx25::tx::encode(f, check, &mut out) {
                let mut bits = vec![0u8; 32];
                bits.extend(bytes_to_bits(&out[..e.len], false));
                seeds.push(bits);
            }
        }
    }
    fuzzkit::bits("fx25_rx", 20_000, &seeds, 6000, |bits| {
        let mut rx = Box::new(fx25::rx::Receiver::new());
        rx.set_tag_errors(2);
        let mut both = Box::new(fx25::rx::Combined::new());
        for &b in bits {
            let _ = black_box(rx.push(b));
            let _ = black_box(both.push(b));
        }
    });
    fuzzkit::bytes("fx25_rs", 50_000, &[], 260, |b| {
        let Some((&cfg, rest)) = b.split_first() else {
            return;
        };
        let nroots = [0usize, 1, 2, 16, 32, 64, 255, 300][usize::from(cfg & 7)];
        if let Ok(rs) = fx25::rs::Rs::new(nroots, usize::from(cfg >> 3)) {
            let mut block = rest.to_vec();
            let before = block.clone();
            if rs.decode(&mut block).is_err() {
                assert_eq!(block, before, "a failed decode changed the block");
            }
        }
    });
}

#[test]
fn civ_frames_and_responder() {
    let seeds: Vec<&[u8]> = vec![
        b"\xFE\xFE\xA4\xE0\x03\xFD",
        b"\xFE\xFE\xA4\xE0\x05\x00\x40\x07\x14\x00\xFD",
        b"\xFE\xFE\xA4\xE0\x1A\x00\x00\x01\xFD\xFE\xFE\xA4\xE0\x14\x0A\xFD",
        b"\xFE\xFE\xA4\xE0\x1A\xD0\xFD",
        b"\xFE\xFE\xA4\xE0\x1C\x00\x01\xFD",
    ];
    fuzzkit::bytes("civ", 100_000, &seeds, 2000, |b| {
        let mut p = civ::Parser::new();
        let mut echo = civ::EchoCheck::new();
        for &c in b {
            if let Some(civ::Event::Frame(f)) = p.push(c) {
                let _ = black_box(civ::command::decode(&f));
            }
            let _ = black_box(echo.push(c));
        }
        let mut st = Box::new(civ::Station::new(civ::IC705_ADDR));
        let mut radio = Box::new(civ::model::RadioModel::new());
        st.push(b, radio.as_mut());
        let mut out = [0u8; 4096];
        loop {
            let n = st.read(&mut out);
            if n == 0 {
                break;
            }
            assert!(n <= out.len());
        }
        let _ = black_box(civ::mem::MemRec::decode(b));
        let _ = black_box(civ::guard::check_bytes(b));
    });
}

#[test]
fn nmea_sentences() {
    // made-up sentences (open ocean near 10 N 40 W), checksums computed here
    fn sentence(body: &str) -> String {
        let x = body.bytes().fold(0u8, |a, b| a ^ b);
        format!("${body}*{x:02X}\r\n")
    }
    let s: String = [
        "GPRMC,101530,A,1000.500,N,04000.250,W,012.5,090.0,201226,,,A",
        "GPGGA,101530,1000.500,N,04000.250,W,1,08,0.9,12.0,M,30.0,M,,",
        "GNGSA,A,3,04,05,,09,12,,,24,,,,,2.5,1.3,2.1",
        "GPGSV,2,1,08,01,40,083,46,02,17,308,41,12,07,344,39,14,22,228,45",
        "GPZDA,101530.00,20,12,2026,00,00",
    ]
    .iter()
    .map(|b| sentence(b))
    .collect();
    let s = s.as_bytes().to_vec();
    let s: &[u8] = &s;
    let mut a = nmea::Assembler::new();
    assert!(
        s.iter().filter_map(|&c| a.push(c)).count() > 0,
        "the seed sentences give no fix"
    );
    fuzzkit::bytes("nmea", 100_000, &[s], 4000, |b| {
        let mut a = nmea::Assembler::new();
        for &c in b {
            if let Some(f) = a.push(c) {
                let _ = black_box(f);
            }
        }
        let _ = black_box(a.counts());
    });
}

#[test]
fn dstar_dr_header() {
    let h: &[u8] = b"\x00\x00\x00W1BAW  BW1BAW  GCQCQCQ  W1BAW   ID51\x00\x00";
    fuzzkit::bytes("dstar_header", 100_000, &[h], 80, |b| {
        let _ = black_box(dstar_dr::parse_header(b));
        let _ = black_box(dstar_dr::call8(b));
    });
}

#[test]
fn p25_trunking_blocks() {
    fuzzkit::bytes("p25_tsbk", 200_000, &[], 12, |b| {
        let t = p25trunk::tsbk::parse(&fuzzkit::arr::<12>(b));
        let _ = black_box(t);
        let w = u64::from_le_bytes(fuzzkit::arr::<8>(b));
        let _ = black_box(p25trunk::bch::decode(w));
    });
    fuzzkit::soft("p25_trellis", 3_000, p25trunk::trellis::CODED, |x| {
        let a: [f32; p25trunk::trellis::CODED] = x.try_into().unwrap();
        let _ = black_box(p25trunk::trellis::decode(&a));
    });
}

#[test]
fn marschat_frames() {
    fuzzkit::bytes("marschat", 200_000, &[], 7, |b| {
        let bits = marschat::frame::from_bytes(&fuzzkit::arr::<7>(b));
        let _ = black_box(marschat::frame::classify(bits));
        let _ = black_box(marschat::frame::is_marschat(bits));
    });
}

#[test]
fn ardop_fields_and_rs() {
    fuzzkit::bytes(
        "ardop_station",
        100_000,
        &[b"W1BAW-7", b"FN42ab", b"K1ABC"],
        40,
        |b| {
            if let Ok(s) = ardop::station::StationId::parse(b) {
                let _ = black_box(s);
            }
            let _ = black_box(ardop::station::Grid::parse(b));
            let _ = black_box(ardop::station::unpack6(&fuzzkit::arr::<6>(b)));
        },
    );
    fuzzkit::bytes("ardop_rs", 50_000, &[], 256, |b| {
        let Some((&cfg, rest)) = b.split_first() else {
            return;
        };
        let mut block = rest.to_vec();
        let before = block.clone();
        if ardop::rs::decode(&mut block, usize::from(cfg)).is_err() {
            assert_eq!(block, before, "a failed decode changed the block");
        }
    });
}

#[test]
fn fdnet_wire() {
    fuzzkit::bytes("fdnet_wire", 200_000, &[], 260, |b| {
        let _ = black_box(fdnet::wire::parse(b));
        // with the CRC made right, the parser behind it sees the bytes
        if b.len() >= 7 && b.len() <= 255 {
            let mut v = b.to_vec();
            let n = v.len() - 2;
            let c = crc16_x25(&v[..n]).to_le_bytes();
            v[n..].copy_from_slice(&c);
            let _ = black_box(fdnet::wire::parse(&v));
        }
    });
}

#[test]
fn awards_calls_table_and_sync() {
    fuzzkit::bytes(
        "awards_call",
        200_000,
        &[b"W1BAW", b"VE3/W1BAW/P", b"KH6/K1ABC/MM"],
        40,
        |b| {
            let _ = black_box(awards::call::Call::parse(b));
        },
    );
    fuzzkit::bytes("awards_sync", 100_000, &[], 600, |b| {
        let key = [7u8; 32];
        for k in [None, Some(&key)] {
            if let Ok((f, n)) = awards::sync::proto::decode(b, k) {
                assert!(n <= b.len());
                let _ = black_box(f);
            }
        }
        use awards::sync::proto as p;
        let _ = black_box((
            p::Hello::parse(b),
            p::Claim::parse(b),
            p::Offer::parse(b),
            p::Request::parse(b),
        ));
        let _ = black_box((p::parse_records(b), p::parse_ack(b)));
        if let Some(it) = p::parse_confirm(b) {
            let _ = black_box(it.take(10_000).count());
        }
    });
}
