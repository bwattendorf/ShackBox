//! AIS, ACARS, POCSAG and NAVTEX: their message decoders from bytes or
//! bits, and their receivers from audio.
#![allow(clippy::unwrap_used, dead_code)]

use std::hint::black_box;

#[path = "../../acars/tests/common/mod.rs"]
mod acars_tx;
#[path = "../../ais/tests/common/mod.rs"]
mod ais_tx;
#[path = "../../navtex/tests/common/mod.rs"]
mod navtex_tx;
#[path = "../../pocsag/tests/common/mod.rs"]
mod pocsag_tx;

// ---- AIS (made-up MMSIs, the 9-digit test pattern; positions are
// arbitrary points at sea) ----

fn ais_msgs() -> Vec<Vec<u8>> {
    vec![
        ais_tx::type1(123_456_789, -42_000_000, 25_000_000, 102, 1800, 180, 30),
        ais_tx::type18(987_654_321, 1_000_000, -2_000_000, 50, 900),
        ais_tx::type24a(111_111_111, "TEST VESSEL"),
        ais_tx::type24b(111_111_111, 37, "W1BAW", (10, 5, 2, 2)),
        ais_tx::type5(222_222_222, 1_234_567, "W1BAW", "MADE UP NAME", "NOWHERE"),
    ]
}

#[test]
fn ais_message_decode() {
    let m = ais_msgs();
    let r: Vec<&[u8]> = m.iter().map(|v| v.as_slice()).collect();
    fuzzkit::bytes("ais_msg", 300_000, &r, 200, |b| {
        if let Some(m) = ais::msg::Message::decode(b) {
            let _ = black_box(format!("{m:?}"));
        }
    });
}

#[test]
fn ais_receiver_audio() {
    let air = ais_tx::Air::new(48_000);
    let seeds = vec![
        air.signal(&ais_msgs()),
        ais_tx::Air::new(24_000).signal(&ais_msgs()[..2]),
    ];
    fuzzkit::audio_from("ais_rx", 1_000_000, seeds, 48_000 * 2, |x, rng| {
        let rate = if x.len() % 2 == 0 { 48_000 } else { 24_000 };
        let mut rx = Box::new(ais::rx::Receiver::new(rate).unwrap());
        fuzzkit::feed(x, rng, |c| {
            rx.push(c);
            while let Some(m) = rx.read() {
                let _ = black_box(ais::msg::Message::decode(m.bytes()));
            }
        });
    });
}

// ---- ACARS (made-up registrations and flights) ----

fn acars_blocks() -> Vec<acars_tx::Blk> {
    let mut nak = acars_tx::Blk::new(b".N12345", b"_\x7f", b'5', b"");
    nak.ack = 0x15;
    vec![
        acars_tx::Blk::new(b".N12345", b"H1", b'3', b"M01AXX0001POSN42123W071456,,"),
        acars_tx::Blk::new(b".G-ABCD", b"5Z", b'7', b"M02ABA0001SECOND"),
        nak,
    ]
}

fn acars_audio(blocks: &[acars_tx::Blk]) -> Vec<i16> {
    let tx = acars_tx::Tx::default();
    let mut a = acars_tx::silence(2400);
    for b in blocks {
        a.extend(tx.msk(&b.bits()));
        a.extend(acars_tx::silence(2400));
    }
    acars_tx::to_i16(&a)
}

#[test]
fn acars_framer_bits() {
    let seeds: Vec<Vec<u8>> = acars_blocks()
        .iter()
        .map(|b| b.bits().iter().map(|&x| u8::from(x)).collect())
        .collect();
    fuzzkit::bits("acars_bits", 100_000, &seeds, 8000, |bits| {
        let mut hunt = acars::block::Hunt::new();
        let mut framer = acars::block::Framer::new();
        let mut asm = acars::message::Assembler::new();
        for &b in bits {
            let bit = b == 1;
            if framer.inside() {
                if let Some(blk) = framer.push_bit(bit) {
                    let _ = black_box((
                        blk.mode(),
                        blk.address(),
                        blk.label(),
                        blk.text().count(),
                        blk.raw().len(),
                    ));
                    asm.block(blk, &mut |m| {
                        let _ = black_box((m.registration(), m.flight(), m.msg_no(), m.position()));
                    });
                }
            } else if let Some(s) = hunt.push_bit(bit) {
                framer.start(s);
            }
        }
        asm.flush(&mut |m| {
            let _ = black_box(m.position());
        });
    });
}

#[test]
fn acars_receiver_audio() {
    let b = acars_blocks();
    let seeds = vec![acars_audio(&b), acars_audio(&b[..1])];
    fuzzkit::audio_from("acars_rx", 1_000_000, seeds, 12_000 * 2, |x, rng| {
        let mut rx = Box::new(acars::rx::Receiver::new());
        let mut out = |m: &acars::message::Message| {
            let _ = black_box((m.registration(), m.flight(), m.position()));
        };
        fuzzkit::feed(x, rng, |c| rx.push(c, &mut out));
        rx.flush(&mut out);
    });
}

// ---- POCSAG (made-up pager addresses) ----

fn pocsag_pages() -> Vec<(u32, u8, pocsag_tx::Text<'static>)> {
    vec![
        (1_234_567, 3, pocsag_tx::Text::Alpha("TEST PAGE FROM W1BAW")),
        (7, 0, pocsag_tx::Text::Numeric("555-0100 (U)*")),
        (2_097_151, 1, pocsag_tx::Text::Tone),
    ]
}

fn pocsag_read(d: &mut pocsag::proto::Decoder) {
    while let Some(m) = d.read() {
        let _ = black_box(m.text());
    }
}

