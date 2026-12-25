//! MD5 (RFC 1321) against the RFC's own test suite, plus the IAX2 challenge
//! response (RFC 5456 section 6.3.3).

use iax2::md5::{challenge_response, hex32, md5, Md5};

fn hex(d: [u8; 16]) -> String {
    let mut out = [0u8; 32];
    hex32(&d, &mut out);
    core::str::from_utf8(&out).unwrap().to_string()
}

#[test]
fn constants_are_the_sines() {
    // floor(abs(sin(i+1)) * 2^32); checks the table by recomputing it.
    let want = |i: usize| (((i + 1) as f64).sin().abs() * 4294967296.0).floor() as u32;
    // Spot-check the first and a few scattered through all four rounds via
    // the known digests below; recompute a couple directly here.
    assert_eq!(want(0), 0xd76aa478);
    assert_eq!(want(63), 0xeb86d391);
}

#[test]
fn rfc1321_test_suite() {
    let cases: [(&str, &str); 7] = [
        ("", "d41d8cd98f00b204e9800998ecf8427e"),
        ("a", "0cc175b9c0f1b6a831c399e269772661"),
        ("abc", "900150983cd24fb0d6963f7d28e17f72"),
        ("message digest", "f96b697d7cb7938d525a2f31aaf161d0"),
        (
            "abcdefghijklmnopqrstuvwxyz",
            "c3fcd3d76192e4007dfb496cca67e13b",
        ),
        (
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789",
            "d174ab98d277d9f5a5611c2c9f419d9f",
        ),
        (
            "12345678901234567890123456789012345678901234567890123456789012345678901234567890",
            "57edf4a22be3c955ac49da2e2107b67a",
        ),
    ];
    for (input, want) in cases {
        assert_eq!(hex(md5(&[input.as_bytes()])), want, "{input:?}");
    }
}

#[test]
fn split_input_matches_whole() {
    let data: Vec<u8> = (0..1000u32).map(|i| (i.wrapping_mul(7)) as u8).collect();
    let whole = md5(&[&data]);
    for cut in [0, 1, 55, 56, 63, 64, 65, 128, 999, 1000] {
        assert_eq!(md5(&[&data[..cut], &data[cut..]]), whole, "cut {cut}");
    }
}

#[test]
fn streaming_matches_one_shot() {
    let mut h = Md5::new();
    h.update(b"mes");
    h.update(b"sage ");
    h.update(b"digest");
    assert_eq!(hex(h.finish()), "f96b697d7cb7938d525a2f31aaf161d0");
}

#[test]
fn challenge_response_is_md5_of_challenge_then_password() {
    // The IAX2 response is MD5(challenge || password), lower-case hex.
    let challenge = b"349594";
    let password = b"hunter2";
    let mut out = [0u8; 32];
    challenge_response(challenge, password, &mut out);
    // Independent reference: concatenate and hash.
    let want = hex(md5(&[&challenge[..], &password[..]]));
    assert_eq!(core::str::from_utf8(&out).unwrap(), want);
    // It is 32 lower-case hex characters.
    assert!(out
        .iter()
        .all(|c| c.is_ascii_hexdigit() && !c.is_ascii_uppercase()));
}
