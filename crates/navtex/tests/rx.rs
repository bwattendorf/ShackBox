//! The receiver on synthetic audio from the test-only encoder.
mod common;

use common::*;
use navtex::ccir476::{lookup, valid, Sym, ALPHA, TABLE};
use navtex::demod::{Bit, Demod};
use navtex::fec::{Fec, Out};
use navtex::message::Header;
use navtex::rx::{Receiver, Rx};

#[derive(Debug, Clone)]
struct Got {
    header: Header,
    text: String,
    errors: usize,
    complete: bool,
    repeat: bool,
}

#[derive(Default)]
struct Run {
    chars: String,
    msgs: Vec<Got>,
    begins: usize,
}

fn decode(rx: &mut Receiver, audio: &[i16]) -> Run {
    let mut r = Run::default();
    for blk in audio.chunks(160) {
        rx.push(blk, &mut |e| match e {
            Rx::Char(c) => r.chars.push(c as char),
            Rx::Begin(_) => r.begins += 1,
            Rx::Message(m) => r.msgs.push(Got {
                header: m.header,
                text: String::from_utf8_lossy(m.text).into_owned(),
                errors: m.errors,
                complete: m.complete,
                repeat: m.repeat,
            }),
        });
    }
    r
}

fn plain(body: &str) -> String {
    body.replace("\r\n", "\n")
}

fn hdr(id: &str) -> Header {
    Header::parse(id.as_bytes().try_into().unwrap()).unwrap()
}

/// Encode, modulate (with `f`'s settings), optionally corrupt slots and add
/// noise, decode.
fn round_trip(
    msgs: &[(&str, &str)],
    f: &Fsk,
    snr: Option<f64>,
    corrupt: &dyn Fn(usize, bool, i64) -> u8,
) -> (Run, Receiver) {
    let pairs = transmission(msgs, 20);
    let mut sl = slots(&pairs);
    for (k, s) in sl.iter_mut().enumerate() {
        s.0 ^= corrupt(k, s.1, s.2);
    }
    let mut a = f.audio(&bits(&sl), 0.5);
    if let Some(snr) = snr {
        add_noise(&mut a, f.amp, snr, f.rate, 99);
    }
    let mut rx = Receiver::new(f.rate, f.center as u32).unwrap();
    let r = decode(&mut rx, &to_i16(&a));
    (r, rx)
}

const BODY: &str = "WZ 1234\r\nNORTH ATLANTIC. GALE WARNING.\r\nSOUTHWEST 8, VEERING WEST 9 (SEVERE GALE)\r\nNEAR 41-12N 070-31W. CANCEL WZ 1220/26.";

fn one_message(f: &Fsk) {
    let (r, rx) = round_trip(&[("OA01", BODY)], f, None, &|_, _, _| 0);
    assert_eq!(r.msgs.len(), 1, "{}", r.chars);
    let m = &r.msgs[0];
    assert_eq!(m.header, hdr("OA01"));
    assert_eq!(m.text, plain(BODY));
    assert!(m.complete && !m.repeat);
    assert_eq!(m.errors, 0);
    let s = rx.stats();
    assert_eq!(s.none, 0);
    assert_eq!(s.one, 0, "clean audio: every DX and RX copy good");
    assert!(!rx.phased(), "the end of emission returns to stand-by");
}

#[test]
fn clean_round_trip_at_8_12_and_16_khz() {
    for rate in [8000, 12_000, 16_000] {
        one_message(&Fsk {
            rate,
            ..Fsk::default()
        });
    }
}

#[test]
fn mark_and_space_reversed_are_found_and_decoded() {
    let f = Fsk {
        reverse: true,
        ..Fsk::default()
    };
    let (r, rx) = round_trip(&[("OA01", BODY)], &f, None, &|_, _, _| 0);
    assert_eq!(r.msgs.len(), 1);
    assert_eq!(r.msgs[0].text, plain(BODY));
    assert!(rx.reversed());
    let (_, rx) = round_trip(&[("OA01", BODY)], &Fsk::default(), None, &|_, _, _| 0);
    assert!(!rx.reversed());
}

