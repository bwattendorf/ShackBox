//! The account password never leaves the caller's memory: not on the
//! link, not in events, error text or anything printable, and the
//! session's copies are wiped. The test password is obviously fake.

mod common;
use common::*;
use std::mem::ManuallyDrop;
use winlink::session::{Config, Event, Role, Session, State};
use winlink::zero::Secret;

fn has(hay: &[u8]) -> bool {
    hay.windows(PASSWORD.len())
        .any(|w| w.eq_ignore_ascii_case(PASSWORD))
}

fn pump(c: &mut Session, cs: &mut MemStore, g: &mut Session, gs: &mut MemStore) -> Vec<u8> {
    let mut wire = vec![];
    let mut now = 0;
    for _ in 0..20_000 {
        if c.finished() && g.finished() {
            break;
        }
        let mut buf = [0u8; 113];
        let n = c.poll_tx(&mut buf, cs);
        wire.extend_from_slice(&buf[..n]);
        g.on_rx(&buf[..n], gs);
        let n = g.poll_tx(&mut buf, gs);
        wire.extend_from_slice(&buf[..n]);
        c.on_rx(&buf[..n], cs);
        now += 10;
        c.tick(now, true);
        g.tick(now, true);
    }
    wire
}

fn pair(gw_password: &[u8]) -> (Session, MemStore, Session, MemStore) {
    let mut cc = Config::new(Role::Client, b"W1BAW");
    cc.set_target(b"N0GATE");
    let mut gc = Config::new(Role::Gateway, b"N0GATE");
    gc.set_challenge(b"23753528");
    let mut cs = MemStore {
        password: Some(PASSWORD.to_vec()),
        ..Default::default()
    };
    cs.add(
        b"SECRETTEST01",
        b"Net report",
        b"All stations accounted for",
    );
    let mut gs = MemStore {
        password: Some(gw_password.to_vec()),
        ..Default::default()
    };
    gs.add(b"SECRETTEST02", b"Reply", b"Thanks, 73");
    (Session::new(cc), cs, Session::new(gc), gs)
}

#[test]
fn password_never_on_the_link_or_in_any_output() {
    // a good login and a refused one
    for gw_pw in [PASSWORD, b"some-other-fake".as_slice()] {
        let (mut c, mut cs, mut g, mut gs) = pair(gw_pw);
        c.start(0, &mut cs);
        g.start(0, &mut gs);
        let wire = pump(&mut c, &mut cs, &mut g, &mut gs);
        assert!(c.finished() && g.finished());
        assert!(!has(&wire), "password on the link");
        let mut printed = String::new();
        for s in [&mut c, &mut g] {
            printed += &format!("{:?} ", s.state());
            printed += &String::from_utf8_lossy(s.error_text());
            while let Some(e) = s.next_event() {
                printed += &format!("{e:?}");
            }
        }
        assert!(!has(printed.as_bytes()), "password in printable output");
        if gw_pw == PASSWORD {
            assert_eq!(c.state(), State::Done);
            assert_eq!(gs.inbox.len(), 1);
        } else {
            assert!(matches!(c.state(), State::Failed(_)));
            assert!(gs.inbox.is_empty());
        }
        // what the stores were given: messages, never the password
        for (_, d) in gs.inbox.iter().chain(cs.inbox.iter()) {
            assert!(!has(&decompress(d)));
        }
    }
}

#[test]
fn a_dropped_secret_is_wiped() {
    let mut s = ManuallyDrop::new(Secret::<64>::new());
    s.space()[..PASSWORD.len()].copy_from_slice(PASSWORD);
    s.set_len(PASSWORD.len());
    assert_eq!(s.as_bytes(), PASSWORD);
    let p: *mut Secret<64> = &mut *s;
    // SAFETY: `s` is never used again as a live value after this drop;
    // only its (still allocated) bytes are read back below.
    unsafe { std::ptr::drop_in_place(p) };
    let bytes = unsafe { std::slice::from_raw_parts(p as *const u8, 64) };
    assert!(bytes.iter().all(|&b| b == 0));
}

#[test]
fn no_password_lent_is_a_clean_failure() {
    let (mut c, mut cs, mut g, mut gs) = pair(PASSWORD);
    cs.password = None;
    c.start(0, &mut cs);
    g.start(0, &mut gs);
    let _ = pump(&mut c, &mut cs, &mut g, &mut gs);
    assert!(matches!(c.state(), State::Failed(_)));
    let ev: Vec<Event> = events(&mut c);
    assert!(!ev.contains(&Event::LoggedIn));
}
