//! Burst-layer round trips: DUID, ISCH, signalling PDU (SACCH/FACCH),
//! voice frames, scrambling, and error correction.

mod common;

use common::Rng;
use p25p2::burst::{self, DIBITS};
use p25p2::fec::{self, Isch};

#[test]
fn duid_roundtrip_and_one_error() {
    for v in [
        fec::duid::VOICE_4V,
        fec::duid::VOICE_2V,
        fec::duid::FACCH,
        fec::duid::SACCH,
    ] {
        let mut buf = [0u8; DIBITS];
        // place DUID only
        let b = common::signalling_burst(v, &[0u8; 168], false);
        let _ = &mut buf;
        assert_eq!(burst::duid(&b), Some(v), "clean DUID {v}");
    }
    // one bit error in a DUID symbol is corrected
    let mut b = common::signalling_burst(fec::duid::SACCH, &[0u8; 168], false);
    b[burst::DUID_SYMS[0]] ^= 1;
    assert_eq!(burst::duid(&b), Some(fec::duid::SACCH));
}

#[test]
fn isch_code_distance_and_decode() {
    // The model (40,9) code must have the minimum distance we rely on (13),
    // so the nearest-within-6 rule is unambiguous, and sync words sit well
    // clear of the codewords.
    let mut min_cw = u32::MAX;
    for a in 0u16..512 {
        let ca = fec::isch_encode(a);
        for b in (a + 1)..512 {
            let cb = fec::isch_encode(b);
            let d = (ca ^ cb).count_ones();
            if d < min_cw {
                min_cw = d;
            }
        }
    }
    assert!(min_cw >= 13, "ISCH model min distance {min_cw} < 13");

    // info round-trip through the field, with up to 6 bit errors corrected
    let mut rng = Rng(0x5151_5151_2222_3333);
    for _ in 0..300 {
        let info = (rng.next() % 512) as u16;
        let field = fec::isch_encode(info);
        let mut v = field;
        let e = rng.below(7); // 0..=6 errors
        let mut flipped = 0;
        let mut used = 0u64;
        while flipped < e {
            let bit = rng.below(40);
            if used & (1 << bit) != 0 {
                continue;
            }
            used |= 1 << bit;
            v ^= 1 << bit;
            flipped += 1;
        }
        match fec::isch_decode(v) {
            Isch::Info { info: got, .. } => assert_eq!(got, info, "e={e}"),
            other => panic!("expected Info, got {other:?} (e={e})"),
        }
    }

    // a sync word decodes as Sync, not Info
    for which in 0..2u8 {
        match fec::isch_decode(fec::isch_sync(which)) {
            Isch::Sync { which: w, errors } => {
                assert_eq!(w, which);
                assert_eq!(errors, 0);
            }
            other => panic!("expected Sync, got {other:?}"),
        }
    }
}

#[test]
fn isch_field_assembly_across_bursts() {
    // Build the opening ISCH of burst p from burst p-1's tail + burst p's
    // head, and recover the 9-bit fields.
    let info = fec::IschInfo {
        channel: 1,
        location: 2,
        fr: 1,
        ultra: 3,
    };
    let field = fec::isch_encode(info.to_word());
    let mut prev = [0u8; DIBITS];
    let mut this = [0u8; DIBITS];
    common::place_isch_first_half(&mut prev, field); // prev tail = first half
    common::place_isch_second_half(&mut this, field); // this head = second half
    let got = burst::isch_field(&prev, &this);
    assert_eq!(got, field);
    match fec::isch_decode(got) {
        Isch::Info { info: w, .. } => {
            assert_eq!(fec::IschInfo::from_word(w), info);
        }
        other => panic!("expected Info, got {other:?}"),
    }
}

fn check_signalling(is_facch: bool) {
    let duid = if is_facch {
        fec::duid::FACCH
    } else {
        fec::duid::SACCH
    };
    let payload_len = if is_facch { 144 } else { 168 };
    let mut rng = Rng(if is_facch { 0xF00D } else { 0x5ACC });
    for _ in 0..40 {
        let mut payload = [0u8; 168];
        rng.bits(&mut payload[..payload_len]);
        let burst_bits = common::signalling_burst(duid, &payload[..payload_len], is_facch);

        // clean decode
        let pdu = burst::decode_signalling(&burst_bits, is_facch);
        assert!(pdu.rs_ok, "RS failed (facch={is_facch})");
        assert!(pdu.crc_ok, "CRC failed (facch={is_facch})");
        assert_eq!(pdu.len, payload_len);
        assert_eq!(&pdu.bits[..payload_len], &payload[..payload_len]);

        // inject a few symbol errors within RS capacity (each errored symbol
        // is up to 3 dibits -> 1 hexbit); flip a handful of payload dibits.
        let mut noisy = burst_bits;
        for _ in 0..6 {
            // pick a payload symbol that is not DUID/sync
            loop {
                let s =
                    burst::PAYLOAD_FIRST + rng.below(burst::PAYLOAD_LAST - burst::PAYLOAD_FIRST);
                if burst::DUID_SYMS.contains(&s) {
                    continue;
                }
                if is_facch
                    && (*burst::FACCH_SYNC_SYMS.start()..=*burst::FACCH_SYNC_SYMS.end())
                        .contains(&s)
                {
                    continue;
                }
                noisy[s] ^= (rng.next() & 3) as u8;
                break;
            }
        }
        let pdu = burst::decode_signalling(&noisy, is_facch);
        assert!(
            pdu.rs_ok && pdu.crc_ok,
            "RS/CRC should correct a few errors"
        );
        assert_eq!(&pdu.bits[..payload_len], &payload[..payload_len]);
    }
}

#[test]
fn sacch_pdu_roundtrip() {
    check_signalling(false);
}

#[test]
fn facch_pdu_roundtrip() {
    check_signalling(true);
}

#[test]
fn scramble_is_reversible_and_leaves_fields() {
    let mut rng = Rng(0x9e37_79b9);
    let payload = [1u8; 168];
    let mut b = common::signalling_burst(fec::duid::SACCH, &payload, false);
    let before = b;
    common::scramble_for(&mut b, 3, 0xABCDE, 0x123, 0x2F7, false);
    assert_ne!(b, before, "scrambling should change payload symbols");
    // DUID symbols must be untouched (not scrambled)
    for &s in &burst::DUID_SYMS {
        assert_eq!(b[s], before[s], "DUID symbol {s} should not be scrambled");
    }
    // descramble restores it
    common::scramble_for(&mut b, 3, 0xABCDE, 0x123, 0x2F7, false);
    assert_eq!(b, before);
    let _ = &mut rng;
}

#[test]
fn voice_frames_roundtrip() {
    let mut rng = Rng(0x1122_3344);
    let mut frames = [[0u8; 72]; 4];
    for f in frames.iter_mut() {
        rng.bits(f);
    }
    let b = common::voice_burst(fec::duid::VOICE_4V, &frames);
    assert_eq!(burst::duid(&b), Some(fec::duid::VOICE_4V));
    for (i, want) in frames.iter().enumerate() {
        assert_eq!(&burst::voice_frame(&b, i), want, "voice frame {i}");
    }
}
