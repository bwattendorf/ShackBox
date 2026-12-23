#![allow(clippy::unwrap_used, clippy::expect_used, clippy::indexing_slicing)]

mod common;
use common::*;
use dpmr::coding::*;
use dpmr::*;

// ---- constants and coding ----

#[test]
fn syncs_and_channel_codes_use_only_outer_symbols_and_are_distinct() {
    let outer = |v: u64, bits: u32| {
        let mut s = [0i8; 24];
        pattern_symbols(v, bits, &mut s);
        s[..(bits / 2) as usize].iter().all(|&x| x == 3 || x == -3)
    };
    assert!(outer(FS1, 48) && outer(FS4, 48));
    assert!(outer(u64::from(FS2), 24) && outer(u64::from(FS3), 24));
    let mut all: Vec<u32> = CHANNEL_CODES.to_vec();
    for &c in &CHANNEL_CODES {
        assert!(outer(u64::from(c), 24), "{c:06X}");
    }
    all.sort();
    all.dedup();
    assert_eq!(all.len(), 64);
    // Minimum distance between codes, and to FS2 / FS3 (which share the
    // slot in a payload frame).
    let mut dmin = 24;
    for (i, &a) in CHANNEL_CODES.iter().enumerate() {
        for &b in &CHANNEL_CODES[i + 1..] {
            dmin = dmin.min((a ^ b).count_ones());
        }
    }
    let near_fs2 = CHANNEL_CODES
        .iter()
        .map(|&a| (a ^ FS2).count_ones())
        .min()
        .unwrap();
    let near_fs3 = CHANNEL_CODES
        .iter()
        .map(|&a| (a ^ FS3).count_ones())
        .min()
        .unwrap();
    println!(
        "channel codes: minimum distance {dmin} bits; nearest to FS2 {near_fs2}, to FS3 {near_fs3}"
    );
    assert!(near_fs2 >= 1 && near_fs3 >= 1);
    assert!(dmin >= 2);
    // FS4 is the symbol-wise complement of FS1 (TS 102 658 6.1.4 note).
    let (mut a, mut b) = ([0i8; 24], [0i8; 24]);
    pattern_symbols(FS1, 48, &mut a);
    pattern_symbols(FS4, 48, &mut b);
    assert!(a.iter().zip(b.iter()).all(|(x, y)| *x == -*y));
}

#[test]
fn symbol_mapping() {
    assert_eq!(
        [
            dibit_to_symbol(0b01),
            dibit_to_symbol(0b00),
            dibit_to_symbol(0b10),
            dibit_to_symbol(0b11)
        ],
        [3, 1, -1, -3]
    );
    for d in 0..4 {
        assert_eq!(symbol_to_dibit(dibit_to_symbol(d)), d);
    }
    // The preamble 0x5F is +3 +3 -3 -3.
    let mut s = [0i8; 4];
    pattern_symbols(u64::from(PREAMBLE), 8, &mut s);
    assert_eq!(s, [3, 3, -3, -3]);
}

/// Table 7.2 of TS 102 658, typed row by row (C3..C0 of each data bit).
#[test]
fn hamming_matches_the_generator_matrix() {
    let rows = [
        0b1110, 0b0111, 0b1010, 0b0101, 0b1011, 0b1100, 0b0110, 0b0011,
    ];
    for (i, &p) in rows.iter().enumerate() {
        assert_eq!(hamming_parity(0x80 >> i), p, "row {}", i + 1);
    }
    // Linear: the parity of any byte is the XOR of its rows.
    for d in 0..=255u8 {
        let x = (0..8)
            .filter(|i| d & (0x80 >> i) != 0)
            .fold(0, |a, i| a ^ rows[i]);
        assert_eq!(hamming_parity(d), x);
    }
}

#[test]
fn hamming_corrects_every_single_error() {
    for d in 0..=255u8 {
        let w = hamming_encode(d);
        assert_eq!(hamming_decode(w), Some((d, false)));
        for b in 0..12 {
            assert_eq!(
                hamming_decode(w ^ (1 << b)),
                Some((d, true)),
                "byte {d} bit {b}"
            );
        }
    }
}

