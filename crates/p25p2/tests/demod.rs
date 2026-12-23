//! Demodulator tests: recover dibits from the H-DQPSK discriminator
//! waveform (clean and with noise), find an S-ISCH sync in a bit stream, and
//! run the whole chain modulate -> demod -> follow.

mod common;

use common::Rng;
use p25p2::burst::DIBITS;
use p25p2::demod::{Polarity, SyncSearch};
use p25p2::fec;
use p25p2::follow::{Event, Follow};
use p25p2::mac;
use p25p2::voice::CountSink;

const WACN: u32 = 0xBB542;
const SYSID: u16 = 0x2F3;
const COLOR: u16 = 0x2AB;

/// Align recovered dibits to the sent ones by trying small offsets; returns
/// (offset, errors) for the best offset.
fn best_align(sent: &[u8], got: &[u8]) -> (usize, usize) {
    let mut best = (0usize, usize::MAX);
    for off in 0..=6usize {
        if got.len() < off + sent.len() {
            break;
        }
        let errs = sent
            .iter()
            .zip(&got[off..off + sent.len()])
            .filter(|(a, b)| a != b)
            .count();
        if errs < best.1 {
            best = (off, errs);
        }
    }
    best
}

#[test]
fn clean_dibits_recovered_exactly() {
    let mut rng = Rng(0x7777_1111_2222_3333);
    // preamble of 00 dibits to let the timing lock, then a random payload.
    let mut sent = vec![0u8; 24];
    for _ in 0..2000 {
        sent.push((rng.next() & 3) as u8);
    }
    let samples = common::modulate(&sent, 0.0, &mut rng);
    let got = common::demodulate(&samples, Polarity::Normal);
    // compare the payload portion (skip the preamble on both sides)
    let n = sent.len() - 24;
    let end = (24 + n).min(got.len());
    let (off, errs) = best_align(&sent[24..], &got[24..end]);
    assert_eq!(
        errs, 0,
        "clean recovery had {errs} dibit errors (off {off})"
    );
}

#[test]
fn noisy_dibits_mostly_recovered() {
    // Noise amplitude ~ half the inner level: still well separated.
    let mut rng = Rng(0x1357_9bdf_2468_ace0);
    let mut sent = vec![0u8; 24];
    for _ in 0..4000 {
        sent.push((rng.next() & 3) as u8);
    }
    let samples = common::modulate(&sent, 1800.0, &mut rng);
    let got = common::demodulate(&samples, Polarity::Normal);
    let n = sent.len() - 24;
    let (_, errs) = best_align(&sent[24..], &got[24..(24 + n).min(got.len())]);
    let rate = errs as f32 / n as f32;
    assert!(
        rate < 0.02,
        "dibit error rate {rate} too high under mild noise"
    );
}

#[test]
fn sync_search_finds_sisch() {
    // Embed an S-ISCH sync (40 bits) at a known offset in a bit stream.
    let mut bits = Vec::new();
    let mut rng = Rng(0xA5A5_5A5A);
    for _ in 0..37 {
        bits.push(rng.bit());
    }
    let sync = fec::isch_sync(1);
    for i in (0..40).rev() {
        bits.push(((sync >> i) & 1) as u8);
    }
    for _ in 0..50 {
        bits.push(rng.bit());
    }
    // corrupt 3 bits of the sync (within the radius of 6)
    bits[37 + 5] ^= 1;
    bits[37 + 17] ^= 1;
    bits[37 + 31] ^= 1;
    let found = SyncSearch::find(&bits);
    assert_eq!(found.map(|(o, w, _)| (o, w)), Some((37, 1)));
}