#[test]
fn frequency_offsets_are_followed_by_the_afc() {
    for off in [-40.0, -20.0, 25.0, 40.0] {
        let f = Fsk {
            offset: off,
            ..Fsk::default()
        };
        let (r, rx) = round_trip(&[("OA01", BODY)], &f, None, &|_, _, _| 0);
        assert_eq!(r.msgs.len(), 1, "offset {off}");
        assert_eq!(r.msgs[0].text, plain(BODY), "offset {off}");
        assert!(
            (rx.afc_hz() as f64 - off).abs() < 6.0,
            "offset {off}: afc {}",
            rx.afc_hz()
        );
    }
}

#[test]
fn a_sender_clock_off_by_0_2_percent_still_decodes() {
    for clock in [0.998, 1.002] {
        one_message(&Fsk {
            clock,
            ..Fsk::default()
        });
    }
}

/// Two elements of a code swapped (B for Y and Y for B somewhere): still
/// four B, so still "valid" — the case the confidence choice is for — or
/// one element flipped: mutilated.
const ONE_FLIP: u8 = 0b0000001;

#[test]
fn every_dx_copy_mutilated_is_repaired_from_rx() {
    let n = transmission(&[("OA01", BODY)], 20).len() as i64;
    let (r, rx) = round_trip(&[("OA01", BODY)], &Fsk::default(), None, &|_, dx, i| {
        if dx && (20..n).contains(&i) {
            ONE_FLIP
        } else {
            0
        }
    });
    assert_eq!(r.msgs.len(), 1, "{}", r.chars);
    assert_eq!(r.msgs[0].text, plain(BODY));
    assert_eq!(rx.stats().none, 0);
    assert!(rx.stats().one as usize >= BODY.len());
}

#[test]
fn every_rx_copy_mutilated_is_repaired_from_dx() {
    let n = transmission(&[("OA01", BODY)], 20).len() as i64;
    let (r, rx) = round_trip(&[("OA01", BODY)], &Fsk::default(), None, &|_, dx, i| {
        if !dx && (20..n).contains(&i) {
            ONE_FLIP
        } else {
            0
        }
    });
    assert_eq!(r.msgs.len(), 1, "{}", r.chars);
    assert_eq!(r.msgs[0].text, plain(BODY));
    assert_eq!(rx.stats().none, 0);
}

#[test]
fn dx_and_rx_mutilated_in_turn_still_repair() {
    let (r, _) = round_trip(&[("OA01", BODY)], &Fsk::default(), None, &|_, dx, i| {
        if i >= 20 && (i % 2 == 0) == dx {
            ONE_FLIP << (i % 7)
        } else {
            0
        }
    });
    assert_eq!(r.msgs[0].text, plain(BODY));
}

#[test]
fn both_copies_lost_print_an_error_mark_in_place() {
    // Positions 0..20 phasing, 20 LTRS, then "ZCZC OA01\r\n" (with its FIGS),
    // then a LTRS before the letters-only body. Lose both copies of body
    // characters 3 and 10.
    const B: &str = "GALE WARNING NORTH SEA";
    let start = 21 + codes(b"ZCZC OA01\r\n", &mut false).len() as i64 + 1;
    let lose = [start + 3, start + 10];
    let (r, rx) = round_trip(&[("OA01", B)], &Fsk::default(), None, &|_, _, i| {
        if lose.contains(&i) {
            ONE_FLIP
        } else {
            0
        }
    });
    let m = &r.msgs[0];
    let mut want: Vec<u8> = B.as_bytes().to_vec();
    want[3] = b'*';
    want[10] = b'*';
    assert_eq!(m.text.as_bytes(), &want[..]);
    assert_eq!(m.errors, 2);
    assert_eq!(rx.stats().none, 2);
}