#[test]
fn interleavers_follow_the_text_of_clause_7_4() {
    let v: Vec<u8> = (1..=72).collect();
    let mut o = [0u8; 72];
    interleave(&v, &mut o, 6);
    assert_eq!(&o[..7], &[1, 13, 25, 37, 49, 61, 2]);
    assert_eq!(o[71], 72);
    let mut d = [0u8; 72];
    deinterleave(&v, &mut d, 6);
    assert_eq!(&d[..6], &[1, 7, 13, 19, 25, 31]);
    let mut back = [0u8; 72];
    deinterleave(&o, &mut back, 6);
    assert_eq!(back.to_vec(), v);
    let v: Vec<u8> = (1..=120).collect();
    let mut o = [0u8; 120];
    interleave(&v, &mut o, 10);
    assert_eq!(&o[..11], &[1, 13, 25, 37, 49, 61, 73, 85, 97, 109, 2]);
    let mut d = [0u8; 120];
    deinterleave(&v, &mut d, 10);
    // The standard prints "1, 11, 22, 33 ..." here; reading the matrix
    // gives 1, 11, 21, 31 (the printed list looks like a typo).
    assert_eq!(&d[..4], &[1, 11, 21, 31]);
    let mut back = [0u8; 120];
    deinterleave(&o, &mut back, 10);
    assert_eq!(back.to_vec(), v);
}

#[test]
fn scrambler_is_a_maximal_pn9() {
    let mut s = Scrambler::new();
    let first: Vec<u8> = (0..511).map(|_| s.next_bit()).collect();
    let again: Vec<u8> = (0..511).map(|_| s.next_bit()).collect();
    assert_eq!(first, again, "period 511");
    // Maximal length: 256 ones and 255 zeros in a period.
    assert_eq!(first.iter().filter(|&&b| b == 1).count(), 256);
    let mut b = [1u8, 0, 1, 1, 0];
    Scrambler::apply(&mut b);
    Scrambler::apply(&mut b);
    assert_eq!(b, [1, 0, 1, 1, 0]);
}

fn rand_bits<const N: usize>(r: &mut Lcg) -> [u8; N] {
    let mut b = [0u8; N];
    for x in b.iter_mut() {
        *x = (r.next() & 1) as u8;
    }
    b
}

#[test]
fn field_codings_round_trip_and_correct() {
    let mut r = Lcg(3);
    for _ in 0..500 {
        let i: [u8; 41] = rand_bits(&mut r);
        let mut c = cch_encode(&i);
        let d = cch_decode(&c);
        assert!(d.crc_ok && d.bits == i && d.corrected == 0);
        // Any 6 consecutive transmitted bits hit 6 different blocks.
        let at = (r.next() % 67) as usize;
        for x in &mut c[at..at + 6] {
            *x ^= 1;
        }
        let d = cch_decode(&c);
        assert!(
            d.crc_ok && d.bits == i && d.corrected == 6 && d.uncorrectable == 0,
            "burst at {at}"
        );

        let i: [u8; 72] = rand_bits(&mut r);
        let mut c = mi_encode(&i);
        assert_eq!(mi_decode(&c).bits, i);
        let at = (r.next() % 111) as usize;
        for x in &mut c[at..at + 10] {
            *x ^= 1;
        }
        let d = mi_decode(&c);
        assert!(
            d.crc_ok && d.bits == i && d.corrected == 10,
            "burst at {at}"
        );

        let i: [u8; 17] = rand_bits(&mut r);
        let mut c = end_encode(&i);
        let d = end_decode(&c);
        assert!(d.crc_ok && d.bits == i);
        // Wreck the first copy entirely: the second still decodes.
        for x in &mut c[..36] {
            *x ^= (r.next() & 1) as u8;
        }
        let d = end_decode(&c);
        assert!(d.crc_ok && d.bits == i);
    }
}

#[test]
fn crc_catches_wrong_information() {
    // Change an information bit but keep the Hamming code valid: only the
    // CRC can see it.
    let mut r = Lcg(4);
    let mut caught = 0;
    for _ in 0..1000 {
        let i: [u8; 72] = rand_bits(&mut r);
        let mut j = i;
        let k = (r.next() % 72) as usize;
        j[k] ^= 1;
        // Encode j's info with i's CRC.
        let mut b = [0u8; 80];
        b[..72].copy_from_slice(&j);
        let c = crc8(&i);
        for t in 0..8 {
            b[72 + t] = (c >> (7 - t)) & 1;
        }
        assert_ne!(crc8(&j), c);
        caught += 1;
    }
    assert_eq!(caught, 1000);
    assert_eq!(crc7(&[0u8; 41]), 0);
    assert_ne!(crc7(&[1u8; 41]), crc7(&[0u8; 41]));
}

