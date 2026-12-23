//! FT8/FT4, WSPR, JT65 and JT9: message unpacking, the CRC and the
//! decoders' soft-bit back ends, the receivers on random audio, and the
//! FT8 contact sequencer and caller picker on received text.
#![allow(clippy::unwrap_used)]

use std::hint::black_box;

const TEXTS: &[&str] = &[
    "CQ W1BAW FN42",
    "W1BAW K1ABC -12",
    "K1ABC W1BAW R-09",
    "W1BAW K1ABC RR73",
    "CQ POTA W1BAW FN42",
    "CQ DX K1ABC FN31",
    "<W1BAW/P> K1ABC",
    "TNX 73 GL",
    "K1ABC/R W1BAW FN42",
];

fn payloads() -> Vec<Vec<u8>> {
    TEXTS
        .iter()
        .filter_map(|t| ft8::message::pack(t).ok())
        .map(|p| p.to_vec())
        .collect()
}

#[test]
fn ft8_unpack() {
    let p = payloads();
    let r: Vec<&[u8]> = p.iter().map(|v| v.as_slice()).collect();
    fuzzkit::bytes("ft8_unpack", 300_000, &r, 10, |b| {
        let p = fuzzkit::arr::<10>(b);
        if let ft8::message::Unpacked::Text(m) = ft8::message::unpack(&p) {
            let s = m.as_str();
            // what we show can be packed again (free text at worst) or is
            // refused cleanly
            let _ = black_box(ft8::message::pack(s));
        }
        let _ = black_box(ft8::check_crc(&fuzzkit::arr::<12>(b)));
        let p4 = ft8::ft4::scramble(&p);
        let _ = black_box(ft8::message::unpack(&p4));
    });
}

#[test]
fn ft8_crc_rejects_random() {
    // a 14-bit CRC: about 1 in 16384 random blocks pass
    let mut rng = fuzzkit::Rng::new(0xF78);
    let mut pass = 0;
    let n = 200_000;
    for _ in 0..n {
        let mut a = [0u8; 12];
        rng.fill(&mut a);
        if ft8::check_crc(&a).is_some() {
            pass += 1;
        }
    }
    assert!(
        pass < n / 2000,
        "{pass} of {n} random blocks passed the CRC"
    );
}

#[test]
fn ft8_pack_text() {
    fuzzkit::text("ft8_pack", 200_000, TEXTS, 60, |s| {
        if let Ok(p) = ft8::message::pack(s) {
            let _ = black_box(ft8::message::unpack(&p));
            let _ = black_box(ft8::symbols(&p));
        }
    });
}

#[test]
fn ft8_ldpc_soft() {
    fuzzkit::soft("ft8_ldpc", 2_000, ft8::N, |x| {
        let llr: [f32; ft8::N] = x.try_into().unwrap();
        if let Some(bits) = ft8::ldpc::decode(&llr, 30) {
            let _ = black_box(bits);
        }
        let _ = black_box(ft8::ldpc::decode_min_sum(&llr, 30));
    });
}

#[test]
fn ft8_sequencer_and_picker_on_heard_text() {
    fuzzkit::text("ft8_qso", 100_000, TEXTS, 80, |s| {
        for start in 0..3 {
            let mut q = ft8::qso::Sequencer::new("W1BAW", "FN42");
            match start {
                0 => q.call_cq(),
                1 => q.answer("K1ABC", -10),
                _ => {}
            }
            for snr in [-30, 0, 99] {
                let _ = black_box(q.hear(s, snr));
                let _ = black_box(q.next_tx());
                let _ = black_box(q.take_done());
            }
            let _ = black_box(q.partner());
        }
        let heard = [
            ft8::pick::Heard {
                text: s,
                snr_db: -5,
                freq_hz: 1500,
                odd: false,
            },
            ft8::pick::Heard {
                text: "CQ K1ABC FN31",
                snr_db: -20,
                freq_hz: 900,
                odd: true,
            },
        ];
        let prefs = ft8::pick::Prefs {
            me: "W1BAW",
            min_snr_db: -24,
            dx_ok: true,
            directed_ok: true,
            cq_ok: true,
        };
        let _ = black_box(ft8::pick::choose(&heard, &prefs, |_, _| {
            ft8::pick::Worked::default()
        }));
        let _ = black_box(ft8::pick::clear_freq(&heard, 200, 3000, 50));
    });
}

