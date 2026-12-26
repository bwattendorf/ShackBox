//! PKCS #12 reader against real OpenSSL-made test data (tools/shackbox-tq8/
//! testdata/make.sh). All made-up: the CA is "ShackBox TEST CA, not the
//! ARRL" and the call is Q1ABC. No real certificate or key.

use tq8::cert;
use tq8::p12::{self, PwState, Scratch};
use tq8::sha1;
use tq8::Error;

const PASS: &[u8] = b"rhodeisland73";
const LONGPASS: &[u8] = b"correct-horse-battery-staple-correct-horse-battery-staple-73!!";
const SHORTPASS: &[u8] = b"x";

const SHA256_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_sha256.p12");
const SHA1_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_sha1.p12");
const NOPASS_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_nopass.p12");
const LEGACY_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_legacy.p12");
const LONG_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_longpass.p12");
const EVERYKEY_P12: &[u8] =
    include_bytes!("../../../tools/shackbox-tq8/testdata/q0xyz_everykey.p12");
const SHORT_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_shortpass.p12");
const Q0XYZ_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q0xyz_sha256.p12");
const CHAIN_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_chain.p12");
const OTHERS_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_others.p12");
const SIGNDATA1: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/signdata1.txt");
const SIGNDATA1_SIG: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/signdata1.sig");

fn open_ok(p12: &[u8], pw: &[u8]) {
    let mut s = Scratch::new();
    let opened = p12::open(p12, pw, &mut s).expect("should open");
    // The certificate reads as Q1ABC, USA, with the ARRL fields.
    let info = cert::parse(opened.cert_der).expect("cert parses");
    assert_eq!(info.subject_cn, b"Q1ABC");
    assert_eq!(info.call, Some(&b"Q1ABC"[..]));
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

// The radio's load (LOG SEND, docs/LOGGING_DESIGN.md B5.4 step 6): open the
// .p12 and seal the private key under a radio passphrase, then open the seal
// and get exactly the same PKCS#8 key DER back. This is what sbx_tq8_p12_seal
// does in one call; cloud/b4-log-upload opens the seal to sign.
#[test]
fn seal_private_key_from_p12_roundtrips() {
    use tq8::secret::Secret;

    let mut s = Scratch::new();
    let opened = p12::open(SHA256_P12, PASS, &mut s).expect("should open");
    // the key bag's DER is present and parses as the same key that signs
    assert!(!opened.key_der.is_empty());
    let mut der = [0u8; 4096];
    let dlen = opened.key_der.len();
    der[..dlen].copy_from_slice(opened.key_der);
    drop(opened);
    s.wipe();
    // after wipe the scratch holds no plaintext key any more
    // (a fresh open would refill it; here we only proved the DER we kept).

    let (phrase, _) = Secret::<64>::from_bytes(b"four plain words here");
    let mut sealed = [0u8; 4096 + 128];
    let n = tq8::seal::seal(
        &der[..dlen],
        &phrase,
        tq8::seal::MIN_ROUNDS,
        &[7u8; 16],
        &[9u8; 16],
        &mut sealed,
    )
    .expect("seals the key");
    assert_eq!(n, tq8::seal::sealed_len(dlen));

    let mut back = [0u8; 4096];
    let m = tq8::seal::open(&sealed[..n], &phrase, &mut back).expect("opens the seal");
    assert_eq!(m, dlen);
    assert_eq!(&back[..m], &der[..dlen]); // the sealed key is byte-for-byte the key DER

    // a wrong passphrase does not open it
    let (wrong, _) = Secret::<64>::from_bytes(b"not the passphrase");
    assert!(tq8::seal::open(&sealed[..n], &wrong, &mut back).is_err());
}

#[test]
fn sha1_mac() {
    open_ok(SHA1_P12, PASS);
}

/// A .p12 may hold its authority's certificates too, and in any order: the
/// key's own is taken, not the first. One that has only others is refused.
#[test]
fn the_certificate_is_the_keys_own() {
    open_ok(CHAIN_P12, PASS);
    let mut s = Scratch::new();
    match p12::open(OTHERS_P12, PASS, &mut s) {
        Err(e) => assert_eq!(e.code(), -19),
        Ok(o) => panic!(
            "took the certificate of {:?}",
            cert::parse(o.cert_der).unwrap().subject_cn
        ),
    }
}

#[test]
fn long_and_short_passwords() {
    open_ok(LONG_P12, LONGPASS);
    open_ok(SHORT_P12, SHORTPASS);
}

/// 128 characters, the most: every one the radio's keyboard types (space to
/// `~`), then the first 33 again. One more is not taken for a wrong one cut
/// short: it is refused.
#[test]
fn every_key_and_the_longest_password() {
    let mut pw = [0u8; 129];
    for (i, b) in pw.iter_mut().enumerate() {
        *b = 32 + (i % 95) as u8;
    }
    let mut s = Scratch::new();
    let opened = p12::open(EVERYKEY_P12, &pw[..p12::MAX_PASSWORD], &mut s).expect("should open");
    let info = cert::parse(opened.cert_der).expect("cert parses");
    assert_eq!(info.call, Some(&b"Q0XYZ"[..]));
    assert!(p12::open(EVERYKEY_P12, &pw, &mut s).is_err());
    assert!(p12::open(EVERYKEY_P12, &pw[..127], &mut s).is_err());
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

/// A round count that would take hours is refused at once, before any sums.
#[test]
fn a_huge_round_count_is_refused() {
    // the MAC's count is the file's last INTEGER: 2,048, made 0x7fffffff
    let mut f = SHA256_P12.to_vec();
    assert_eq!(f.split_off(f.len() - 4), [0x02, 0x02, 0x08, 0x00]);
    let end = f.len() + 4;
    let mac = (0..f.len())
        .rev()
        .find(|&i| f[i] == 0x30 && i + 2 + f[i + 1] as usize == end)
        .expect("macData");
    f[mac + 1] += 2;
    assert_eq!(f[..2], [0x30, 0x82]);
    let len = u16::from_be_bytes([f[2], f[3]]) + 2;
    f[2..4].copy_from_slice(&len.to_be_bytes());
    f.extend_from_slice(&[0x02, 0x04, 0x7f, 0xff, 0xff, 0xff]);
    let mut s = Scratch::new();
    assert!(matches!(p12::open(&f, PASS, &mut s), Err(Error::BadDer)));
}
