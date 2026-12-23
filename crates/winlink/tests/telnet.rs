//! The CMS telnet login and the B2F session behind it, against a fake
//! CMS: the prompts written here from wl2k-go's telnet dialer and
//! Winlink's FAQ, then (for mail) our own gateway role with a challenge.
//! Made-up calls and passwords only.

mod common;
use common::*;
use winlink::session::{Config, Error, Role, Session, State};
use winlink::telnet::{Login, LoginError, LoginState, CMS_ACCESS_CODE, CMS_TARGET};

fn client() -> Session {
    let mut c = Config::new(Role::Client, b"N0CALL");
    c.set_target(CMS_TARGET);
    c.set_locator(b"FN31");
    Session::new(c)
}

fn drain(l: &mut Login, s: &mut Session, st: &mut MemStore) -> Vec<u8> {
    let mut all = vec![];
    let mut buf = [0u8; 37];
    loop {
        let n = l.tx(s, &mut buf, st);
        if n == 0 {
            return all;
        }
        all.extend_from_slice(&buf[..n]);
    }
}

fn store_with(pw: &[u8]) -> MemStore {
    MemStore {
        password: Some(pw.to_vec()),
        ..Default::default()
    }
}

/// Everything the CMS sends after the access code, up to its prompt: the
/// SID, the challenge from wl2k-go's secure-login test, the prompt.
const CMS_HELLO: &[u8] = b"[WL2K-5.0-B2FWIHJM$]\r;PQ: 23753528\rCMS>\r";

#[test]
fn exact_bytes_of_a_login_and_an_empty_session() {
    let mut s = client();
    let mut l = Login::default();
    let mut st = store_with(b"FOOBAR");
    l.start(&s, 0);
    assert_eq!(l.state(&s), LoginState::Login);
    assert!(
        drain(&mut l, &mut s, &mut st).is_empty(),
        "nothing before a prompt"
    );

    l.rx(&mut s, b"Callsign :\r", &mut st);
    assert_eq!(drain(&mut l, &mut s, &mut st), b"N0CALL\r");
    assert_eq!(l.state(&s), LoginState::Login);

    // the password prompt and the start of B2F in one piece
    let mut piece = b"Password :\r".to_vec();
    piece.extend_from_slice(CMS_HELLO);
    l.rx(&mut s, &piece, &mut st);
    let out = drain(&mut l, &mut s, &mut st);
    let text = String::from_utf8_lossy(&out).into_owned();
    let lines: Vec<&str> = text.split('\r').collect();
    assert_eq!(lines[0], "CMSTelnet", "{text}");
    assert_eq!(lines[1], ";FW: N0CALL");
    assert!(lines[2].starts_with("[ShackBox-") && lines[2].ends_with("B2FHM$]"));
    // wl2k-go's vector: challenge 23753528 with FOOBAR answers 72768415
    assert_eq!(lines[3], ";PR: 72768415");
    assert_eq!(lines[4], "; WL2K DE N0CALL (FN31)");
    assert_eq!(lines[5], "FF");
    assert_eq!(st.password_asked_for, vec![b"N0CALL".to_vec()]);
    assert!(
        !text.contains("FOOBAR"),
        "the account password never goes out"
    );

    l.rx(&mut s, b"FQ\r", &mut st);
    assert_eq!(l.state(&s), LoginState::Session(State::Done));
    assert!(l.finished(&s));
}

#[test]
fn every_split_of_the_script_gives_the_same_bytes() {
    let mut script = b"Welcome to the Winlink CMS\r\nCallsign :\r\nPassword :\r\n".to_vec();
    script.extend_from_slice(CMS_HELLO);
    let reference = {
        let mut s = client();
        let mut l = Login::default();
        let mut st = store_with(b"FOOBAR");
        l.start(&s, 0);
        l.rx(&mut s, &script, &mut st);
        drain(&mut l, &mut s, &mut st)
    };
    assert!(reference.starts_with(b"N0CALL\rCMSTelnet\r;FW: N0CALL\r"));
    for cut in 0..=script.len() {
        let mut s = client();
        let mut l = Login::default();
        let mut st = store_with(b"FOOBAR");
        l.start(&s, 0);
        let mut out = vec![];
        l.rx(&mut s, &script[..cut], &mut st);
        out.extend(drain(&mut l, &mut s, &mut st));
        l.rx(&mut s, &script[cut..], &mut st);
        out.extend(drain(&mut l, &mut s, &mut st));
        assert_eq!(out, reference, "cut at {cut}");
    }
    // and one byte at a time
    let mut s = client();
    let mut l = Login::default();
    let mut st = store_with(b"FOOBAR");
    l.start(&s, 0);
    let mut out = vec![];
    for b in &script {
        l.rx(&mut s, std::slice::from_ref(b), &mut st);
        out.extend(drain(&mut l, &mut s, &mut st));
    }
    assert_eq!(out, reference);
}