#[test]
fn ft8_and_ft4_receivers_audio() {
    fuzzkit::audio("ft8_rx", 1_000_000, 12_000 * 15, |x, rng| {
        if x.len() % 2 == 0 {
            let mut rx = Box::new(ft8::rx::Receiver::new());
            rx.start();
            fuzzkit::feed(x, rng, |c| rx.push(c));
            let mut out = [None; ft8::rx::MAX_SPOTS];
            let n = rx.finish_passes(&mut out, 1 + x.len() % 3);
            assert!(n <= out.len());
        } else {
            let mut rx = Box::new(ft8::ft4::Receiver::new());
            rx.start();
            fuzzkit::feed(x, rng, |c| rx.push(c));
            let mut out = [None; ft8::rx::MAX_SPOTS];
            let n = rx.finish(&mut out);
            assert!(n <= out.len());
        }
    });
}

#[test]
fn wspr_unpack_and_fano() {
    fuzzkit::bytes("wspr_unpack", 300_000, &[], 8, |b| {
        let w = fuzzkit::arr::<8>(b);
        let call = u32::from_le_bytes([w[0], w[1], w[2], w[3]]);
        let gp = u32::from_le_bytes([w[4], w[5], w[6], w[7]]);
        for p in [
            wspr::Packed {
                call,
                grid_power: gp,
            },
            wspr::Packed {
                call: call % 262_177_560,
                grid_power: gp % (1 << 22),
            },
        ] {
            if let Some(m) = wspr::unpack(p) {
                let _ = black_box(format!("{m:?}"));
            }
        }
    });
    fuzzkit::soft("wspr_fano", 300, wspr::SYMBOLS, |x| {
        let s: [f32; wspr::SYMBOLS] = x.try_into().unwrap();
        let _ = black_box(wspr::decode::decode(&s, 20_000));
        let _ = black_box(wspr::decode::decode_raw(&s, 20_000));
    });
}

#[test]
fn wspr_receiver_audio() {
    fuzzkit::audio("wspr_rx", 1_000_000, 12_000 * 30, |x, rng| {
        let mut rx = Box::new(wspr::rx::Receiver::new());
        rx.start();
        fuzzkit::feed(x, rng, |c| rx.push(c));
        let mut out = [None; wspr::rx::MAX_SPOTS];
        assert!(rx.finish(&mut out) <= out.len());
    });
}

#[test]
fn jt65_unpack_and_rs() {
    fuzzkit::bytes("jt65_unpack", 300_000, &[], 12, |b| {
        let w = fuzzkit::arr::<12>(b);
        let nc1 = u32::from_le_bytes([w[0], w[1], w[2], w[3]]);
        let nc2 = u32::from_le_bytes([w[4], w[5], w[6], w[7]]);
        let ng = u32::from_le_bytes([w[8], w[9], w[10], w[11]]);
        for p in [
            jt65::message::Packed { nc1, nc2, ng },
            jt65::message::Packed {
                nc1: nc1 >> 4,
                nc2: nc2 >> 4,
                ng: ng & 0xFFFF,
            },
        ] {
            if let Ok(t) = jt65::message::unpack(p) {
                let _ = black_box(format!("{t:?}"));
            }
        }
    });
    fuzzkit::bytes("jt65_rs", 30_000, &[], 63 + 70, |b| {
        let mut r = [0u8; jt65::CODE_SYMBOLS];
        for (d, s) in r.iter_mut().zip(b) {
            *d = s & 63;
        }
        let synd = jt65::rs::syndromes(&r);
        let eras: Vec<u8> = b.iter().skip(63).copied().collect();
        let _ = black_box(jt65::rs::decode(&r, &synd, &eras));
        // positions as the receiver would give them: in range, distinct
        let mut seen = [false; 63];
        let eras2: Vec<u8> = eras
            .iter()
            .map(|e| e % 63)
            .filter(|&e| !std::mem::replace(&mut seen[e as usize], true))
            .take(51)
            .collect();
        let _ = black_box(jt65::rs::decode(&r, &synd, &eras2));
    });
}

#[test]
fn jt65_and_jt9_receivers_audio() {
    fuzzkit::audio("jt65_rx", 1_000_000, 12_000 * 20, |x, rng| {
        let mut rx = Box::new(jt65::rx::Receiver::new());
        rx.start();
        fuzzkit::feed(x, rng, |c| rx.push(c));
        let n = rx.finish();
        assert_eq!(n, rx.decodes().len());
    });
    fuzzkit::audio("jt9_rx", 1_000_000, 12_000 * 20, |x, rng| {
        let mut rx = Box::new(jt9::rx::Receiver::new());
        rx.start();
        fuzzkit::feed(x, rng, |c| rx.push(c));
        let n = rx.finish();
        assert_eq!(n, rx.decodes().len());
    });
    fuzzkit::soft("jt9_fano", 300, jt9::CHANNEL_BITS, |x| {
        let s: [f32; jt9::CHANNEL_BITS] = x.try_into().unwrap();
        let _ = black_box(jt9::fano::decode(&s, 20_000));
    });
}
