//! SELCAL decode at 16 kHz, the rate the ShackBox firmware feeds it
//! (apps/selcal, kit_radio.h KIT_RX_RATE = 16000). The crate's own tests
//! cover 8 and 12 kHz; the firmware's receive audio is 16 kHz, so this
//! proves a code and its target alert decode at that rate too. Receive
//! only; the generator in `common` is a test aid, not a transmitter, and
//! all codes are made up.

#[allow(dead_code)] // common is shared with rx.rs, which uses the rest
mod common;
use common::{tx, Timing};
use selcal::{Alphabet, Decode, Decoder, Params};

const RATE: u32 = 16_000; // KIT_RX_RATE

/// Decode a signal pushed in 256-sample blocks, as selcal_rx.c does (BLK).
fn decode(alpha: Alphabet, sig: &[i16], target: Option<[u8; 4]>) -> Vec<Decode> {
    let mut d = Decoder::with_params(alpha, RATE, Params::default()).expect("decoder");
    d.set_target(target);
    let mut out = Vec::new();
    for ch in sig.chunks(256) {
        d.push(ch, &mut |dec| out.push(*dec));
    }
    d.flush(&mut |dec| out.push(*dec));
    out
}

#[test]
fn round_trip_16_at_16000_hz() {
    for code in [b"ABCD", b"JKPS", b"KMGQ"] {
        let sig = tx(Alphabet::Tones16, code, 6000.0, Timing::default(), RATE);
        let got = decode(Alphabet::Tones16, &sig, None);
        assert_eq!(got.len(), 1, "code {:?}", core::str::from_utf8(code));
        assert_eq!(&got[0].code, code);
        assert!(!got[0].is_target, "no target set: no alert");
    }
}

#[test]
fn round_trip_32_at_16000_hz() {
    // a SELCAL-32 code with an added-tone character (T) and a digit
    let sig = tx(Alphabet::Tones32, b"AT19", 6000.0, Timing::default(), RATE);
    let got = decode(Alphabet::Tones32, &sig, None);
    assert_eq!(got.len(), 1);
    assert_eq!(&got[0].code, b"AT19");
}

#[test]
fn target_alert_at_16000_hz() {
    let want = *b"JKPS";
    let hit = tx(Alphabet::Tones16, &want, 6000.0, Timing::default(), RATE);
    let miss = tx(Alphabet::Tones16, b"ABCD", 6000.0, Timing::default(), RATE);

    let got = decode(Alphabet::Tones16, &hit, Some(want));
    assert_eq!(got.len(), 1);
    assert!(got[0].is_target, "the chosen code must alert");

    let got = decode(Alphabet::Tones16, &miss, Some(want));
    assert_eq!(got.len(), 1);
    assert!(!got[0].is_target, "another code must not alert");
}
