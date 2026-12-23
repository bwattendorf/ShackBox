//! The token: headers for the request only, masked everywhere else, and
//! never kept by the queue. Tokens here are made up at run time.
use sotaspot::auth::{mask, token_ok, write_headers, AuthError};
use sotaspot::queue::{Failure, Outcome, Queue};
use sotaspot::spot::SpotRequest;

/// A made-up token, different every call, obviously not real.
fn fake_token(seed: u64) -> String {
    let mut x = seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1;
    let mut s = String::from("FAKE-TEST-TOKEN-");
    for _ in 0..40 {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        s.push(char::from(
            b"abcdefghijklmnopqrstuvwxyz0123456789"[(x % 36) as usize],
        ));
    }
    s
}

#[test]
fn headers_carry_token_twice() {
    let t = fake_token(1);
    let mut b = vec![0u8; 256];
    let n = write_headers(t.as_bytes(), &mut b).unwrap();
    let h = std::str::from_utf8(&b[..n]).unwrap();
    assert_eq!(h, format!("Authorization: Bearer {t}\r\nid_token: {t}\r\n"));
    assert_eq!(
        write_headers(t.as_bytes(), &mut b[..n - 1]),
        Err(AuthError::TooSmall)
    );
}

#[test]
fn tokens_that_could_change_the_request_are_refused() {
    let t = fake_token(2);
    for bad in [
        String::new(),
        format!("{t}\r\nX-Evil: 1"),
        format!("{t} x"),
        format!("{t}\u{e9}"),
        "x".repeat(4097),
    ] {
        assert!(!token_ok(bad.as_bytes()));
        assert_eq!(
            write_headers(bad.as_bytes(), &mut [0u8; 9000]),
            Err(AuthError::BadToken)
        );
    }
    assert!(token_ok("x".repeat(4096).as_bytes()));
}

#[test]
fn mask_shows_nothing_of_the_token() {
    for seed in 0..50 {
        let t = fake_token(seed);
        let mut b = [0u8; 16];
        let n = mask(t.as_bytes(), &mut b).unwrap();
        let m = std::str::from_utf8(&b[..n]).unwrap();
        assert_eq!(m, "********");
        assert!(!t.contains(m));
    }
    let mut b = [0u8; 16];
    let n = mask(b"", &mut b).unwrap();
    assert_eq!(&b[..n], b"(none)");
    assert_eq!(mask(b"x", &mut [0u8; 7]), Err(AuthError::TooSmall));
}

#[test]
fn nothing_the_queue_or_body_writes_holds_the_token() {
    let t = fake_token(3);
    let mut q: Queue<4> = Queue::default();
    let s = SpotRequest::new(b"W1BAW", b"W1/HA-001", 7_032_000, b"CW", b"", b"W1BAW").unwrap();
    let h = q.push(&s, 0).unwrap();
    let mut b = [0u8; 256];
    let n = q.get(h).unwrap().write_body(&mut b).unwrap();
    assert!(!std::str::from_utf8(&b[..n]).unwrap().contains(&t));
    assert!(!format!("{:?}", q.get(h)).contains("TOKEN"));
    assert!(matches!(
        q.failed(h, 1, Failure::Retry),
        Outcome::RetryAt(_)
    ));
}