#[test]
fn prompts_waiting_without_a_line_end_are_answered_once() {
    let mut s = client();
    let mut l = Login::default();
    let mut st = store_with(b"FOOBAR");
    l.start(&s, 0);
    l.rx(&mut s, b"callsign: ", &mut st);
    assert_eq!(drain(&mut l, &mut s, &mut st), b"N0CALL\r");
    // the line end coming later must not answer again
    l.rx(&mut s, b"\r\n", &mut st);
    assert!(drain(&mut l, &mut s, &mut st).is_empty());
    l.rx(&mut s, b"PASSWORD:", &mut st);
    assert_eq!(drain(&mut l, &mut s, &mut st), b"CMSTelnet\r");
    assert_eq!(l.state(&s), LoginState::Session(State::Handshake));
}

#[test]
fn other_access_code_for_another_telnet_server() {
    let mut s = client();
    let mut l = Login::new(b"LocalCode");
    let mut st = store_with(b"FOOBAR");
    l.start(&s, 0);
    l.rx(&mut s, b"Callsign :\rPassword :\r", &mut st);
    assert_eq!(drain(&mut l, &mut s, &mut st), b"N0CALL\rLocalCode\r");
}

#[test]
fn a_refusal_ends_the_login_without_starting_b2f() {
    let mut s = client();
    let mut l = Login::default();
    let mut st = store_with(b"FOOBAR");
    l.start(&s, 0);
    l.rx(
        &mut s,
        b"Callsign :\r*** Telnet access code does not match - Disconnecting\r[WL2K-5.0-B2FWIHJM$]\r",
        &mut st,
    );
    assert_eq!(l.state(&s), LoginState::Failed(LoginError::Remote));
    assert_eq!(
        l.error_text(),
        b"*** Telnet access code does not match - Disconnecting"
    );
    assert_eq!(s.state(), State::Idle, "B2F never started");
    assert!(l.finished(&s));
    assert!(st.password_asked_for.is_empty());
    // the call was already answered; nothing more goes out
    assert_eq!(drain(&mut l, &mut s, &mut st), b"N0CALL\r");
    l.rx(&mut s, b"Password :\r", &mut st);
    assert!(drain(&mut l, &mut s, &mut st).is_empty());
}

#[test]
fn login_timeout_and_lost_connection() {
    let mut s = client();
    let mut l = Login::default();
    let mut st = store_with(b"FOOBAR");
    l.start(&s, 1000);
    l.rx(&mut s, b"Callsign :\r", &mut st);
    l.tick(&mut s, 1000 + 29_999, true);
    assert_eq!(l.state(&s), LoginState::Login);
    l.tick(&mut s, 1000 + 30_000, true);
    assert_eq!(l.state(&s), LoginState::Failed(LoginError::Timeout));

    let mut l = Login::default();
    l.start(&s, 0);
    l.link_lost(&mut s);
    assert_eq!(l.state(&s), LoginState::Failed(LoginError::LinkLost));

    // during the session the session sees it
    let mut s = client();
    let mut l = Login::default();
    l.start(&s, 0);
    l.rx(&mut s, b"Callsign :\rPassword :\r", &mut st);
    l.link_lost(&mut s);
    assert_eq!(
        l.state(&s),
        LoginState::Session(State::Failed(Error::LinkLost))
    );
}

#[test]
fn session_timeout_runs_after_the_login() {
    let mut s = client();
    let mut l = Login::default();
    let mut st = store_with(b"FOOBAR");
    l.start(&s, 0);
    l.rx(&mut s, b"Callsign :\rPassword :\r", &mut st);
    drain(&mut l, &mut s, &mut st);
    // the login's 30 s no longer applies; the session's 300 s does
    l.tick(&mut s, 60_000, true);
    assert_eq!(l.state(&s), LoginState::Session(State::Handshake));
    l.tick(&mut s, 300_000, true);
    assert_eq!(
        l.state(&s),
        LoginState::Session(State::Failed(Error::Timeout))
    );
}

#[test]
fn a_gateway_session_is_refused() {
    let s = Session::new(Config::new(Role::Gateway, b"N0CALL"));
    let mut l = Login::default();
    l.start(&s, 0);
    assert_eq!(l.state(&s), LoginState::Failed(LoginError::BadConfig));
}

#[test]
fn no_challenge_no_password_asked() {
    let mut s = client();
    let mut l = Login::default();
    let mut st = store_with(b"FOOBAR");
    l.start(&s, 0);
    l.rx(
        &mut s,
        b"Callsign :\rPassword :\r[WL2K-5.0-B2FWIHJM$]\rCMS>\r",
        &mut st,
    );
    let out = drain(&mut l, &mut s, &mut st);
    assert!(!String::from_utf8_lossy(&out).contains(";PR:"));
    assert!(st.password_asked_for.is_empty());
}

