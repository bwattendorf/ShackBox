//! Tests for the FEC core: GF(64) field laws, Reed-Solomon encode and
//! errors-and-erasures decode, CRC-12, and the scrambler.

use p25p2::{crc, gf64, rs, scramble};

// --- GF(64) ---

#[test]
fn gf_field_laws() {
    // Every non-zero element has a multiplicative inverse, and 1 is the
    // identity.
    for a in 1u8..64 {
        assert_eq!(gf64::mul(a, gf64::inv(a)), 1, "inverse of {a}");
        assert_eq!(gf64::mul(a, 1), a);
        assert_eq!(gf64::mul(1, a), a);
    }
    assert_eq!(gf64::mul(0, 5), 0);
    // alpha has full order 63 (primitive).
    let mut v = 1u8;
    for i in 0..63 {
        assert_eq!(gf64::exp(i), v);
        if i > 0 {
            assert_ne!(v, 1, "alpha^{i} returned to 1 early");
        }
        v = gf64::mul(v, 2);
    }
    assert_eq!(v, 1, "alpha^63 should wrap to 1");
    // Distributivity on a sample.
    let (a, b, c) = (13u8, 27u8, 42u8);
    assert_eq!(
        gf64::mul(a, gf64::add(b, c)),
        gf64::add(gf64::mul(a, b), gf64::mul(a, c))
    );
    // div is the inverse of mul.
    assert_eq!(gf64::div(gf64::mul(a, b), b), a);
}

// --- a small deterministic PRNG so the tests are repeatable ---

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        // xorshift64
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        x
    }
    fn sym(&mut self) -> u8 {
        (self.next() % 64) as u8
    }
    fn below(&mut self, n: usize) -> usize {
        (self.next() % n as u64) as usize
    }
}

/// Build a full 63-symbol systematic codeword from `k` data symbols placed
/// in the high positions (x^28..), parity in x^0..x^27.
fn make_codeword(data: &[u8]) -> [u8; rs::N] {
    let par = rs::encode_parity(data);
    let mut c = [0u8; rs::N];
    let k = data.len();
    for (m, &d) in data.iter().enumerate() {
        // data[0] is most significant -> highest used power.
        c[28 + (k - 1 - m)] = d;
    }
    c[..rs::NROOTS].copy_from_slice(&par);
    c
}

#[test]
fn rs_clean_roundtrip() {
    let mut rng = Rng(0x1234_5678_9abc_def0);
    for _ in 0..200 {
        let k = 1 + rng.below(35);
        let data: Vec<u8> = (0..k).map(|_| rng.sym()).collect();
        let mut c = make_codeword(&data);
        let n = rs::decode(&mut c, &[]).expect("clean decode");
        assert_eq!(n, 0, "clean codeword needed no correction");
    }
}

#[test]
fn rs_corrects_errors_up_to_capacity() {
    // Up to 14 symbol errors (2t = 28) must be corrected.
    let mut rng = Rng(0xdead_beef_0bad_f00d);
    for _ in 0..300 {
        let k = 16;
        let data: Vec<u8> = (0..k).map(|_| rng.sym()).collect();
        let good = make_codeword(&data);
        let e = 1 + rng.below(14); // 1..=14 errors
        let mut c = good;
        let mut used = [false; rs::N];
        let mut placed = 0;
        while placed < e {
            let p = rng.below(rs::N);
            if used[p] {
                continue;
            }
            used[p] = true;
            let mut d = rng.sym();
            if d == 0 {
                d = 1;
            }
            c[p] = gf64::add(c[p], d);
            placed += 1;
        }
        let n = rs::decode(&mut c, &[]).unwrap_or_else(|| panic!("decode failed with {e} errors"));
        assert_eq!(c, good, "codeword not recovered with {e} errors");
        assert_eq!(n, e, "wrong correction count");
    }
}