#[test]
fn burst_of_280_ms_is_bridged_by_time_diversity() {
    // A fade wiping out 4 consecutive slots (280 ms) anywhere in the
    // message: each character still has one copy outside it.
    for start in [60usize, 61, 100, 151] {
        let (r, _) = round_trip(&[("OA01", BODY)], &Fsk::default(), None, &|k, _, _| {
            if (start..start + 4).contains(&k) {
                0x7F
            } else {
                0
            }
        });
        assert_eq!(r.msgs[0].text, plain(BODY), "burst at slot {start}");
    }
}

#[test]
fn phasing_syncs_from_any_starting_point() {
    let pairs = transmission(&[("OA01", BODY)], 20);
    let a = to_i16(&Fsk::default().audio(&bits(&slots(&pairs)), 0.0));
    for skip in [0usize, 13, 80 * 7 + 40, 80 * 21 + 3, 80 * 30] {
        let mut rx = Receiver::new(8000, 1000).unwrap();
        let mut fec_synced_by_phasing = false;
        let r = decode(&mut rx, &a[skip..]);
        fec_synced_by_phasing |= rx.stats().syncs == 1;
        assert!(fec_synced_by_phasing, "skip {skip}");
        assert_eq!(r.msgs.len(), 1, "skip {skip}");
        assert_eq!(r.msgs[0].text, plain(BODY), "skip {skip}");
    }
}

#[test]
fn phasing_is_found_at_the_right_bit_and_slot() {
    // Bits straight into the FEC layer: synced as soon as alpha-rep-alpha
    // or rep-alpha-rep has passed, and in the right phase.
    let pairs = transmission(&[("OA01", "HELLO")], 6);
    let b = bits(&slots(&pairs));
    for inv in [false, true] {
        let mut fec = Fec::new();
        let mut first = None;
        let mut text = Vec::new();
        for (i, &x) in b.iter().enumerate() {
            match fec.bit(Bit {
                b: x != inv,
                soft: 1.0,
            }) {
                Some(Out::Synced { reversed, late }) => {
                    assert_eq!(reversed, inv);
                    assert!(!late);
                    first.get_or_insert(i);
                }
                Some(Out::Code(c)) => text.push(c),
                _ => {}
            }
        }
        assert_eq!(first, Some(20), "three groups of seven, inv {inv}");
        let mut figs = false;
        let want = codes(&framed("OA01", "HELLO"), &mut figs);
        assert_eq!(&text[1..], &want[..], "LTRS first, then the message");
    }
}

#[test]
fn late_entry_picks_up_a_message_already_running() {
    let body = sample_text(&mut Rng::new(5), 600);
    let pairs = transmission(&[("OE07", &body)], 20);
    let a = to_i16(&Fsk::default().audio(&bits(&slots(&pairs)), 0.0));
    // Start 10 s in: well past the phasing and the header.
    let mut rx = Receiver::new(8000, 1000).unwrap();
    let r = decode(&mut rx, &a[80_000..]);
    assert!(r.msgs.is_empty(), "no header: no message");
    let tail = &plain(&body)[plain(&body).len() - 200..];
    assert!(r.chars.contains(tail), "{}", r.chars);
}

#[test]
fn noise_alone_never_syncs_or_prints() {
    let mut a = vec![0.0; 8000 * 120];
    add_noise(&mut a, 8000.0, 0.0, 8000, 7);
    let mut rx = Receiver::new(8000, 1000).unwrap();
    let r = decode(&mut rx, &to_i16(&a));
    assert_eq!(rx.stats().syncs, 0);
    assert!(r.chars.is_empty(), "{}", r.chars);
}

