//! The spot request body: fields checked, JSON as SOTA's reflector shows.
use sotaspot::spot::{write_mhz, SpotError, SpotRequest, BODY_MAX};
use sotaspot::text::Out;

fn mhz(hz: u64) -> String {
    let mut b = [0u8; 32];
    let mut o = Out::new(&mut b);
    write_mhz(&mut o, hz);
    let n = o.done().unwrap();
    String::from_utf8(b[..n].to_vec()).unwrap()
}

#[test]
fn frequency_text() {
    assert_eq!(mhz(14_062_000), "14.062");
    assert_eq!(mhz(145_500_000), "145.500");
    assert_eq!(mhz(7_032_500), "7.0325");
    assert_eq!(mhz(10_118_050), "10.11805");
    assert_eq!(mhz(28_000_001), "28.000001");
    assert_eq!(mhz(1_296_200_000), "1296.200");
    // Read back by the list reader's parser: the same Hz.
    for hz in [
        100_000,
        1_840_000,
        7_032_500,
        14_313_000,
        145_500_000,
        10_368_100_000,
        123_456_789,
    ] {
        assert_eq!(sotaspot::list::parse_mhz(mhz(hz).as_bytes()), Some(hz));
    }
}

#[test]
fn body_has_exactly_the_documented_fields() {
    let s = SpotRequest::new(
        b"w1baw/p",
        b"w1/ha-001",
        14_062_000,
        b"cw",
        b"QRV now \"5W\"",
        b"W1BAW",
    )
    .unwrap();
    let mut b = [0u8; 256];
    let n = s.write_body(&mut b).unwrap();
    let body = std::str::from_utf8(&b[..n]).unwrap();
    assert_eq!(
        body,
        r#"{"id":0,"activatorCallsign":"W1BAW/P","associationCode":"W1","summitCode":"HA-001","frequency":"14.062","mode":"CW","comments":"QRV now \"5W\"","posterCallsign":"W1BAW"}"#
    );
}

#[test]
fn worst_case_body_fits_body_max() {
    let c = "W1BAW/P/QRP12AB";
    let comment = "\"\\".repeat(31) + "x";
    let s = SpotRequest::new(
        c.as_bytes(),
        b"ZZZZ/AB-999",
        299_999_999_999,
        b"ABCDEFG",
        comment.as_bytes(),
        c.as_bytes(),
    )
    .expect("worst case spot");
    let mut b = [0u8; BODY_MAX];
    let n = s.write_body(&mut b).unwrap();
    assert!(n > BODY_MAX - 40, "the bound is close, not loose: {n}");
    // One byte short is refused, not cut.
    let mut small = vec![0u8; n - 1];
    assert_eq!(s.write_body(&mut small), Err(SpotError::TooSmall));
}

#[test]
fn bad_fields_refused() {
    let ok = |a: &[u8], r: &[u8], f: u64, m: &[u8], c: &[u8], p: &[u8]| {
        SpotRequest::new(a, r, f, m, c, p)
    };
    assert_eq!(
        ok(b"WB", b"W1/HA-001", 14_000_000, b"CW", b"", b"W1BAW"),
        Err(SpotError::BadActivator)
    );
    assert_eq!(
        ok(b"W1BAW", b"W1/HA-001", 14_000_000, b"CW", b"", b"N0 CALL"),
        Err(SpotError::BadPoster)
    );
    assert_eq!(
        ok(b"/W1BAW", b"W1/HA-001", 14_000_000, b"CW", b"", b"W1BAW"),
        Err(SpotError::BadActivator)
    );
    assert_eq!(
        ok(b"W1BAW", b"W1/HA-000", 14_000_000, b"CW", b"", b"W1BAW").map_err(SpotError::code),
        Err(-6)
    );
    assert_eq!(
        ok(b"W1BAW", b"W1/HA-001", 99_999, b"CW", b"", b"W1BAW"),
        Err(SpotError::BadFrequency)
    );
    assert_eq!(
        ok(
            b"W1BAW",
            b"W1/HA-001",
            300_000_000_001,
            b"CW",
            b"",
            b"W1BAW"
        ),
        Err(SpotError::BadFrequency)
    );
    assert_eq!(
        ok(b"W1BAW", b"W1/HA-001", 14_000_000, b"", b"", b"W1BAW"),
        Err(SpotError::BadMode)
    );
    assert_eq!(
        ok(b"W1BAW", b"W1/HA-001", 14_000_000, b"C W", b"", b"W1BAW"),
        Err(SpotError::BadMode)
    );
    assert_eq!(
        ok(
            b"W1BAW",
            b"W1/HA-001",
            14_000_000,
            b"CWCWCWCW",
            b"",
            b"W1BAW"
        ),
        Err(SpotError::BadMode)
    );
    assert_eq!(
        ok(
            b"W1BAW",
            b"W1/HA-001",
            14_000_000,
            b"CW",
            "x".repeat(64).as_bytes(),
            b"W1BAW"
        ),
        Err(SpotError::BadComment)
    );
    assert_eq!(
        ok(
            b"W1BAW",
            b"W1/HA-001",
            14_000_000,
            b"CW",
            b"line\nbreak",
            b"W1BAW"
        ),
        Err(SpotError::BadComment)
    );
    assert!(ok(
        b"W1BAW",
        b"W1/HA-001",
        14_000_000,
        b"FT8",
        "x".repeat(63).as_bytes(),
        b"W1BAW"
    )
    .is_ok());
}
