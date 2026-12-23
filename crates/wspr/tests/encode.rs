//! Known answers and round trips for the WSPR encoder.
use wspr::{encode, pack, symbols, unpack, Error, SYMBOLS};

/// AJ4VD EL89 3 dBm: packed message bytes and 162 symbols as published in
/// the README of the MIT-licensed WsprSharp (used as data to check against).
const AJ4VD: &str = "\
1 3 2 0 2 2 2 2 3 0 2 0 3 1 3 2 0 0 1 2 2 3 0 1 1 3 3 0 0 0 2 0 2 \
0 1 0 0 3 0 3 0 2 0 0 0 2 1 2 1 3 2 2 3 3 2 1 2 0 2 3 1 0 1 2 2 0 \
2 1 1 0 1 0 1 0 1 0 1 2 2 1 0 2 1 2 1 3 0 0 0 3 1 2 3 0 1 0 2 2 1 \
0 2 0 2 2 1 2 0 3 2 2 3 1 1 2 3 3 2 0 1 3 2 1 0 2 2 3 1 3 0 0 2 0 \
2 1 0 3 2 0 1 3 0 2 2 0 2 0 2 3 1 2 3 0 1 3 0 2 2 3 3 0 0 0";

#[test]
fn known_symbols() {
    let want: Vec<u8> = AJ4VD
        .split_whitespace()
        .map(|s| s.parse().unwrap())
        .collect();
    assert_eq!(want.len(), SYMBOLS);
    assert_eq!(symbols("AJ4VD", "EL89", 3).unwrap().to_vec(), want);
}

#[test]
fn known_message_bytes() {
    // The 50 message bits as bytes: 71 59 134 235 146 112 192 (the last is
    // 2 bits and 6 zero bits).
    let p = pack("AJ4VD", "EL89", 3).unwrap();
    let mut bits: u64 = ((p.call as u64) << 22) | p.grid_power as u64; // 50 bits
    bits <<= 6; // pad to 56
    let bytes: Vec<u8> = (0..7).map(|i| (bits >> (48 - 8 * i)) as u8).collect();
    assert_eq!(bytes, [71, 59, 134, 235, 146, 112, 192]);
}

#[test]
fn round_trip() {
    for (c, g, p) in [
        ("W1BAW", "FN43", 23),
        ("K1JT", "FN20", 30),
        ("G4JNT", "IO91", 0),
        ("KA1ABC", "FN42", 37),
        ("3DA0XYZ", "KG33", 10),
    ] {
        match pack(c, g, p) {
            Ok(x) => {
                let m = unpack(x).unwrap();
                assert_eq!((m.call(), m.grid(), m.dbm), (c, g, p));
            }
            Err(e) => assert_eq!((c, e), ("3DA0XYZ", Error::BadCall)),
        }
    }
}

#[test]
fn rejects_bad_input() {
    assert_eq!(pack("", "FN43", 23), Err(Error::BadCall));
    assert_eq!(pack("TOOLONG1", "FN43", 23), Err(Error::BadCall));
    assert_eq!(pack("ABCDEF", "FN43", 23), Err(Error::BadCall));
    assert_eq!(pack("W1BAW", "SN43", 23), Err(Error::BadGrid));
    assert_eq!(pack("W1BAW", "FN4", 23), Err(Error::BadGrid));
    assert_eq!(pack("W1BAW", "FN43", 22), Err(Error::BadPower));
    assert_eq!(pack("W1BAW", "FN43", 63), Err(Error::BadPower));
}

#[test]
fn symbols_are_two_bit_and_sync_is_low_bit() {
    let s = encode(pack("W1BAW", "FN43", 23).unwrap());
    for (i, &v) in s.iter().enumerate() {
        assert!(v < 4);
        assert_eq!(v & 1, wspr::SYNC[i]);
    }
}

#[test]
fn timing_constants() {
    assert_eq!(wspr::tone_offset_mhz(0), 0);
    assert_eq!(wspr::tone_offset_mhz(1), 1465);
    assert_eq!(wspr::tone_offset_mhz(3), 4395);
    // 162 symbols of 8192 samples at 12 kHz.
    assert_eq!(wspr::DURATION_MS as u64, 162u64 * 8192 * 1000 / 12_000);
    assert_eq!(wspr::SYMBOL_US as u64, 8192u64 * 1_000_000 / 12_000 + 1);
}