#[test]
fn two_messages_and_a_repeat_in_one_emission() {
    let msgs = [
        ("OA01", "FIRST"),
        ("OE02", "SECOND\r\nLINE"),
        ("OA01", "FIRST"),
        ("OZ00", "QRU"),
        ("OZ00", "QRU"),
    ];
    let (r, rx) = round_trip(&msgs, &Fsk::default(), None, &|_, _, _| 0);
    let got: Vec<_> = r
        .msgs
        .iter()
        .map(|m| (m.header, m.text.as_str(), m.complete, m.repeat))
        .collect();
    assert_eq!(
        got,
        vec![
            (hdr("OA01"), "FIRST", true, false),
            (hdr("OE02"), "SECOND\nLINE", true, false),
            (hdr("OA01"), "FIRST", true, true),
            (hdr("OZ00"), "QRU", true, false),
            (hdr("OZ00"), "QRU", true, false),
        ]
    );
    assert_eq!(rx.stats().syncs, 1, "phasing between messages keeps step");
}

#[test]
fn a_header_with_an_error_starts_no_message() {
    // Lose both copies of the B1 character (position 20 LTRS, 21..24 ZCZC,
    // 25 space, 26 B1).
    let (r, rx) = round_trip(&[("OA01", "X")], &Fsk::default(), None, &|_, _, i| {
        if i == 26 {
            ONE_FLIP
        } else {
            0
        }
    });
    assert!(r.msgs.is_empty());
    assert_eq!(rx.bad_headers(), 1);
}

#[test]
fn a_message_cut_by_the_signal_going_is_ended_after_a_while() {
    let pairs = transmission(&[("OA01", BODY)], 20);
    // Stop the signal halfway (no end of emission) and send silence.
    let half = pairs.len() / 2;
    let sl: Vec<_> = slots(&pairs).into_iter().take(2 * half).collect();
    let f = Fsk::default();
    let mut a = f.audio(&bits(&sl), 0.0);
    a.extend(vec![0.0; 8000 * 40]);
    add_noise(&mut a, f.amp, 30.0, 8000, 3);
    let mut rx = Receiver::new(8000, 1000).unwrap();
    let r = decode(&mut rx, &to_i16(&a));
    assert_eq!(r.msgs.len(), 1);
    assert!(!r.msgs[0].complete);
    assert!(
        r.msgs[0].text.starts_with(&plain(BODY)[..40]),
        "{}",
        r.msgs[0].text
    );
}

#[test]
fn retune_moves_the_filters() {
    let f = Fsk {
        center: 1700.0,
        ..Fsk::default()
    };
    let pairs = transmission(&[("OA01", BODY)], 20);
    let a = to_i16(&f.audio(&bits(&slots(&pairs)), 0.5));
    let mut rx = Receiver::new(8000, 1000).unwrap();
    assert!(decode(&mut rx, &a).msgs.is_empty());
    assert!(rx.retune(1700, &mut |_| {}));
    assert!(!rx.retune(3900, &mut |_| {}));
    assert_eq!(decode(&mut rx, &a).msgs.len(), 1);
    assert!(Receiver::new(11_025, 1000).is_none());
    assert!(Demod::new(8000, 300).is_none());
}

#[test]
fn every_table_character_survives_the_air() {
    let text: String = TABLE
        .iter()
        .flat_map(|t| [t.letter, t.figure])
        .filter(|c| c.is_ascii_graphic() && *c != b'*')
        .map(|c| c as char)
        .collect();
    let (r, _) = round_trip(&[("SA02", &text)], &Fsk::default(), None, &|_, _, _| 0);
    assert_eq!(r.msgs[0].text, text);
    assert!(valid(ALPHA) && matches!(lookup(ALPHA), Some(Sym::Alpha)));
}

