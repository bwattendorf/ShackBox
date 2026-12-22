//! Fuzz the Q65 receive and decode paths: random and pathological input
//! must never panic, loop forever, or return more than the bounded number
//! of decodes. (Untrusted input to the receiver is the audio stream and the
//! per-symbol metrics derived from it.)

mod common;
use common::Rng;
use q65::rx::{Receiver, MAX_DECODES};
use q65::{code, rs, Period, Submode};

#[test]
fn random_audio_never_panics_and_is_bounded() {
    let mut rng = Rng(0xC0FFEE);
    let modes = [
        (Period::S30, Submode::A),
        (Period::S30, Submode::B),
        (Period::S15, Submode::A),
    ];
    for it in 0..120 {
        let (period, submode) = modes[it % modes.len()];
        let mut rx = Box::new(Receiver::new(period, submode, 400.0, 1700.0));
        // a random amount of audio, sometimes far too short, sometimes long
        let secs = (rng.below(40) as f64) / 10.0 + 0.1;
        let n = (secs * 12_000.0) as usize;
        // several flavours of junk
        let kind = rng.below(5);
        let mut chunk = [0i16; 777];
        let mut made = 0;
        while made < n {
            for c in chunk.iter_mut() {
                *c = match kind {
                    0 => rng.next_u32() as i16,
                    1 => {
                        if rng.below(2) == 0 {
                            i16::MAX
                        } else {
                            i16::MIN
                        }
                    }
                    2 => 0,
                    3 => (rng.below(2000) as i16) - 1000,
                    _ => {
                        if rng.below(50) == 0 {
                            i16::MAX
                        } else {
                            0
                        }
                    } // sparse impulses
                };
            }
            let take = chunk.len().min(n - made);
            rx.push(&chunk[..take]);
            made += take;
        }
        let out = rx.finish();
        assert!(out.len() <= MAX_DECODES);
        // whatever it returns must at least carry a self-consistent CRC,
        // because the receiver only accepts CRC-valid payloads
        for d in out {
            // re-encoding and re-checking the payload's symbols must agree
            let sym = code::message_symbols(&d.payload);
            assert_eq!(code::payload_from_symbols(&sym), Some(d.payload));
        }
    }
}

#[test]
fn random_symbols_and_erasures_never_panic() {
    let mut rng = Rng(0x1234_5678);
    for _ in 0..20_000 {
        let mut hard = [0u8; 63];
        for h in hard.iter_mut() {
            *h = (rng.below(64)) as u8;
        }
        let synd = rs::syndromes(&hard);
        // a random, possibly invalid erasure list (repeats, out of range, too many)
        let k = rng.below(70) as usize;
        let mut eras = Vec::with_capacity(k);
        for _ in 0..k {
            eras.push(rng.below(70) as u8);
        }
        if let Some(d) = rs::decode(&hard, &synd, &eras) {
            // any success must be a real codeword
            assert!(rs::syndromes(&d.codeword).iter().all(|&s| s == 0));
        }
    }
}

#[test]
fn random_payload_symbols_never_panic_in_crc() {
    let mut rng = Rng(0x9999);
    let mut accepted = 0u64;
    for _ in 0..50_000 {
        let mut sym = [0u8; 15];
        for s in sym.iter_mut() {
            *s = rng.below(64) as u8;
        }
        if code::payload_from_symbols(&sym).is_some() {
            accepted += 1;
        }
    }
    // about 1 in 4096 random 89-bit words passes a 12-bit CRC by chance
    assert!(
        accepted < 50_000 / 200,
        "too many chance CRC passes: {accepted}"
    );
}
