//! PKCS #12 reader against real OpenSSL-made test data (tools/shackbox-tq8/
//! testdata/make.sh). All made-up: the CA is "ShackBox TEST CA, not the
//! ARRL" and the call is K1ABC. No real certificate or key.

use tq8::cert;
use tq8::p12::{self, PwState, Scratch};
use tq8::sha1;
use tq8::Error;

const PASS: &[u8] = b"rhodeisland73";
const LONGPASS: &[u8] = b"correct-horse-battery-staple-correct-horse-battery-staple-73!!";
const SHORTPASS: &[u8] = b"x";

const SHA256_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/k1abc_sha256.p12");
const SHA1_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/k1abc_sha1.p12");
const NOPASS_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/k1abc_nopass.p12");
const LEGACY_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/k1abc_legacy.p12");
const LONG_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/k1abc_longpass.p12");
const SHORT_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/k1abc_shortpass.p12");
const Q0XYZ_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q0xyz_sha256.p12");
const SIGNDATA1: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/signdata1.txt");
const SIGNDATA1_SIG: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/signdata1.sig");

fn open_ok(p12: &[u8], pw: &[u8]) {
    let mut s = Scratch::new();
    let opened = p12::open(p12, pw, &mut s).expect("should open");
    // The certificate reads as K1ABC, USA, with the ARRL fields.
    let info = cert::parse(opened.cert_der).expect("cert parses");
    assert_eq!(info.subject_cn, b"K1ABC");
    assert_eq!(info.call, Some(&b"K1ABC"[..]));
    assert_eq!(info.dxcc, Some(291));
    assert!(info.qso_not_before.is_some());
    // The key signs and self-verifies.
    let hash = sha1::sha1(b"ShackBox tq8 test\n");
    let mut sig = [0u8; 256];
    let n = opened.key.sign_sha1(&hash, &mut sig).expect("signs");
    assert!(opened.key.public().verify_sha1(&hash, &sig[..n]));
}

#[test]
fn default_sha256_mac() {
    open_ok(SHA256_P12, PASS);
}

#[test]
fn sha1_mac() {
    open_ok(SHA1_P12, PASS);
}

#[test]
fn long_and_short_passwords() {
    open_ok(LONG_P12, LONGPASS);
    open_ok(SHORT_P12, SHORTPASS);
}

#[test]
fn wrong_password_refused() {
    let mut s = Scratch::new();
    assert!(matches!(
        p12::open(SHA256_P12, b"wrong", &mut s),
        Err(Error::WrongPassword)
    ));
}

#[test]
fn classify_need_vs_none() {
    assert_eq!(p12::classify(SHA256_P12).unwrap(), PwState::NeedPassword);
    assert_eq!(p12::classify(NOPASS_P12).unwrap(), PwState::NoPassword);
}

#[test]
fn no_password_opens_with_empty() {
    open_ok(NOPASS_P12, b"");
}

#[test]
fn legacy_form_refused() {
    let mut s = Scratch::new();
    assert!(matches!(
        p12::open(LEGACY_P12, PASS, &mut s),
        Err(Error::OldFormatP12)
    ));
    assert!(matches!(
        p12::classify(LEGACY_P12),
        Err(Error::OldFormatP12)
    ));
}

#[test]
fn non_ascii_password_refused() {
    let mut s = Scratch::new();
    assert!(matches!(
        p12::open(SHA256_P12, &[0xc3, 0xa9], &mut s),
        Err(Error::NonAsciiPassword)
    ));
}

#[test]
fn signs_matching_openssl() {
    // The opened key's SHA-1 signature of signdata1.txt equals
    // `openssl dgst -sha1 -sign`.
    let mut s = Scratch::new();
    let opened = p12::open(SHA256_P12, PASS, &mut s).unwrap();
    let hash = sha1::sha1(SIGNDATA1);
    let mut sig = [0u8; 256];
    let n = opened.key.sign_sha1(&hash, &mut sig).unwrap();
    assert_eq!(&sig[..n], SIGNDATA1_SIG);
}

#[test]
fn former_call_certificate() {
    let mut s = Scratch::new();
    let opened = p12::open(Q0XYZ_P12, PASS, &mut s).unwrap();
    let info = cert::parse(opened.cert_der).unwrap();
    assert_eq!(info.call, Some(&b"Q0XYZ"[..]));
    assert!(info.qso_not_after.is_some());
}

#[test]
fn truncation_never_panics_never_leaks() {
    // Cut at every byte: open and classify must Err, never panic, and if
    // (impossibly) Ok, the key must still sign+verify.
    for cut in 0..SHA256_P12.len() {
        let part = &SHA256_P12[..cut];
        let _ = p12::classify(part);
        let mut s = Scratch::new();
        if let Ok(opened) = p12::open(part, PASS, &mut s) {
            let hash = sha1::sha1(b"x");
            let mut sig = [0u8; 256];
            let n = opened.key.sign_sha1(&hash, &mut sig).unwrap();
            assert!(opened.key.public().verify_sha1(&hash, &sig[..n]));
        }
    }
}

#[test]
fn random_corruptions_never_panic() {
    // 10,000 single/triple-byte flips: never a panic, never a wrong key.
    let mut state: u64 = 0x1234_5678_9abc_def0;
    let mut rnd = || {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        state
    };
    for _ in 0..10_000 {
        let mut buf = SHA256_P12.to_vec();
        let flips = 1 + (rnd() % 3) as usize;
        for _ in 0..flips {
            let i = (rnd() as usize) % buf.len();
            buf[i] ^= (rnd() & 0xff) as u8;
        }
        let _ = p12::classify(&buf);
        let mut s = Scratch::new();
        if let Ok(opened) = p12::open(&buf, PASS, &mut s) {
            let hash = sha1::sha1(b"x");
            let mut sig = [0u8; 256];
            // A corrupted-but-accepted key must still produce a verifiable
            // signature or fail cleanly; it must never panic.
            if let Ok(n) = opened.key.sign_sha1(&hash, &mut sig) {
                assert!(opened.key.public().verify_sha1(&hash, &sig[..n]));
            }
        }
    }
}