#[test]
fn rs_corrects_errors_and_erasures() {
    // 2e + f <= 28 must be correctable.
    let mut rng = Rng(0x0123_4567_89ab_cdef);
    for _ in 0..400 {
        let k = 16;
        let data: Vec<u8> = (0..k).map(|_| rng.sym()).collect();
        let good = make_codeword(&data);
        let f = rng.below(15); // 0..=14 erasures
        let max_e = (28 - f) / 2;
        let e = if max_e == 0 { 0 } else { rng.below(max_e + 1) };
        let mut c = good;
        let mut used = [false; rs::N];
        let mut erasures = Vec::new();
        for _ in 0..f {
            loop {
                let p = rng.below(rs::N);
                if !used[p] {
                    used[p] = true;
                    erasures.push(p);
                    c[p] = rng.sym(); // unknown garbage at an erasure
                    break;
                }
            }
        }
        let mut placed = 0;
        while placed < e {
            let p = rng.below(rs::N);
            if used[p] {
                continue;
            }
            used[p] = true;
            let mut d = rng.sym();
            if d == 0 {
                d = 1;
            }
            c[p] = gf64::add(c[p], d);
            placed += 1;
        }
        let r = rs::decode(&mut c, &erasures);
        assert!(r.is_some(), "decode failed with e={e} f={f}");
        assert_eq!(c, good, "not recovered with e={e} f={f}");
    }
}

#[test]
fn rs_reports_failure_beyond_capacity() {
    // Far too many errors: the decoder must say None rather than return a
    // wrong "corrected" codeword. (It may rarely alias to a valid codeword;
    // we assert it never returns a DIFFERENT wrong codeword claiming success
    // with a plausible count, by requiring either None or the true one.)
    let mut rng = Rng(0xfeed_face_cafe_babe);
    let mut saw_failure = false;
    for _ in 0..200 {
        let data: Vec<u8> = (0..16).map(|_| rng.sym()).collect();
        let good = make_codeword(&data);
        let mut c = good;
        // 20 errors > 14 capacity
        let mut used = [false; rs::N];
        let mut placed = 0;
        while placed < 20 {
            let p = rng.below(rs::N);
            if used[p] {
                continue;
            }
            used[p] = true;
            let mut d = rng.sym();
            if d == 0 {
                d = 1;
            }
            c[p] = gf64::add(c[p], d);
            placed += 1;
        }
        match rs::decode(&mut c, &[]) {
            None => saw_failure = true,
            Some(_) => assert_eq!(
                c, good,
                "decoder claimed success but produced a wrong codeword"
            ),
        }
    }
    assert!(
        saw_failure,
        "expected some uncorrectable cases to report None"
    );
}

// --- CRC-12 ---

#[test]
fn crc_detects_changes_and_self_checks() {
    let mut rng = Rng(0xabcd_1234_0000_1111);
    for _ in 0..200 {
        let n = 24 + rng.below(160);
        let mut bits: Vec<u8> = (0..n).map(|_| (rng.next() & 1) as u8).collect();
        let c = crc::crc12(&bits);
        // append the 12-bit CRC, MSB first
        let mut framed = bits.clone();
        for i in (0..12).rev() {
            framed.push(((c >> i) & 1) as u8);
        }
        assert!(crc::check(&framed), "self check should pass");
        // flip one payload bit -> check must fail
        let p = rng.below(n);
        framed[p] ^= 1;
        assert!(!crc::check(&framed), "a single-bit change should be caught");
        let _ = &mut bits;
    }
    // CRC-12 of the empty message is the inverted zero register = 0xFFF.
    assert_eq!(crc::crc12(&[]), 0x0FFF);
}

// --- scrambler ---

#[test]
fn scrambler_is_its_own_inverse_and_restarts() {
    let mut s = scramble::Scrambler::new(0xABCDE, 0x123, 0x2F7);
    let mut a = [0u8; scramble::BURST_SCRAMBLE_BITS];
    for (i, x) in a.iter_mut().enumerate() {
        *x = (i % 3 == 0) as u8;
    }
    let orig = a;
    // scramble then descramble with a fresh, equally-seeded scrambler.
    s.apply(&mut a);
    assert_ne!(a, orig, "scrambler should change the data");
    let mut s2 = scramble::Scrambler::new(0xABCDE, 0x123, 0x2F7);
    s2.apply(&mut a);
    assert_eq!(a, orig, "descramble should restore the data");

    // restart() returns to the same sequence.
    let mut s3 = scramble::Scrambler::new(1, 2, 3);
    let first: Vec<u8> = (0..50).map(|_| s3.next_bit()).collect();
    s3.restart();
    let again: Vec<u8> = (0..50).map(|_| s3.next_bit()).collect();
    assert_eq!(first, again);

    // The all-zero seed must not produce an all-zero (dead) stream.
    let mut sz = scramble::Scrambler::new(0, 0, 0);
    let any = (0..100).any(|_| sz.next_bit() == 1);
    assert!(
        any,
        "all-zero seed must become all-ones, not a dead register"
    );
}
