#![allow(clippy::unwrap_used, clippy::indexing_slicing)]
//! Ed25519 and SHA-512 against RFC 8032's test vectors, FIPS 180-4's
//! examples, and vectors made by independent implementations (Python's
//! `cryptography` and `hashlib`, tests/vectors.txt).

use update::ed25519::{public_key, reduce, sign, verify, L};
use update::sha512::{sha512, Sha512};

fn hx(s: &str) -> Vec<u8> {
    if s == "-" {
        return Vec::new();
    }
    (0..s.len())
        .step_by(2)
        .map(|i| u8::from_str_radix(&s[i..i + 2], 16).unwrap())
        .collect()
}

fn a32(s: &str) -> [u8; 32] {
    hx(s).try_into().unwrap()
}

fn a64(s: &str) -> [u8; 64] {
    hx(s).try_into().unwrap()
}

/// RFC 8032 section 7.1, TEST 1, 2 and 3.
const RFC: [(&str, &str, &str, &str); 3] = [
    (
        "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
        "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a",
        "-",
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
    ),
    (
        "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
        "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c",
        "72",
        "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00",
    ),
    (
        "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
        "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025",
        "af82",
        "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a",
    ),
];

fn vectors() -> Vec<Vec<String>> {
    include_str!("vectors.txt")
        .lines()
        .filter(|l| !l.starts_with('#') && !l.is_empty())
        .map(|l| l.split(' ').map(str::to_string).collect())
        .collect()
}

#[test]
fn rfc8032_vectors() {
    for (sk, pk, m, sig) in RFC {
        let (sk, pk, sig, m) = (a32(sk), a32(pk), a64(sig), hx(m));
        assert_eq!(public_key(&sk).unwrap(), pk);
        assert_eq!(sign(&sk, &m).unwrap(), sig);
        assert!(verify(&pk, &m, &sig));
    }
}

#[test]
fn independent_ed25519_vectors() {
    let mut n = 0;
    for v in vectors().iter().filter(|v| v[0] == "ed") {
        let (sk, pk, m, sig) = (a32(&v[1]), a32(&v[2]), hx(&v[3]), a64(&v[4]));
        assert_eq!(public_key(&sk).unwrap(), pk, "public key {n}");
        assert_eq!(sign(&sk, &m).unwrap(), sig, "signature {n}");
        assert!(verify(&pk, &m, &sig), "verify {n}");
        n += 1;
    }
    assert!(n >= 20);
}

#[test]
fn fips180_sha512_examples() {
    assert_eq!(
        sha512(&[b"abc"]).to_vec(),
        hx("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f")
    );
    assert_eq!(
        sha512(&[b"abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu"]).to_vec(),
        hx("8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909")
    );
}

#[test]
fn independent_sha512_vectors_any_split() {
    for v in vectors().iter().filter(|v| v[0] == "sha") {
        let m = hx(&v[1]);
        let want = hx(&v[2]);
        assert_eq!(sha512(&[&m]).to_vec(), want);
        // Fed in pieces of every size gives the same.
        for step in [1, 7, 127, 128, 129] {
            let mut h = Sha512::new();
            for c in m.chunks(step) {
                h.update(c);
            }
            assert_eq!(h.finish().to_vec(), want);
        }
    }
}

#[test]
fn any_flipped_bit_is_refused() {
    let (_, pk, m, sig) = RFC[2];
    let (pk, m, sig) = (a32(pk), hx(m), a64(sig));
    for bit in 0..512 {
        let mut s = sig;
        s[bit / 8] ^= 1 << (bit % 8);
        assert!(!verify(&pk, &m, &s), "signature bit {bit}");
    }
    for bit in 0..256 {
        let mut p = pk;
        p[bit / 8] ^= 1 << (bit % 8);
        assert!(!verify(&p, &m, &sig), "key bit {bit}");
    }
    for bit in 0..16 {
        let mut mm = m.clone();
        mm[bit / 8] ^= 1 << (bit % 8);
        assert!(!verify(&pk, &mm, &sig), "message bit {bit}");
    }
    let mut longer = m.clone();
    longer.push(0);
    assert!(!verify(&pk, &longer, &sig));
    // Another key's signature over the same message.
    let other = sign(&a32(RFC[0].0), &m).unwrap();
    assert!(!verify(&pk, &m, &other));
}

/// S + L would pass the group equation; RFC 8032 requires S < L.
#[test]
fn non_canonical_s_is_refused() {
    let (_, pk, m, sig) = RFC[1];
    let (pk, m, sig) = (a32(pk), hx(m), a64(sig));
    let mut s = sig;
    let mut carry = 0u16;
    for i in 0..32 {
        let v = u16::from(s[32 + i]) + u16::from(L[i]) + carry;
        s[32 + i] = (v & 0xff) as u8;
        carry = v >> 8;
    }
    assert_eq!(carry, 0);
    assert!(!verify(&pk, &m, &s));
    // S = L exactly.
    let mut s2 = sig;
    s2[32..].copy_from_slice(&L);
    assert!(!verify(&pk, &m, &s2));
}

/// A public key whose y is p or above (not canonical) is refused.
#[test]
fn non_canonical_key_is_refused() {
    // y = p = 2^255 - 19
    let mut y = [0xffu8; 32];
    y[0] = 0xed;
    y[31] = 0x7f;
    let (_, _, m, sig) = RFC[0];
    assert!(!verify(&y, &hx(m), &a64(sig)));
    // y = p + 1, which would read as 1 (a point of small order) mod p.
    y[0] = 0xee;
    assert!(!verify(&y, &hx(m), &a64(sig)));
    // All zero and all ones.
    assert!(!verify(&[0u8; 32], &hx(m), &a64(sig)));
    assert!(!verify(&[0xffu8; 32], &hx(m), &a64(sig)));
}

#[test]
fn reduce_mod_l() {
    assert_eq!(reduce(&L), [0u8; 32]);
    let mut l1 = L;
    l1[0] += 1;
    let mut one = [0u8; 32];
    one[0] = 1;
    assert_eq!(reduce(&l1), one);
    // (2^512 - 1) mod L, worked out with Python's integers.
    assert_eq!(
        reduce(&[0xffu8; 64]),
        a32("000f9c44e31106a447938568a71b0ed065bef517d273ecce3d9a307c1b419903")
    );
}