#[test]
fn channel_code_from_frequency() {
    // 6.25 kHz raster, first channel above 446.0 MHz: 446.003125 MHz.
    assert_eq!(channel_code_for(446_003_125, true), Some(0));
    assert_eq!(channel_code_for(446_009_375, true), Some(1));
    assert_eq!(channel_code_for(446_196_875, true), Some(31));
    // 12.5 kHz raster.
    assert_eq!(channel_code_for(146_000_000, false), Some(0));
    assert_eq!(channel_code_for(146_012_500, false), Some(2));
    assert_eq!(channel_code_for(146_387_500, false), Some(62));
    // Off raster.
    assert_eq!(channel_code_for(146_001_000, false), None);
    assert_eq!(channel_code_for(146_000_000, true), None);
    // Every 6.25 kHz centre gives a code 0..63, each 64 in a row once.
    let codes: Vec<u8> = (0..64)
        .map(|k| channel_code_for(446_003_125 + 6_250 * k, true).unwrap())
        .collect();
    assert_eq!(codes, (0..64).collect::<Vec<u8>>());
}

// ---- receiver ----

fn hdr(called: u32, calling: u32, mode: u8) -> Header {
    Header {
        mt: 0,
        called,
        calling,
        mode,
        version: 0,
        format: 1,
        mi_type: 0,
        mi_det: 0,
        ..Default::default()
    }
}

type FrameSeen = (u8, Cch, bool, Option<u8>, [[u8; 9]; 4]);

struct Heard {
    headers: Vec<(Header, bool, Option<u8>, HeaderKind)>,
    frames: Vec<FrameSeen>,
    ids: Vec<(u32, u32)>,
    ends: Vec<(End, bool)>,
    lost: usize,
}

fn run(x: &[i16], invert: bool, chunk: usize) -> Heard {
    let mut rx = Receiver::new();
    rx.set_invert(invert);
    let mut h = Heard {
        headers: vec![],
        frames: vec![],
        ids: vec![],
        ends: vec![],
        lost: 0,
    };
    for c in x.chunks(chunk) {
        rx.push(c);
        while let Some(e) = rx.pop() {
            match e {
                Event::Header {
                    kind,
                    header,
                    crc_ok,
                    cc,
                    ..
                } => h.headers.push((header, crc_ok, cc, kind)),
                Event::Frame {
                    frame,
                    cch,
                    cch_ok,
                    cc,
                    tch,
                } => h.frames.push((frame, cch, cch_ok, cc, tch)),
                Event::Ids { called, calling } => h.ids.push((called, calling)),
                Event::End { end, crc_ok } => h.ends.push((end, crc_ok)),
                Event::Lost => h.lost += 1,
            }
        }
    }
    assert_eq!(rx.stats.dropped, 0);
    h
}

fn test_call(seed: u64, nsf: usize, cc: u8) -> (Header, Vec<Super>, End, Vec<u8>) {
    let mut r = Lcg(seed);
    let h = hdr(0x00_1234 + seed as u32, 0x0A_BCDE, 0);
    // Slow data numbers the superframes, so each CCH is different.
    let sfs: Vec<Super> = (0..nsf)
        .map(|i| superframe(h.called, h.calling, 1, i as u32, &mut r))
        .collect();
    let e = End {
        end_type: 0,
        arq: 0,
        tx_wait: 0,
        status: 0,
    };
    let bits = call(&h, cc, &sfs, &e);
    (h, sfs, e, bits)
}

fn check_clean(heard: &Heard, h: &Header, sfs: &[Super], cc: u8) {
    assert_eq!(heard.headers.len(), 1, "headers");
    let (gh, ok, gcc, kind) = heard.headers[0];
    assert!(ok);
    assert_eq!(kind, HeaderKind::Message);
    assert_eq!(
        (gh.called, gh.calling, gh.mode, gh.mt),
        (h.called, h.calling, h.mode, 0)
    );
    assert_eq!(gcc, Some(cc));
    assert_eq!(heard.frames.len(), sfs.len() * 4, "frames");
    for (k, f) in heard.frames.iter().enumerate() {
        let (sf, fr) = (k / 4, k % 4);
        assert_eq!(f.0 as usize, fr);
        assert!(f.2, "cch of frame {k}");
        assert_eq!(f.1, sfs[sf].cch[fr]);
        assert_eq!(f.3, if fr % 2 == 1 { Some(cc) } else { None });
        for t in 0..4 {
            assert_eq!(f.4[t], sfs[sf].tch[fr * 4 + t], "tch {k}.{t}");
        }
    }
    assert_eq!(heard.ids, vec![(h.called, h.calling); sfs.len()]);
    assert_eq!(heard.ends.len(), 1);
    assert!(heard.ends[0].1);
    assert_eq!(heard.lost, 0);
}