#[test]
fn pocsag_decoder_bits() {
    let cws = pocsag_tx::batches(&pocsag_pages());
    let seeds = vec![pocsag_tx::bits(&cws, 576), pocsag_tx::bits(&cws[..17], 32)];
    fuzzkit::bits("pocsag_bits", 50_000, &seeds, 6000, |bits| {
        let mut d = pocsag::proto::Decoder::new();
        for &b in bits {
            d.push(b);
            pocsag_read(&mut d);
        }
        d.flush();
        pocsag_read(&mut d);
    });
}

#[test]
fn pocsag_decoder_valid_codewords() {
    // codewords that all pass the BCH check, in random order and content:
    // the text and address paths with nothing for error correction to stop
    fuzzkit::run(
        fuzzkit::Config::new("pocsag_cw", 50_000),
        |rng: &mut fuzzkit::Rng| {
            let n = rng.range(1, 400);
            (0..n)
                .map(|_| match rng.below(8) {
                    0 => pocsag::proto::SYNC,
                    1 => pocsag::proto::IDLE,
                    2 => !pocsag::proto::SYNC,
                    3 | 4 => pocsag::bch::encode(rng.u32() & 0x1F_FFFF & !(1 << 20)),
                    _ => pocsag::bch::encode((1 << 20) | (rng.u32() & 0xF_FFFF)),
                })
                .collect::<Vec<u32>>()
        },
        |cws: &Vec<u32>, _| {
            let mut d = pocsag::proto::Decoder::new();
            for b in pocsag_tx::bits(cws, 64) {
                d.push(b);
                pocsag_read(&mut d);
            }
            d.flush();
            pocsag_read(&mut d);
        },
        |cws: &Vec<u32>| format!("{cws:08x?}"),
    );
}

#[test]
fn pocsag_receiver_audio() {
    let cws = pocsag_tx::batches(&pocsag_pages());
    let seeds = vec![
        pocsag_tx::Fsk::new(24_000, 1200.0).signal(&pocsag_tx::bits(&cws, 576)),
        pocsag_tx::Fsk::new(24_000, 512.0).signal(&pocsag_tx::bits(&cws, 576)),
    ];
    fuzzkit::audio_from("pocsag_rx", 1_000_000, seeds, 24_000 * 2, |x, rng| {
        let baud = [512, 1200, 2400][x.len() % 3];
        let mut rx = pocsag::Receiver::new(24_000, baud).unwrap();
        fuzzkit::feed(x, rng, |c| {
            rx.push(c);
            while let Some(m) = rx.read() {
                let _ = black_box(m.text());
            }
        });
    });
}

// ---- NAVTEX ----

fn navtex_bits() -> Vec<bool> {
    let pairs = navtex_tx::transmission(
        &[
            ("FA01", "TEST MESSAGE ONE\r\nLINE 2"),
            ("XB00", "SECOND 123"),
        ],
        10,
    );
    navtex_tx::bits(&navtex_tx::slots(&pairs))
}

#[test]
fn navtex_header_and_parser() {
    let mut seeds: Vec<Vec<u8>> = vec![
        navtex_tx::framed("FA01", "TEST MESSAGE\r\nLINE 2"),
        navtex_tx::framed("XB00", "*** ** 123"),
        b"ZCZC ZZ99\r\nNNNNZCZC AA01\r\n".to_vec(),
    ];
    seeds.push(seeds.concat());
    let r: Vec<&[u8]> = seeds.iter().map(|v| v.as_slice()).collect();
    fuzzkit::bytes("navtex_parser", 100_000, &r, 6000, |b| {
        let _ = black_box(navtex::message::Header::parse(&fuzzkit::arr::<4>(b)));
        let mut p = Box::new(navtex::message::Parser::<512>::new());
        let mut seen = navtex::message::Seen::<8>::new();
        for &c in b {
            if let Some(e) = p.push(c) {
                let _ = black_box(&e);
                if let Some(h) = p.header() {
                    seen.note(&h, p.errors(), p.text().len());
                    let _ = black_box(navtex::message::subject_name(h.id()[1]));
                }
            }
        }
        let _ = black_box(p.cut());
        assert!(p.text().len() <= 512);
    });
}

#[test]
fn navtex_fec_bits() {
    let seed: Vec<u8> = navtex_bits().iter().map(|&b| u8::from(b)).collect();
    fuzzkit::bits("navtex_fec", 50_000, &[seed], 20_000, |bits| {
        let mut f = navtex::fec::Fec::new();
        let mut p = Box::new(navtex::message::Parser::<256>::new());
        for (i, &b) in bits.iter().enumerate() {
            let soft = if i % 7 == 0 { 0.1 } else { 1.0 };
            if let Some(navtex::fec::Out::Code(c)) = f.bit(navtex::demod::Bit { b: b == 1, soft }) {
                let _ = black_box(navtex::ccir476::lookup(c));
                let _ = black_box(p.push(c.wrapping_add(0x20)));
            }
        }
        let _ = black_box(f.stats());
    });
}

#[test]
fn navtex_receiver_audio() {
    let fsk = navtex_tx::Fsk::default();
    let seeds = vec![navtex_tx::to_i16(&fsk.audio(&navtex_bits(), 0.2))];
    fuzzkit::audio_from("navtex_rx", 1_000_000, seeds, 8000 * 8, |x, rng| {
        let mut rx = Box::new(navtex::rx::Receiver::new(8000, 1000).unwrap());
        fuzzkit::feed(x, rng, |c| {
            rx.push(c, &mut |e| {
                if let navtex::rx::Rx::Message(m) = e {
                    let _ = black_box(m.text.len());
                }
            })
        });
    });
}
