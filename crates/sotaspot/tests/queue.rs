//! The offline queue: order, back-off, give-up, expiry, full, stale
//! handles; every spot that is not sent comes back exactly once.
use sotaspot::queue::{Failure, Handle, Lost, Outcome, Policy, Queue};
use sotaspot::spot::SpotRequest;

fn spot(n: u16) -> SpotRequest {
    let r = format!("W1/ZZ-{n:03}");
    SpotRequest::new(b"W1BAW", r.as_bytes(), 14_062_000, b"CW", b"", b"W1BAW").unwrap()
}

#[test]
fn nothing_while_offline_then_oldest_first() {
    let mut q: Queue<4> = Queue::default();
    let a = q.push(&spot(1), 100).unwrap();
    let b = q.push(&spot(2), 101).unwrap();
    assert_eq!(q.next(102, false), None);
    assert_eq!(q.next(102, true), Some(a));
    assert!(q.sent(a));
    assert!(!q.sent(a), "a handle is spent once");
    assert_eq!(q.next(102, true), Some(b));
    assert!(q.sent(b));
    assert!(q.is_empty());
    assert_eq!(q.stats().sent, 2);
}

#[test]
fn back_off_doubles_to_the_cap_then_gives_up() {
    let p = Policy {
        first_retry_s: 30,
        max_retry_s: 100,
        max_tries: 4,
        max_age_s: 86_400,
    };
    let mut q: Queue<2> = Queue::new(p);
    let h = q.push(&spot(1), 0).unwrap();
    let mut now = 0;
    let mut waits = Vec::new();
    loop {
        assert_eq!(q.next(now, true), Some(h));
        match q.failed(h, now, Failure::Retry) {
            Outcome::RetryAt(t) => {
                waits.push(t - now);
                assert_eq!(q.next(t - 1, true), None, "not before its time");
                now = t;
            }
            Outcome::Lost(s, why) => {
                assert_eq!(why, Lost::GaveUp);
                assert_eq!(s, spot(1));
                break;
            }
            Outcome::Unknown => panic!("handle lost"),
        }
    }
    assert_eq!(waits, [30, 60, 100]);
    assert!(q.is_empty());
    assert_eq!(q.stats().gave_up, 1);
    assert_eq!(q.failed(h, now, Failure::Retry), Outcome::Unknown);
}

#[test]
fn rejected_comes_back_at_once() {
    let mut q: Queue<2> = Queue::default();
    let h = q.push(&spot(5), 0).unwrap();
    assert_eq!(
        q.failed(h, 1, Failure::Rejected),
        Outcome::Lost(spot(5), Lost::Rejected)
    );
    assert_eq!(q.stats().rejected, 1);
}

#[test]
fn full_queue_hands_the_spot_back() {
    let mut q: Queue<2> = Queue::default();
    q.push(&spot(1), 0).unwrap();
    q.push(&spot(2), 0).unwrap();
    assert_eq!(q.push(&spot(3), 0), Err(Lost::Full));
    assert_eq!(q.stats().full, 1);
    assert_eq!(q.len(), 2);
}

#[test]
fn too_old_waits_for_pop_expired() {
    let p = Policy {
        max_age_s: 600,
        ..Policy::DEFAULT
    };
    let mut q: Queue<3> = Queue::new(p);
    let old = q.push(&spot(1), 1000).unwrap();
    let new = q.push(&spot(2), 1500).unwrap();
    assert_eq!(q.next(1601, true), Some(new), "the old one is not offered");
    assert_eq!(q.pop_expired(1601), Some((spot(1), 0)));
    assert_eq!(q.pop_expired(1601), None);
    assert_eq!(q.get(old), None);
    assert_eq!(q.stats().expired, 1);
}

#[test]
fn stale_handle_never_names_a_newer_spot() {
    let mut q: Queue<1> = Queue::default();
    let a = q.push(&spot(1), 0).unwrap();
    assert!(q.sent(a));
    let b = q.push(&spot(2), 0).unwrap();
    assert_ne!(a, b);
    assert_eq!(q.get(a), None);
    assert!(!q.sent(a));
    assert_eq!(q.cancel(Handle::from_raw(0x7FFF_FFFF)), None);
    assert_eq!(q.get(b), Some(&spot(2)));
}

#[test]
fn clock_wrap_is_fine() {
    let mut q: Queue<2> = Queue::default();
    let start = u32::MAX - 10;
    let h = q.push(&spot(1), start).unwrap();
    let Outcome::RetryAt(t) = q.failed(h, start, Failure::Retry) else {
        panic!()
    };
    assert_eq!(t, start.wrapping_add(30));
    assert_eq!(q.next(start.wrapping_add(29), true), None);
    assert_eq!(q.next(t, true), Some(h));
    assert_eq!(q.next_due(start), Some(t));
    assert_eq!(q.pop_expired(t), None);
}

/// Random pushes, sends, failures and expiry: every spot pushed is sent,
/// handed back exactly once, or still queued at the end.
#[test]
fn every_spot_is_accounted_for() {
    let mut q: Queue<8> = Queue::new(Policy {
        first_retry_s: 5,
        max_retry_s: 40,
        max_tries: 3,
        max_age_s: 300,
    });
    let mut x = 0x1234_5678_9ABC_DEF0u64;
    let mut rnd = || {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        x
    };
    let (mut pushed, mut sent, mut lost) = (0u32, 0u32, 0u32);
    let mut now = 0u32;
    for _ in 0..20_000 {
        now = now.wrapping_add((rnd() % 20) as u32);
        match rnd() % 4 {
            0 => {
                pushed += 1;
                if q.push(&spot(1 + (pushed % 999) as u16), now).is_err() {
                    lost += 1;
                }
            }
            1 => {
                if let Some(h) = q.next(now, rnd() % 3 != 0) {
                    assert!(q.sent(h));
                    sent += 1;
                }
            }
            2 => {
                if let Some(h) = q.next(now, true) {
                    let why = if rnd() % 10 == 0 {
                        Failure::Rejected
                    } else {
                        Failure::Retry
                    };
                    if let Outcome::Lost(..) = q.failed(h, now, why) {
                        lost += 1;
                    }
                }
            }
            _ => {
                while q.pop_expired(now).is_some() {
                    lost += 1;
                }
            }
        }
    }
    assert_eq!(pushed, sent + lost + q.len() as u32);
    let s = q.stats();
    assert_eq!(s.sent, sent);
    assert_eq!(s.full + s.rejected + s.gave_up + s.expired, lost);
}