#[test]
fn clean_call_decodes_exactly() {
    for (seed, cc) in [(1u64, 0u8), (2, 17), (3, 63)] {
        let (h, sfs, _, bits) = test_call(seed, 5, cc);
        let x = modulate(&bits, &Channel::default());
        check_clean(&run(&x, false, 4096), &h, &sfs, cc);
        // Pushed one sample at a time too.
        check_clean(&run(&x, false, 1), &h, &sfs, cc);
    }
}

#[test]
fn carrier_offset_gain_and_clock_error() {
    let (h, sfs, _, bits) = test_call(7, 6, 5);
    for (off, gain, clock) in [
        (-600.0, 1.0, 0.0),
        (450.0, 1.0, 0.0),
        (0.0, 0.6, 0.0),
        (0.0, 1.4, 0.0),
        (0.0, 1.0, 200e-6),
        (0.0, 1.0, -200e-6),
        (300.0, 0.8, 100e-6),
    ] {
        let x = modulate(
            &bits,
            &Channel {
                offset_hz: off,
                gain,
                clock,
                ..Default::default()
            },
        );
        let heard = run(&x, false, 777);
        println!("offset {off} Hz, gain {gain}, clock {clock}");
        check_clean(&heard, &h, &sfs, 5);
    }
}

#[test]
fn inverted_discriminator() {
    let (h, sfs, _, bits) = test_call(8, 3, 9);
    let x: Vec<i16> = modulate(&bits, &Channel::default())
        .iter()
        .map(|&v| v.saturating_neg())
        .collect();
    assert!(run(&x, false, 1000).frames.iter().all(|f| !f.2));
    check_clean(&run(&x, true, 1000), &h, &sfs, 9);
}

#[test]
fn end_frame_fields() {
    let (h, sfs, _, _) = test_call(9, 1, 3);
    let e = End {
        end_type: 1,
        arq: 2,
        tx_wait: 9,
        status: 21,
    };
    let bits = call(&h, 3, &sfs, &e);
    let heard = run(&modulate(&bits, &Channel::default()), false, 500);
    assert_eq!(heard.ends, vec![(e, true)]);
}

#[test]
fn late_entry_from_a_later_superframe() {
    let (h, sfs, _, bits) = test_call(10, 6, 12);
    // Start 1.5 superframes into the payload: preamble+header = 384 bits,
    // a superframe 1536 bits.
    let cut = 384 + 1536 + 900;
    let x = modulate(&bits[cut..], &Channel::default());
    let heard = run(&x, false, 333);
    assert!(heard.headers.is_empty());
    // From the next FS2 (start of superframe 3) on: 4 superframes.
    assert_eq!(heard.frames.len(), 16, "frames {}", heard.frames.len());
    assert!(heard.frames.iter().all(|f| f.2));
    assert_eq!(heard.frames[0].1, sfs[2].cch[0]);
    assert_eq!(heard.ids.len(), 4);
    assert!(heard.ids.iter().all(|&i| i == (h.called, h.calling)));
    assert_eq!(heard.ends.len(), 1);
}

#[test]
fn packet_header_by_fs4() {
    let h = Header {
        mt: 1,
        called: 0x123456,
        calling: 0x654321,
        mode: 4,
        ..Default::default()
    };
    let mut b = Vec::new();
    header_bits(&mut b, &h, 33, true);
    end_bits(&mut b, &End::default());
    let heard = run(&modulate(&b, &Channel::default()), false, 1000);
    assert_eq!(heard.headers.len(), 1);
    let (gh, ok, cc, kind) = heard.headers[0];
    assert_eq!(kind, HeaderKind::Packet);
    assert!(ok);
    assert_eq!(cc, Some(33));
    assert_eq!((gh.mt, gh.called, gh.calling), (1, 0x123456, 0x654321));
    assert_eq!(heard.ends.len(), 1);
}

#[test]
fn connection_request_header_then_end() {
    let h = Header {
        mt: 1,
        called: 77,
        calling: 88,
        mode: 6,
        mi_type: 2,
        mi_det: 0xA5,
        ..Default::default()
    };
    let mut b = Vec::new();
    header_bits(&mut b, &h, 0, false);
    end_bits(&mut b, &End::default());
    let heard = run(&modulate(&b, &Channel::default()), false, 1000);
    assert_eq!(heard.headers.len(), 1);
    assert_eq!(heard.headers[0].0.mi_det, 0xA5);
    assert_eq!(heard.headers[0].0.mi_type, 2);
    assert!(heard.frames.is_empty());
    assert_eq!(heard.ends.len(), 1);
    assert_eq!(heard.lost, 0);
}

