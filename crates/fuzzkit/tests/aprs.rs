//! APRS: AX.25 frame decode, APRS parse, TNC2 text, the station table and
//! its JSON, the radar, the digipeater, HDLC bits and the whole chain from
//! discriminator samples.
#![allow(clippy::unwrap_used)]

use aprs::ax25::{encode_ui, Addr, Frame};
use std::hint::black_box;

fn ui(src: &str, dst: &str, digis: &[&str], info: &str) -> Vec<u8> {
    let d: Vec<Addr> = digis.iter().map(|p| Addr::parse(p).unwrap()).collect();
    let mut out = vec![0u8; 512];
    let n = encode_ui(
        &Addr::parse(dst).unwrap(),
        &Addr::parse(src).unwrap(),
        &d,
        info.as_bytes(),
        &mut out,
    )
    .unwrap();
    out.truncate(n);
    out
}

/// Made-up stations and positions (W1BAW is Bruce's own call).
fn seeds() -> Vec<Vec<u8>> {
    vec![
        ui(
            "W1BAW-9",
            "APRS",
            &["WIDE1-1", "WIDE2-2"],
            "!4203.00N/07100.00W>Test comment",
        ),
        ui("W1BAW", "APRS", &[], "=4203.00N/07100.00W-PHG2360/home"),
        ui(
            "K1ABC-7",
            "APRS",
            &["WIDE2-1"],
            "@092345z4203.00N/07100.00W_090/005g010t045",
        ),
        ui("K1ABC", "APRS", &[], "/092345h4203.00N/07100.00W>"),
        ui("K1ABC", "APRS", &[], "!/5L!!<*e7>7P["),
        ui("K1ABC-9", "S32U6T", &["WIDE1-1"], "`(_fn\"Oj/]Mic-E text"),
        ui("K1ABC-9", "T2TP5U", &[], "'c-Rl!x>/"),
        ui(
            "K1ABC",
            "APRS",
            &[],
            ";LEADER   *092345z4203.00N/07100.00W>object",
        ),
        ui("K1ABC", "APRS", &[], ")AIDV#2!4203.00N/07100.00WA"),
        ui("K1ABC", "APRS", &[], ":W1BAW    :Hello there{12"),
        ui("K1ABC", "APRS", &[], ":W1BAW    :ack12"),
        ui("K1ABC", "APRS", &[], ">Status text"),
        ui("K1ABC", "APRS", &[], "T#005,199,000,255,073,123,01101001"),
        ui(
            "K1ABC",
            "APRS",
            &["WIDE1*", "W1XYZ-1*"],
            "!4203.00N/07100.00W>/A=001234",
        ),
    ]
}

fn seed_refs(v: &[Vec<u8>]) -> Vec<&[u8]> {
    v.iter().map(|x| x.as_slice()).collect()
}

#[test]
fn frame_decode_parse_and_text() {
    let s = seeds();
    let st = fuzzkit::bytes("aprs_frame", 200_000, &seed_refs(&s), 600, |b| {
        if let Some(f) = Frame::decode(b) {
            assert!(f.n_digis <= f.digis.len());
            let _ = black_box(f.is_ui());
            let _ = black_box(f.cmd_resp());
            let mut text = String::new();
            let _ = f.write_tnc2(&mut text);
            if let Some(p) = aprs::parse::parse(&f) {
                let _ = black_box(format!("{p:?}"));
            }
        }
    });
    eprintln!("aprs_frame: {st:?}");
}