#[test]
fn challenged_without_a_password_fails_cleanly() {
    let mut s = client();
    let mut l = Login::default();
    let mut st = MemStore::default();
    l.start(&s, 0);
    let mut piece = b"Callsign :\rPassword :\r".to_vec();
    piece.extend_from_slice(CMS_HELLO);
    l.rx(&mut s, &piece, &mut st);
    assert_eq!(
        l.state(&s),
        LoginState::Session(State::Failed(Error::NoPassword))
    );
}

/// The fake CMS: the two prompts, a check of what we answer, then our
/// own gateway role (with a challenge) on the rest of the connection.
struct FakeCms {
    stage: u8,
    line: Vec<u8>,
    gw: Session,
    store: MemStore,
    out: Vec<u8>,
    seen_call: Vec<u8>,
    seen_code: Vec<u8>,
}

impl FakeCms {
    fn new() -> FakeCms {
        let mut c = Config::new(Role::Gateway, b"WL2K");
        c.set_challenge(b"40171913");
        FakeCms {
            stage: 0,
            line: vec![],
            gw: Session::new(c),
            store: MemStore {
                password: Some(PASSWORD.to_vec()),
                ..Default::default()
            },
            out: b"Winlink CMS\r\nCallsign :\r\n".to_vec(),
            seen_call: vec![],
            seen_code: vec![],
        }
    }

    fn rx(&mut self, data: &[u8]) {
        for (i, &b) in data.iter().enumerate() {
            if self.stage == 2 {
                self.gw.on_rx(&data[i..], &mut self.store);
                return;
            }
            if b != b'\r' {
                self.line.push(b);
                continue;
            }
            let l = std::mem::take(&mut self.line);
            if self.stage == 0 {
                self.seen_call = l;
                self.out.extend_from_slice(b"Password :\r\n");
                self.stage = 1;
            } else {
                self.seen_code = l;
                self.stage = 2;
                self.gw.start(0, &mut self.store);
            }
        }
    }

    fn tx(&mut self, cap: usize) -> Vec<u8> {
        if !self.out.is_empty() {
            let n = cap.min(self.out.len());
            return self.out.drain(..n).collect();
        }
        if self.stage == 2 {
            let mut buf = vec![0u8; cap];
            let n = self.gw.poll_tx(&mut buf, &mut self.store);
            buf.truncate(n);
            return buf;
        }
        vec![]
    }
}

#[test]
fn mail_both_ways_through_the_telnet_login() {
    for seed in 1..=6u64 {
        let mut rng = Rng(seed);
        let mut s = client();
        let mut l = Login::default();
        let mut st = store_with(PASSWORD);
        let up1 = st.add(b"UPMSG0000001", b"Up one", &rng.text(700));
        let up2 = st.add(b"UPMSG0000002", b"Up two", &rng.text(3000));
        let mut cms = FakeCms::new();
        let down = cms.store.add(b"DNMSG0000001", b"Down one", &rng.text(1500));
        l.start(&s, 0);
        let mut wire_up = vec![];
        let mut t = 0u64;
        for _ in 0..20_000 {
            let cap = 1 + (rng.next() % 300) as usize;
            let a = cms.tx(cap);
            if !a.is_empty() {
                l.rx(&mut s, &a, &mut st);
            }
            let mut buf = vec![0u8; 1 + (rng.next() % 300) as usize];
            let n = l.tx(&mut s, &mut buf, &mut st);
            wire_up.extend_from_slice(&buf[..n]);
            cms.rx(&buf[..n]);
            t += 10;
            l.tick(&mut s, t, true);
            if l.finished(&s) && cms.gw.finished() {
                break;
            }
        }
        assert_eq!(l.state(&s), LoginState::Session(State::Done), "seed {seed}");
        assert_eq!(cms.gw.state(), State::Done);
        assert_eq!(cms.seen_call, b"N0CALL");
        assert_eq!(cms.seen_code, CMS_ACCESS_CODE);
        assert_eq!(cms.store.received(b"UPMSG0000001"), Some(up1));
        assert_eq!(cms.store.received(b"UPMSG0000002"), Some(up2.clone()));
        assert_eq!(st.received(b"DNMSG0000001"), Some(down.clone()));
        let w = String::from_utf8_lossy(&wire_up);
        assert!(!w.contains(std::str::from_utf8(PASSWORD).unwrap()));
        assert_eq!(w.matches("CMSTelnet").count(), 1);
    }
}

#[test]
fn random_bytes_never_panic() {
    let mut rng = Rng(77);
    for _ in 0..300 {
        let mut s = client();
        let mut l = Login::default();
        let mut st = store_with(b"FOOBAR");
        l.start(&s, 0);
        let mut t = 0;
        for _ in 0..20 {
            let n = (rng.next() % 200) as usize;
            let mut v: Vec<u8> = (0..n).map(|_| rng.next() as u8).collect();
            if rng.next().is_multiple_of(4) {
                v.extend_from_slice(b"Callsign :\rPassword :\r");
            }
            l.rx(&mut s, &v, &mut st);
            drain(&mut l, &mut s, &mut st);
            t += 1000;
            l.tick(&mut s, t, true);
        }
    }
}
