//! Decode equivalence of the HF receiver against XARA's.
//!
//! `vectors/hf_rx_decodes.txt` holds what the HF receiver decoded, frame
//! by frame and control code by control code, over noise sweeps from
//! clean to past failure, when its sample history was kept in f64 as
//! XARA kept it (the receiver then gave XARA's numbers to the bit). The
//! file was written by this test with `XARA_WRITE_VECTORS=1` before the
//! history went to f32 (docs/XARA_PORT.md). The test checks that every
//! case decodes the same frames to the same bytes and the same control
//! codes: none lost and none gained.
//!
//! The transmissions are this crate's modulators', which give XARA's
//! samples to the bit (tests/tx_fidelity.rs), so the vectors are XARA's
//! transmitter into XARA's receiver.

use xara_testkit::phy_common as common;

use common::{Rng, random_frame};
use xara_phy::call::call_hash;
use xara_phy::hf::ctrl::{Codebook, Fmt, Role, leadin_grids, leadin_symbols, synth};
use xara_phy::hf::level::{Bandwidth, Record};
use xara_phy::hf::rx::ctrl::rx_entries;
use xara_phy::hf::rx::receiver::{Event, Receiver};
use xara_phy::hf::tx::Modulator;

const VECTORS: &str = concat!(
    env!("CARGO_MANIFEST_DIR"),
    "/tests/vectors/hf_rx_decodes.txt"
);

/// Noise (standard deviation, signal RMS 0.12 at 48 kHz) from clean to
/// past where every level fails.
const SIGMAS: [f64; 14] = [
    0.05, 0.1, 0.2, 0.3, 0.45, 0.6, 0.8, 1.0, 1.3, 1.7, 2.2, 2.8, 3.5, 4.5,
];

fn normalise(x: &[f64]) -> Vec<f64> {
    let rms = (x.iter().map(|v| v * v).sum::<f64>() / x.len() as f64).sqrt();
    x.iter().map(|v| v / (rms + 1e-12) * 0.12).collect()
}

fn fnv(b: &[u8]) -> u64 {
    b.iter().fold(0xcbf2_9ce4_8422_2325, |h, &v| {
        (h ^ u64::from(v)).wrapping_mul(0x0100_0000_01b3)
    })
}

/// What a case decoded, and when (timings reported, not asserted).
fn describe(ev: &[Event]) -> (String, String) {
    let (mut key, mut when) = (String::new(), String::new());
    for e in ev {
        match e {
            Event::Frame(f) => {
                let d = &f.frame;
                key += &format!(
                    " F{}.{}:{}:{}:{:016x}",
                    d.record,
                    d.index,
                    u8::from(d.ok),
                    d.bytes.len(),
                    fnv(&d.bytes)
                );
                when += &format!(" {}", d.t);
            }
            Event::Ctrl(c) => {
                key += &format!(" C{}.{}", c.det.code, c.det.fmt.index());
                when += &format!(" {}:{}", c.det.t_end, c.det.hits);
            }
            Event::Tx(_) => {}
        }
    }
    (key, when)
}

fn run(rx: &mut Receiver, x: &[f64]) -> Vec<Event> {
    let mut ev: Vec<Event> = x.chunks(480).flat_map(|b| rx.feed(b)).collect();
    ev.extend(rx.flush());
    ev
}