/// The info field alone mutated and put back in a good frame, so every
/// case reaches the APRS parser.
#[test]
fn info_field_parse() {
    let infos: Vec<&[u8]> = vec![
        b"!4203.00N/07100.00W>Test comment",
        b"=4203.00N/07100.00W-PHG2360/home",
        b"@092345z4203.00N/07100.00W_090/005g010t045r001p002h50b10132",
        b"/092345h4203.00N/07100.00W>",
        b"!/5L!!<*e7>7P[",
        b"=/5L!!<*e7>{?!",
        b"`(_fn\"Oj/]Mic-E text",
        b"'c-Rl!x>/`\"4T}_%",
        b";LEADER   *092345z4203.00N/07100.00W>object",
        b")AIDV#2!4203.00N/07100.00WA",
        b":W1BAW    :Hello there{12",
        b":W1BAW-9  :ack12",
        b">Status text",
        b"!4203.  N/07100.  W>ambiguous",
        b"!4203.00N/07100.00W>/A=001234 DAO !W12!",
    ];
    let dsts = ["APRS", "S32U6T", "T2TP5U", "SUSURV", "APZ001"];
    fuzzkit::run(
        fuzzkit::Config::new("aprs_info", 300_000),
        {
            let infos: Vec<Vec<u8>> = infos.iter().map(|v| v.to_vec()).collect();
            move |rng: &mut fuzzkit::Rng| (rng.below(5), fuzzkit::gen_bytes(rng, &infos, 300))
        },
        move |(d, info): &(usize, Vec<u8>), _| {
            let dst = Addr::parse(dsts[*d]).unwrap();
            let src = Addr::parse("K1ABC-9").unwrap();
            let mut out = [0u8; 400];
            let Some(n) = encode_ui(&dst, &src, &[], info, &mut out) else {
                return;
            };
            let f = Frame::decode(&out[..n]).expect("own frame decodes");
            if let Some(p) = aprs::parse::parse(&f) {
                let _ = black_box(format!("{p:?}"));
            }
            let mut t = Box::new(aprs::stations::Table::new());
            t.heard(&f, 100);
        },
        |(d, info): &(usize, Vec<u8>)| format!("dst {d}, info {}", fuzzkit::show_bytes(info)),
    );
}

#[test]
fn addr_parse() {
    fuzzkit::text(
        "aprs_addr",
        200_000,
        &["W1BAW-9", "WIDE2-2", "WIDE1*", "APRS", "K1ABC-15"],
        40,
        |s| {
            if let Some(a) = Addr::parse(s) {
                let _ = black_box(a.call_str());
                // a parsed address encodes into a frame and decodes back
                let mut out = [0u8; 64];
                if let Some(n) = encode_ui(&a, &a, &[], b"x", &mut out) {
                    let f = Frame::decode(&out[..n]).expect("own frame decodes");
                    assert_eq!(f.src.call_str(), a.call_str());
                }
            }
        },
    );
}