/// Build the two-slot superframe from the follow test, as a dibit stream.
fn build_superframe_dibits() -> ([[u8; DIBITS]; 12], Vec<u8>) {
    let g0 = 0x1234u16;
    let s0 = 0x0000_ABCDu32;
    let g1 = 0x4321u16;
    let s1 = 0x0000_DEF0u32;

    let ptt = |algid: u8, kid: u16, src: u32, grp: u16| {
        let mut b = Vec::new();
        push(&mut b, u32::from(mac::op::PTT), 8);
        push(&mut b, u32::from(algid), 8);
        push(&mut b, u32::from(kid), 16);
        push(&mut b, src, 24);
        push(&mut b, u32::from(grp), 16);
        b.resize(144, 0);
        b
    };

    let mut bursts = [[0u8; DIBITS]; 12];
    bursts[0] = sigb(0, fec::duid::FACCH, &ptt(mac::ALGID_CLEAR, 0, s0, g0), true);
    bursts[1] = sigb(1, fec::duid::FACCH, &ptt(0x84, 0x1007, s1, g1), true);
    for (k, idx) in [2usize, 4, 6, 8].iter().enumerate() {
        bursts[*idx] = voiceb(*idx, 0x10 + k as u8);
    }
    for (k, idx) in [3usize, 5, 7, 9].iter().enumerate() {
        bursts[*idx] = voiceb(*idx, 0x20 + k as u8);
    }
    // idle SACCH on 10,11 to keep them valid
    for idx in [10usize, 11] {
        let mut payload = vec![0u8; 168];
        for (i, p) in payload.iter_mut().take(8).enumerate() {
            *p = (mac::op::IDLE >> (7 - i)) & 1;
        }
        bursts[idx] = sigb(idx, fec::duid::SACCH, &payload, false);
    }

    let mut dibits = Vec::with_capacity(12 * DIBITS);
    for b in &bursts {
        dibits.extend_from_slice(b);
    }
    (bursts, dibits)
}

fn push(b: &mut Vec<u8>, v: u32, n: usize) {
    for i in (0..n).rev() {
        b.push(((v >> i) & 1) as u8);
    }
}
fn sigb(index: usize, duid: u8, payload: &[u8], facch: bool) -> [u8; DIBITS] {
    let mut b = common::signalling_burst(duid, payload, facch);
    common::scramble_for(&mut b, index, WACN, SYSID, COLOR, facch);
    b
}
fn voiceb(index: usize, tag: u8) -> [u8; DIBITS] {
    let mut frames = [[0u8; 72]; 4];
    for (fi, f) in frames.iter_mut().enumerate() {
        for (bi, bit) in f.iter_mut().enumerate() {
            *bit = ((tag as usize + fi + bi) & 1) as u8;
        }
    }
    let mut b = common::voice_burst(fec::duid::VOICE_4V, &frames);
    common::scramble_for(&mut b, index, WACN, SYSID, COLOR, false);
    b
}

#[test]
fn whole_chain_modulate_demod_follow() {
    let (_bursts, dibits) = build_superframe_dibits();

    // preamble, superframe, tail; modulate clean, demod, align, re-slice.
    let mut stream = vec![0u8; 24];
    stream.extend_from_slice(&dibits);
    stream.extend_from_slice(&[0u8; 8]);
    let mut rng = Rng(0x2026_1222);
    let samples = common::modulate(&stream, 0.0, &mut rng);
    let got = common::demodulate(&samples, Polarity::Normal);

    // Align the recovered stream to the sent one.
    let (off, errs) = {
        let mut best = (0usize, usize::MAX);
        for o in 0..=6 {
            if got.len() < o + stream.len() {
                break;
            }
            let e = stream
                .iter()
                .zip(&got[o..o + stream.len()])
                .filter(|(a, b)| a != b)
                .count();
            if e < best.1 {
                best = (o, e);
            }
        }
        best
    };
    assert_eq!(errs, 0, "chain lost dibits (off {off})");

    // Re-slice the recovered superframe (after the 24-dibit preamble).
    let start = off + 24;
    let mut bursts = [[0u8; DIBITS]; 12];
    for (bi, b) in bursts.iter_mut().enumerate() {
        for (di, d) in b.iter_mut().enumerate() {
            *d = got[start + bi * DIBITS + di];
        }
    }

    let mut f = Follow::new();
    f.set_system(WACN, SYSID, COLOR);
    let mut sink = CountSink::default();
    f.on_superframe(&bursts, &mut sink);

    let mut starts = 0;
    let mut encrypted_call = false;
    while let Some(e) = f.next_event() {
        if let Event::CallStart { encrypted, .. } = e {
            starts += 1;
            encrypted_call |= encrypted;
        }
    }
    assert_eq!(starts, 2, "both calls should start after the full chain");
    assert!(encrypted_call, "the encrypted call should be flagged");
    assert_eq!(sink.count, [16, 16], "16 voice frames recovered per slot");
    assert_eq!(f.crc_bad, 0);
    assert_eq!(f.rs_bad, 0);
}
