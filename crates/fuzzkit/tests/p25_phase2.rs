//! Random and damaged-input fuzzing of the `p25p2` crate (P25 Phase 2,
//! the receive-only TDMA framing behind the beta.4 P25 TRUNK app).
//!
//! The real outside inputs are a stream of FM-discriminator samples and,
//! above that, the dibit bursts the demodulator produces. A hostile or
//! noisy channel can hand the follower any superframe at all, so the whole
//! chain — demod, sync search, burst field extraction, the RS and CRC on
//! the signalling, the MAC parser and the superframe follower — must never
//! panic, hang or read out of bounds.
//!
//! Dibits carry two bits; the burst code masks them, so feeding whole bytes
//! where a dibit is expected is a legitimate stress of that masking. The
//! lower Reed-Solomon entry points take 6-bit field symbols by contract, so
//! those inputs are masked to six bits here; the erasure positions are left
//! arbitrary on purpose, to test the decoder's own bounds check.
#![allow(clippy::unwrap_used, clippy::needless_range_loop, dead_code)]

use std::hint::black_box;

use p25p2::burst::DIBITS;
use p25p2::follow::BURSTS;

/// A 180-dibit burst from the front of `b` (zero-padded).
fn burst(b: &[u8]) -> [u8; DIBITS] {
    fuzzkit::arr::<DIBITS>(b)
}

/// A 12-burst superframe laid out from `b`.
fn superframe(b: &[u8]) -> [[u8; DIBITS]; BURSTS] {
    let mut sf = [[0u8; DIBITS]; BURSTS];
    for (i, burst) in sf.iter_mut().enumerate() {
        let start = i * DIBITS;
        let slice = b.get(start..).unwrap_or(&[]);
        *burst = fuzzkit::arr::<DIBITS>(slice);
    }
    sf
}

// --------------------------------------------------------- demod + sync ----

#[test]
fn p25p2_demod_from_audio() {
    // Any FM-discriminator-like audio into the H-DQPSK slicer; collect the
    // dibits it yields and run the sync search and the follower on them.
    fuzzkit::audio("p25p2_demod", 400_000, 48_000, |x, rng| {
        let pol = if rng.one_in(2) {
            p25p2::demod::Polarity::Normal
        } else {
            p25p2::demod::Polarity::Inverted
        };
        let mut d = Box::new(p25p2::demod::Demod::new(pol));
        let mut dibits: Vec<u8> = Vec::new();
        for &s in x {
            if let Some(di) = d.push(s) {
                dibits.push(di);
                if dibits.len() >= BURSTS * DIBITS {
                    break;
                }
            }
        }
        // bits for the sync search (two bits a dibit, MSB first)
        let mut bits: Vec<u8> = Vec::with_capacity(dibits.len() * 2);
        for &di in &dibits {
            bits.push((di >> 1) & 1);
            bits.push(di & 1);
        }
        let _ = black_box(p25p2::demod::SyncSearch::find(&bits));
        if dibits.len() >= BURSTS * DIBITS {
            let sf = superframe(&dibits);
            let mut follow = Box::new(p25p2::follow::Follow::new());
            let mut sink = p25p2::voice::CountSink::default();
            follow.on_superframe(&sf, &mut sink);
            while let Some(e) = follow.next_event() {
                let _ = black_box(e);
            }
        }
    });
}

#[test]
fn p25p2_sync_search_bits() {
    // The sync search over an arbitrary bit stream (reduced to 0/1).
    fuzzkit::bits("p25p2_sync", 400_000, &[], 4000, |bits| {
        let _ = black_box(p25p2::demod::SyncSearch::find(bits));
    });
}

// ------------------------------------------------------------- bursts -------

#[test]
fn p25p2_burst_fields() {
    // Arbitrary bursts through every per-burst extractor. The dibits are
    // whole bytes; the burst code must mask them to two bits.
    fuzzkit::bytes("p25p2_burst", 400_000, &[], 2 * DIBITS, |b| {
        let this = burst(b);
        let prev = burst(b.get(DIBITS..).unwrap_or(&[]));
        let _ = black_box(p25p2::burst::duid(&this));
        let _ = black_box(p25p2::burst::duid_bits(&this));
        let _ = black_box(p25p2::burst::isch_field(&prev, &this));
        for idx in 0..6usize {
            let vf = p25p2::burst::voice_frame(&this, idx);
            let _ = black_box(vf.len());
        }
        let mut hb = [0u8; 52];
        for facch in [false, true] {
            let n = p25p2::burst::signalling_hexbits(&this, facch, &mut hb);
            assert!(n <= 52, "hexbit count out of range: {n}");
            for h in &hb[..n.min(52)] {
                assert!(*h <= 0x3F, "hexbit wider than 6 bits");
            }
            let pdu = p25p2::burst::decode_signalling(&this, facch);
            assert!(pdu.len <= pdu.bits.len());
            if pdu.crc_ok {
                let _ = black_box(pdu.rs_fixed);
            }
            // the signalling bits, as the follower would read them
            let mut macs = [p25p2::mac::Mac::Other { opcode: 0 }; 8];
            let got = p25p2::mac::parse(&pdu.bits[..pdu.len], &mut macs);
            assert!(got <= macs.len());
        }
    });
}