#[test]
fn station_table_json_and_radar() {
    let s = seeds();
    let st = fuzzkit::run(
        fuzzkit::Config::new("aprs_table", 2_000),
        {
            let s = s.clone();
            move |rng: &mut fuzzkit::Rng| {
                (0..rng.range(1, 60))
                    .map(|_| fuzzkit::gen_bytes(rng, &s, 400))
                    .collect::<Vec<_>>()
            }
        },
        |frames: &Vec<Vec<u8>>, rng| {
            let mut table = Box::new(aprs::stations::Table::new());
            let mut now = rng.u32() % 100_000;
            for b in frames {
                if let Some(f) = Frame::decode(b) {
                    table.heard(&f, now);
                    if let Some(aprs::parse::Packet::Position { pos, .. }) = aprs::parse::parse(&f)
                    {
                        let _ = black_box(aprs::stations::distance_bearing(
                            42.0, -71.0, pos.lat, pos.lon,
                        ));
                    }
                }
                now = now.wrapping_add(rng.below(4000) as u32);
            }
            let mut out = vec![0u8; rng.range(0, 3000)];
            let n =
                aprs::json::stations_json(&table, now, Some((42_000_000, -71_000_000)), &mut out);
            assert!(n <= out.len());
            if let Some(r) = aprs::radar::Radar::new(
                42_000_000,
                -71_000_000,
                rng.range(1, 100_000) as u32,
                480,
                272,
                600,
                3600,
            ) {
                let mut items = vec![
                    aprs::radar::Item {
                        station: 0,
                        x: 0,
                        y: 0,
                        dist_m: 0,
                        bearing_deg: 0,
                        age_s: 0,
                        fade: 0,
                        symbol_table: 0,
                        symbol_code: 0,
                        course_deg: 0,
                        speed_dkn: 0,
                        moving: false,
                        draw: false
                    };
                    32
                ];
                let k = r.place(&table, now, 8, &mut items);
                assert!(k <= items.len());
                for s in table.iter() {
                    let _ = black_box(r.locate((s.pos.lat * 1e6) as i32, (s.pos.lon * 1e6) as i32));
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
    eprintln!("aprs_table: {st:?}");
}

#[test]
fn digipeater() {
    let s = seeds();
    fuzzkit::bytes("aprs_digi", 100_000, &seed_refs(&s), 600, |b| {
        let mut d = aprs::digi::Digipeater::new(Addr::parse("W1BAW-1").unwrap());
        d.enabled = true;
        d.max_n = 7;
        let mut out = [0u8; 400];
        for (i, mode) in [aprs::digi::Mode::FillIn, aprs::digi::Mode::Wide]
            .into_iter()
            .enumerate()
        {
            d.mode = mode;
            if let Some(n) = d.process(b, 100 + i as u32 * 40, &mut out) {
                assert!(n <= out.len());
                // what we would send must itself decode
                assert!(
                    Frame::decode(&out[..n]).is_some(),
                    "digipeated frame does not decode"
                );
            }
        }
    });
}

#[test]
fn hdlc_bits() {
    // random and seeded bit streams; a random stream should almost never
    // give a frame that passes the FCS
    static FRAMES: std::sync::atomic::AtomicU64 = std::sync::atomic::AtomicU64::new(0);
    static BITS: std::sync::atomic::AtomicU64 = std::sync::atomic::AtomicU64::new(0);
    fuzzkit::run(
        fuzzkit::Config::new("aprs_hdlc", 20_000),
        |rng: &mut fuzzkit::Rng| {
            let n = rng.below(20_000);
            (0..n)
                .map(|i| match rng.below(4) {
                    // flags now and then
                    0 => (0x7Eu8 >> (i % 8)) & 1,
                    _ => rng.u8() & 1,
                })
                .collect::<Vec<u8>>()
        },
        |bits: &Vec<u8>, _| {
            let mut rx = aprs::hdlc::Receiver::new();
            for &b in bits {
                if let Some(n) = rx.push(b) {
                    assert!(n <= rx.frame().len());
                    FRAMES.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                    let _ = black_box(Frame::decode(&rx.frame()[..n]));
                }
            }
            BITS.fetch_add(bits.len() as u64, std::sync::atomic::Ordering::Relaxed);
        },
        |bits: &Vec<u8>| format!("{} bits", bits.len()),
    );
    let f = FRAMES.load(std::sync::atomic::Ordering::Relaxed);
    let b = BITS.load(std::sync::atomic::Ordering::Relaxed);
    eprintln!("aprs_hdlc: {f} frames passed the FCS in {b} random bits");
    // a 16-bit FCS: about one in 65536 candidate frames; far fewer than one
    // a thousand bits would mean the check is not checking
    assert!(f * 1000 < b.max(1), "{f} frames from {b} random bits");
}

#[test]
fn whole_chain_from_samples() {
    fuzzkit::audio("aprs_chain", 1_000_000, 24_000 * 3, |x, rng| {
        let mut a = Box::new(aprs::Aprs::new());
        a.init();
        let mut at = 0;
        for n in rng.chunks(x.len()) {
            a.rx_samples(&x[at..at + n], &mut |f| {
                let _ = black_box(Frame::decode(f));
            });
            at += n;
        }
    });
}