#[test]
fn a_call_cut_off_reports_lost() {
    let (_, _, _, bits) = test_call(11, 4, 1);
    let cut = 384 + 1536 * 2 + 768; // in the middle of superframe 3
    let heard = run(
        &modulate(
            &bits[..cut],
            &Channel {
                noise_hz: 300.0,
                ..Default::default()
            },
        ),
        false,
        1000,
    );
    assert_eq!(heard.headers.len(), 1);
    assert_eq!(heard.frames.len(), 10);
    assert_eq!(heard.lost, 1);
    assert!(heard.ends.is_empty());
}

#[test]
fn noise_alone_gives_nothing() {
    let mut r = Lcg(12);
    for sigma in [100.0, 400.0, 1500.0, 4000.0] {
        // 60 s of white discriminator noise.
        let x: Vec<i16> = (0..24_000 * 60)
            .map(|_| ((r.gauss() * sigma) * 5.0).round().clamp(-32768.0, 32767.0) as i16)
            .collect();
        let heard = run(&x, false, 4096);
        let ok_frames = heard.frames.iter().filter(|f| f.2).count();
        let ok_headers = heard.headers.iter().filter(|h| h.1).count();
        println!(
            "noise {sigma} Hz: {} frames ({} CCH ok), {} headers ({} ok), {} ends",
            heard.frames.len(),
            ok_frames,
            heard.headers.len(),
            ok_headers,
            heard.ends.len()
        );
        assert_eq!(ok_frames, 0);
        assert_eq!(ok_headers, 0);
        assert!(heard.frames.is_empty() && heard.headers.is_empty() && heard.ends.is_empty());
        assert!(heard.ids.is_empty());
    }
}

/// Noise sweep: white noise on the discriminator, RMS in Hz per 24 kHz
/// sample (the symbol levels are +-350 and +-1050 Hz).
#[test]
fn noise_sweep() {
    let mut results = vec![];
    for sigma in [200.0, 400.0, 600.0, 800.0, 1000.0, 1200.0] {
        let (mut hdr_ok, mut frames_ok, mut tch_bits_wrong, mut ends_ok, mut sent_frames) =
            (0, 0, 0u32, 0, 0);
        let calls = 6;
        for c in 0..calls {
            let (h, sfs, _, bits) = test_call(100 + c, 5, 7);
            let x = modulate(
                &bits,
                &Channel {
                    noise_hz: sigma,
                    seed: 1000 + c,
                    ..Default::default()
                },
            );
            let heard = run(&x, false, 2048);
            hdr_ok += heard
                .headers
                .iter()
                .filter(|x| x.1 && x.0.called == h.called)
                .count();
            ends_ok += heard.ends.iter().filter(|e| e.1).count();
            sent_frames += sfs.len() * 4;
            for f in &heard.frames {
                if f.2 {
                    frames_ok += 1;
                }
            }
            // TCH bit errors in the frames that were placed (by CCH).
            for f in heard.frames.iter().filter(|f| f.2) {
                let sf = sfs.iter().position(|s| s.cch[f.0 as usize] == f.1);
                if let Some(sf) = sf {
                    for t in 0..4 {
                        for (a, b) in f.4[t].iter().zip(sfs[sf].tch[f.0 as usize * 4 + t].iter()) {
                            tch_bits_wrong += (a ^ b).count_ones();
                        }
                    }
                }
            }
        }
        let ber = f64::from(tch_bits_wrong) / (frames_ok.max(1) as f64 * 288.0);
        println!(
            "noise {sigma:>5} Hz: headers {hdr_ok}/{calls}, CCH ok {frames_ok}/{sent_frames}, ends {ends_ok}/{calls}, raw TCH BER {:.4}%",
            ber * 100.0
        );
        results.push((sigma, hdr_ok, frames_ok, sent_frames, ber));
    }
    // Everything at 200 Hz RMS; at 400 Hz every header and at least 98 %
    // of CCHs (a raw bit error rate near 0.4 % leaves about one CCH in 150
    // with two errors in a Hamming block), raw TCH BER under 1 %; most
    // CCHs at 600 Hz.
    assert!(results[0].1 == 6 && results[0].2 == results[0].3 && results[0].4 == 0.0);
    assert!(results[1].1 == 6 && results[1].2 * 100 >= results[1].3 * 98 && results[1].4 < 0.01);
    assert!(
        results[2].2 * 10 >= results[2].3 * 6,
        "600 Hz: {} of {}",
        results[2].2,
        results[2].3
    );
}

#[test]
fn receiver_size() {
    let n = core::mem::size_of::<Receiver>();
    println!("Receiver: {n} bytes");
    assert!(n < 12 * 1024, "{n}");
}