#[test]
fn p25p2_descramble_roundtrip() {
    // Descrambling an arbitrary burst, then the follower on supers of them.
    fuzzkit::bytes("p25p2_scramble", 300_000, &[], BURSTS * DIBITS, |b| {
        let wacn = u32::from_le_bytes([
            *b.first().unwrap_or(&0),
            *b.get(1).unwrap_or(&0),
            *b.get(2).unwrap_or(&0),
            *b.get(3).unwrap_or(&0),
        ]);
        let sysid = u16::from_le_bytes([*b.get(4).unwrap_or(&0), *b.get(5).unwrap_or(&0)]);
        let color = u16::from_le_bytes([*b.get(6).unwrap_or(&0), *b.get(7).unwrap_or(&0)]);
        let mut scr = p25p2::scramble::Scrambler::new(wacn, sysid, color);
        let mut this = burst(b);
        p25p2::burst::descramble(&mut this, &mut scr, false);
        scr.restart();
        p25p2::burst::scramble(&mut this, &mut scr, true);
        // a whole superframe through the follower with this system seed
        let sf = superframe(b);
        let mut follow = Box::new(p25p2::follow::Follow::new());
        follow.set_system(wacn, sysid, color);
        let mut sink = p25p2::voice::CountSink::default();
        follow.on_superframe(&sf, &mut sink);
        let _ = black_box(follow.system());
    });
}

// ----------------------------------------------------- Reed-Solomon ---------

#[test]
fn p25p2_rs_decode() {
    // The full 63-symbol RS decoder: 6-bit symbols (contract), but with
    // wholly arbitrary erasure positions, including out of range and more
    // than NROOTS of them, to exercise its own bounds checks.
    use p25p2::rs::{self, N, NROOTS};
    fuzzkit::bytes("p25p2_rs", 300_000, &[], 160, |b| {
        let mut c = [0u8; N];
        for i in 0..N {
            c[i] = b.get(i).copied().unwrap_or(0) & 0x3F;
        }
        // erasure positions from the tail of b, up to a generous count,
        // values 0..=511 so most are in range but some are not.
        let mut er: Vec<usize> = Vec::new();
        for &x in b.get(N..).unwrap_or(&[]).iter().take(40) {
            er.push(usize::from(x) * 2);
        }
        let _ = black_box(rs::decode(&mut c, &er));

        // decode_block with arbitrary k / punctured, 6-bit rx symbols.
        let k = (usize::from(*b.first().unwrap_or(&0))) % 40;
        let punct = (usize::from(*b.get(1).unwrap_or(&0))) % (NROOTS + 4);
        let rx: Vec<u8> = b.iter().map(|&x| x & 0x3F).collect();
        let mut out = [0u8; 35];
        let _ = black_box(rs::decode_block(&rx, k, punct, &mut out));
    });
}

// ----------------------------------------------- signalling bit parsers ----

#[test]
fn p25p2_mac_and_crc() {
    // The MAC PDU parser and the CRC over arbitrary bit streams (0/1).
    fuzzkit::bits("p25p2_mac", 400_000, &[], 400, |bits| {
        let mut macs = [p25p2::mac::Mac::Other { opcode: 0 }; 16];
        let n = p25p2::mac::parse(bits, &mut macs);
        assert!(n <= macs.len());
        for m in &macs[..n.min(macs.len())] {
            if let p25p2::mac::Mac::Ptt { algid, .. } = m {
                let _ = black_box(p25p2::mac::Mac::protected(*algid));
            }
        }
        let _ = black_box(p25p2::crc::crc12(bits));
        let _ = black_box(p25p2::crc::check(bits));
    });
}

#[test]
fn p25p2_fec_isch_and_duid() {
    // The small coset decoders over arbitrary input.
    fuzzkit::bytes("p25p2_fec", 300_000, &[], 64, |b| {
        // ISCH 40-bit word from the first 8 bytes.
        let mut v = [0u8; 8];
        let n = b.len().min(8);
        v[..n].copy_from_slice(&b[..n]);
        let word = u64::from_le_bytes(v) & ((1u64 << 40) - 1);
        let _ = black_box(p25p2::fec::isch_decode(word));
        let mut out = [0u8; 40];
        p25p2::fec::isch_unpack(word, &mut out);
        let _ = black_box(p25p2::fec::isch_pack(&out));
        // DUID 8-bit coset word (each a single bit).
        let mut duid = [0u8; 8];
        for i in 0..8 {
            duid[i] = b.get(i).copied().unwrap_or(0) & 1;
        }
        let _ = black_box(p25p2::fec::duid_decode(&duid));
        let _ = black_box(p25p2::fec::duid_encode(b.first().copied().unwrap_or(0)));
    });
}