fn cases() -> Vec<(String, String, String)> {
    let mut out = Vec::new();
    let grids = leadin_grids();
    for bw in Bandwidth::ALL {
        let m = Modulator::new(bw);
        let mut cb = Codebook::new(
            call_hash(b"N1CALL"),
            [call_hash(b"N2CALL"), 0, 0, 0, 0],
            Role::Caller,
            bw,
        );
        cb.set_connect_codes(call_hash(b"N2CALL"), Role::Caller);
        let entries = rx_entries(&cb, 0);
        // The free levels (sessions are capped at record 4).
        for r in 1..=4 {
            let Some(rec) = Record::new(r) else { continue };
            for (si, &sigma) in SIGMAS.iter().enumerate() {
                for seed in 0..2u64 {
                    let mut rng = Rng::new(1000 + 100 * r as u64 + 10 * si as u64 + seed);
                    let n = bw.level(rec).frame_bytes() as usize;
                    let (f1, f2) = (random_frame(&mut rng, n), random_frame(&mut rng, n));
                    let tx = normalise(&m.transmission(rec, &[&f1, &f2], &mut |k| rng.below(k)));
                    let mut x = vec![0.0; 24000];
                    x.extend(tx);
                    x.extend(vec![0.0; 24000]);
                    let x: Vec<f64> = x.iter().map(|v| v + sigma * rng.gauss()).collect();
                    let mut rx = Receiver::new(bw, &[rec], 2, None);
                    let (key, when) = describe(&run(&mut rx, &x));
                    out.push((format!("{bw:?} data {r} {sigma} {seed}"), key, when));
                }
            }
        }
        for (fmt, code) in [(Fmt::F0, 1), (Fmt::F1, 7), (Fmt::F2, 49)] {
            for (si, &sigma) in SIGMAS.iter().enumerate() {
                let mut rng = Rng::new(5000 + 10 * si as u64 + fmt.index() as u64);
                let lead = &grids[fmt.index()][..leadin_symbols(fmt, code, 0) as usize];
                let mut x = vec![0.0; 24000];
                x.extend(normalise(&synth(lead, cb.rx(fmt, code))));
                x.extend(vec![0.0; 24000]);
                let x: Vec<f64> = x.iter().map(|v| v + sigma * rng.gauss()).collect();
                let mut rx = Receiver::new(bw, &[], 1, Some(&entries));
                let (key, when) = describe(&run(&mut rx, &x));
                out.push((
                    format!("{bw:?} ctrl {} {code} {sigma}", fmt.index()),
                    key,
                    when,
                ));
            }
        }
    }
    out
}

/// A case as the station sees it: a frame that failed its check keeps its
/// place, record and length, but not its bytes, which the station drops
/// (xara-arq's station/hf.rs passes an empty frame on). The f32 history
/// gives other noise in some such frames (counted and reported).
fn as_station_sees(key: &str) -> String {
    key.split(' ')
        .map(|t| match t.rsplit_once(':') {
            Some((head, _)) if head.contains(":0:") => format!("{head}:-"),
            _ => t.to_string(),
        })
        .collect::<Vec<_>>()
        .join(" ")
}

#[test]
fn hf_receiver_decodes_what_xaras_decoded() {
    let got = cases();
    if std::env::var_os("XARA_WRITE_VECTORS").is_some() {
        let text: String = got
            .iter()
            .map(|(c, k, w)| format!("{c} |{k} |{w}\n"))
            .collect();
        std::fs::write(VECTORS, text).unwrap();
        return;
    }
    let text = std::fs::read_to_string(VECTORS).unwrap();
    let want: Vec<(&str, &str, &str)> = text
        .lines()
        .map(|l| {
            let mut p = l.splitn(3, " |");
            (
                p.next().unwrap(),
                p.next().unwrap_or(""),
                p.next().unwrap_or(""),
            )
        })
        .collect();
    assert_eq!(got.len(), want.len(), "number of cases");
    let (mut differ, mut moved, mut decoded, mut garbage) = (Vec::new(), 0, 0, 0);
    for ((c, k, w), (wc, wk, ww)) in got.iter().zip(&want) {
        assert_eq!(c, wc, "case order");
        if as_station_sees(k) != as_station_sees(wk) {
            differ.push(format!("{c}: got{k}, XARA{wk}"));
        } else if k != wk {
            garbage += 1;
        }
        if w != ww {
            moved += 1;
        }
        decoded += k.matches(":1:").count() + k.matches(" C").count();
    }
    eprintln!(
        "{} cases, {decoded} frames and codes decoded, {moved} with a timing or hit count changed, \
         {garbage} with other bytes in a frame that failed its check",
        got.len()
    );
    assert!(differ.is_empty(), "{}", differ.join("\n"));
    // The sweep must reach both sides of every threshold.
    assert!(
        decoded > got.len() / 2
            && want
                .iter()
                .any(|w| !w.1.contains(":1:") && w.0.contains("data"))
    );
}
