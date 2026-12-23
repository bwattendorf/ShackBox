#![allow(clippy::unwrap_used)]
//! One burst whose on-air bits come straight from ITU-R M.1371-6, not
//! from this crate or tests/common: the published type 1 example
//! sentence's message bits, bytes output least significant bit first
//! (Annex 2 A2-3.3.7), ISO/IEC 13239 FCS, stuffing, training sequence,
//! flags and NRZI. The levels below were printed by
//! tests/data/onair_type1.py, which does each step bit by bit and says
//! which section it follows.
mod common;
use ais::msg::{from_armoured, to_nmea};
use ais::rx::Receiver;

const SENTENCE: &str = "!AIVDM,1,1,,B,177KQJ5000G?tO`K>RA1wUbN0TKH,0*5C";
const PAYLOAD: &[u8] = b"177KQJ5000G?tO`K>RA1wUbN0TKH";
/// NRZI levels (1 = high), most significant bit of each byte first.
const LEVELS: &str = "333333016a5e386baca95595f7a0c0e29eb6d481ce413545ae25acc07f";
/// Air bits in the burst (the rest of the last byte is padding).
const NBITS: usize = 226;

/// Rectangular frequency steps of +-2400 Hz, 5 samples a bit at 48 kHz,
/// 5 discriminator units a Hz, silence either side.
fn signal() -> Vec<i16> {
    let mut x = vec![0i16; 300];
    for i in 0..NBITS {
        let byte = u8::from_str_radix(&LEVELS[i / 8 * 2..i / 8 * 2 + 2], 16).unwrap();
        let level = (byte >> (7 - i % 8)) & 1;
        let v: i16 = if level == 1 { 12000 } else { -12000 };
        x.extend([v; 5]);
    }
    x.extend([0i16; 600]);
    x
}

#[test]
fn burst_derived_from_the_standard_decodes_as_published() {
    let mut rx = Receiver::new(48000).unwrap();
    rx.push(&signal());
    // The FCS passed (the HDLC layer kept it), once.
    assert_eq!(rx.counts().frames, 1);
    let r = rx.read().unwrap();
    let m = r.msg;
    assert_eq!(m.msg_type, 1);
    assert_eq!(m.mmsi, 477_553_000);
    assert_eq!(m.status, 5);
    assert!(m.has_pos);
    assert!((m.lon - (-73_407_499)).abs() <= 2, "lon {}", m.lon);
    assert!((m.lat - 28_549_700).abs() <= 2, "lat {}", m.lat);
    assert_eq!((m.cog, m.heading, m.second), (510, 181, 15));
    // The bytes are the sentence's payload, and give the sentence back.
    let mut want = [0u8; 32];
    let n = from_armoured(PAYLOAD, 0, &mut want).unwrap();
    assert_eq!(r.bytes(), &want[..n]);
    let mut out = [0u8; 100];
    let k = to_nmea(r.bytes(), b'B', 0, &mut out).unwrap();
    assert_eq!(
        core::str::from_utf8(&out[..k]).unwrap().trim_end(),
        SENTENCE
    );
}

/// The other tests' air maker (tests/common) sends the same bits as the
/// standard for this message, so its bursts test the same order.
#[test]
fn test_air_maker_follows_the_standard() {
    let mut msg = [0u8; 32];
    let n = from_armoured(PAYLOAD, 0, &mut msg).unwrap();
    let bits = common::air_bits(&msg[..n]);
    assert_eq!(bits.len(), NBITS);
    let mut level = 1u8;
    for (i, &b) in bits.iter().enumerate() {
        if b == 0 {
            level ^= 1;
        }
        let byte = u8::from_str_radix(&LEVELS[i / 8 * 2..i / 8 * 2 + 2], 16).unwrap();
        assert_eq!(level, (byte >> (7 - i % 8)) & 1, "air bit {i}");
    }
}