/// Character error rate against SNR in 500 Hz, white Gaussian noise: the
/// numbers in the crate's README. Run with `--nocapture` to see the table.
#[test]
fn character_error_rate_against_snr() {
    let mut r = Rng::new(11);
    let bodies: Vec<String> = (0..4).map(|_| sample_text(&mut r, 400)).collect();
    println!("SNR(500Hz)  msg CER  text CER  repaired  both-lost  msgs");
    let mut table = Vec::new();
    for snr in [10.0, 6.0, 4.0, 3.0, 2.0, 1.0, 0.0, -2.0] {
        let (mut sent, mut wrong, mut one, mut none, mut msgs) =
            (0usize, 0usize, 0u32, 0u32, 0usize);
        let (mut lsent, mut lwrong) = (0usize, 0usize);
        for (k, b) in bodies.iter().enumerate() {
            let f = Fsk::default();
            let pairs = transmission(&[("OE01", b)], 20);
            let mut a = f.audio(&bits(&slots(&pairs)), 0.5);
            add_noise(&mut a, f.amp, snr, 8000, 1000 + k as u64);
            let mut rx = Receiver::new(8000, 1000).unwrap();
            let run = decode(&mut rx, &to_i16(&a));
            let want = plain(b);
            sent += want.len();
            let got = run.msgs.first().map(|m| m.text.clone()).unwrap_or_default();
            msgs += run.msgs.len();
            wrong += distance(want.as_bytes(), got.as_bytes());
            // The live text, header and all, whether or not the header
            // came through (what the text window shows).
            let full = format!("ZCZC OE01\n{want}\nNNNN\n\n");
            let live = run.chars.trim_end_matches('\n');
            lsent += full.len();
            lwrong += distance(full.trim_end().as_bytes(), live.as_bytes());
            one += rx.stats().one;
            none += rx.stats().none;
        }
        let cer = wrong as f64 / sent as f64;
        let lcer = lwrong as f64 / lsent as f64;
        println!(
            "{snr:>6.1} dB  {:>6.2}%  {:>7.2}%  {one:>8}  {none:>9}  {msgs}/4",
            100.0 * cer,
            100.0 * lcer
        );
        table.push((snr, cer));
    }
    // Clean at 3 dB and above; the CER does not fall as the noise rises.
    for &(snr, cer) in &table {
        if snr >= 3.0 {
            assert!(cer < 0.002, "{snr} dB: {cer}");
        }
    }
    for w in table.windows(2) {
        assert!(w[1].1 + 0.01 >= w[0].1, "{:?}", table);
    }
}

/// A real recording, if one is given (never stored in the repository):
/// `NAVTEX_WAV=/path/to.wav NAVTEX_CENTER=1000 cargo test -p navtex --release -- --ignored --nocapture`.
#[test]
#[ignore]
fn real_recording() {
    let Ok(path) = std::env::var("NAVTEX_WAV") else {
        println!("NAVTEX_WAV not set: nothing to decode");
        return;
    };
    let center: u32 = std::env::var("NAVTEX_CENTER")
        .ok()
        .and_then(|s| s.parse().ok())
        .unwrap_or(1000);
    let b = std::fs::read(path).unwrap();
    let rate = u32::from_le_bytes(b[24..28].try_into().unwrap());
    let ch = u16::from_le_bytes(b[22..24].try_into().unwrap()) as usize;
    let data = b.windows(4).position(|w| w == b"data").unwrap() + 8;
    let x: Vec<f64> = b[data..]
        .chunks_exact(2 * ch)
        .map(|s| i16::from_le_bytes([s[0], s[1]]) as f64)
        .collect();
    let out: Vec<f64> = (0..(x.len() as u64 * 8000 / rate as u64) as usize)
        .map(|i| {
            let p = i as f64 * rate as f64 / 8000.0;
            let j = p as usize;
            let f = p - j as f64;
            x[j.min(x.len() - 1)] * (1.0 - f) + x[(j + 1).min(x.len() - 1)] * f
        })
        .collect();
    let mut rx = Receiver::new(8000, center).unwrap();
    let r = decode(&mut rx, &to_i16(&out));
    println!("{}\n{:?} messages {}", r.chars, rx.stats(), r.msgs.len());
}
