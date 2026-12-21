//! B2F against recorded and published exchanges.
//!
//! Sources (each cited in docs/PROVENANCE.md):
//! - wl2k-go (github.com/la5nta/wl2k-go, MIT, commit 89f0a04)
//!   `fbb/wl2k_test.go`: a CMS session transcript kept in its comment
//!   (`[WL2K-2.8.4.8-B2FWIHJM$]`, the CMS prompt, `;FW:`, the client SID, `;
//!   WL2K DE <call> (<grid>)`, `FF`, `FQ`) and its three scripted CMS
//!   exchanges (a line to ignore before the prompt; one proposal `FC EM
//!   TJKYEIMMHSRB 527 123 0` with its checksum `F> 3b` answered `FS =`, then
//!   the CMS sending `FQ` at once; CMS v4's `;PM:` and `;WARNING:` lines).
//!   `fbb/handshake_test.go`: the CMS "Secure login failed" line.
//!   `fbb/proposal_test.go`, `fbb/b2f_test.go`: a proposal and two `FS`
//!   answer lines. `fbb/secure_test.go`: the login vector (challenge
//!   23753528, made-up word FOOBAR, answer 72768415).
//! - F6FBB's forwarding protocol page (as kept in wl2k-go
//!   `docs/F6FBB-B2F/protocole.html`): `FS -+=` and the meaning of each sign.
//!
//! Calls and the account call are replaced by made-up ones (W1BAW and
//! N0GATE); the recorded IP address in the login failure line is left out.
//! No capture here holds a real password or a real e-mail address.

mod common;
use common::*;
use winlink::proto::{parse_answers, parse_proposal, PropSum, MAX_PROPS};
use winlink::session::{Config, Error, Event, Role, Session, State};
use winlink::store::Answer;

fn client(target: &[u8]) -> Session {
    let mut c = Config::new(Role::Client, b"W1BAW");
    c.set_target(target);
    c.set_locator(b"FN42");
    Session::new(c)
}

fn out_lines(s: &mut Session, st: &mut MemStore) -> Vec<String> {
    let mut all = vec![];
    let mut buf = [0u8; 61];
    loop {
        let n = s.poll_tx(&mut buf, st);
        if n == 0 {
            break;
        }
        all.extend_from_slice(&buf[..n]);
    }
    all.split(|&c| c == b'\r')
        .filter(|l| !l.is_empty())
        .map(|l| String::from_utf8_lossy(l).into_owned())
        .collect()
}

fn our_sid() -> String {
    format!("[ShackBox-{}-B2FHM$]", env!("CARGO_PKG_VERSION"))
}

/// wl2k-go's transcript and TestSessionCMS: SID, a line to ignore, the
/// prompt; the client answers with ;FW, its SID, the DE line and FF (no
/// mail); the CMS says FQ.
#[test]
fn cms_greeting_no_mail_either_way() {
    let mut st = MemStore::default();
    let mut s = client(b"WL2K");
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-2.8.4.8-B2FWIHJM$]\r", &mut st);
    s.on_rx(b"Foobar should be ignored\r", &mut st);
    s.on_rx(b"Test CMS >\r", &mut st);
    assert_eq!(
        out_lines(&mut s, &mut st),
        vec![
            ";FW: W1BAW".to_string(),
            our_sid(),
            "; WL2K DE W1BAW (FN42)".to_string(),
            "FF".to_string(),
        ]
    );
    // no challenge in this greeting: the password is never asked for
    assert!(st.password_asked_for.is_empty());
    s.on_rx(b"FQ\r", &mut st);
    assert_eq!(s.state(), State::Done);
    assert_eq!(events(&mut s), vec![Event::LoggedIn, Event::Done]);
}

/// The recorded proposal line and its checksum `F> 3b` (lower case hex, as
/// the CMS sent it) must be accepted; our store defers it, so `FS =`; then
/// the CMS ends with FQ at once instead of turning the session over.
#[test]
fn cms_proposal_deferred_then_fq_without_turnover() {
    // the recorded checksum is the one our sum gives
    let mut sum = PropSum::default();
    sum.add_line(b"FC EM TJKYEIMMHSRB 527 123 0");
    assert_eq!(sum.value(), 0x3b);

    let mut st = MemStore {
        later: vec![b"TJKYEIMMHSRB".to_vec()],
        ..Default::default()
    };
    let mut s = client(b"LA1B-10");
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-2.8.4.8-B2FWIHJM$]\rTest CMS >\r", &mut st);
    let l = out_lines(&mut s, &mut st);
    assert_eq!(l.last().map(String::as_str), Some("FF"));
    assert_eq!(l[2], "; LA1B-10 DE W1BAW (FN42)");
    s.on_rx(b"FC EM TJKYEIMMHSRB 527 123 0\rF> 3b\r", &mut st);
    // FS first; our FF turnover may follow (the recorded CMS reads only
    // the FS line and then quits)
    let l = out_lines(&mut s, &mut st);
    assert_eq!(l.first().map(String::as_str), Some("FS ="));
    s.on_rx(b"FQ\r", &mut st);
    assert_eq!(s.state(), State::Done);
    assert!(st.inbox.is_empty() && st.failed.is_empty());
}

/// CMS v4 sends `;PM:` (pending message) and `;WARNING:` lines among the
/// proposals and after; they are comments to us. After `FS =` we have
/// nothing either, so FF; the CMS answers FQ.
#[test]
fn cms_v4_comment_lines_are_ignored() {
    let mut st = MemStore {
        later: vec![b"TJKYEIMMHSRB".to_vec()],
        ..Default::default()
    };
    let mut s = client(b"LA1B-10");
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-4.0-B2FWIHJM$]\rTest CMS >\r", &mut st);
    let _ = out_lines(&mut s, &mut st);
    s.on_rx(b";PM: W1BAW TJKYEIMMHSRB 123 N0GATE\r", &mut st);
    s.on_rx(b";WARNING: Foo bar baz\r", &mut st);
    s.on_rx(b"FC EM TJKYEIMMHSRB 527 123 0\rF> 3b\r", &mut st);
    let l = out_lines(&mut s, &mut st);
    assert_eq!(l, vec!["FS =".to_string(), "FF".to_string()]);
    s.on_rx(b";WARNING: Foo bar baz\r", &mut st);
    assert!(!s.finished());
    s.on_rx(b"FQ\r", &mut st);
    assert_eq!(s.state(), State::Done);
}

/// A challenged greeting: the answer is wl2k-go's published vector, and
/// the password itself never appears on the link.
#[test]
fn cms_secure_login_with_the_published_vector() {
    let mut st = MemStore {
        password: Some(b"FOOBAR".to_vec()),
        ..Default::default()
    };
    let mut s = client(b"WL2K");
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\r;PQ: 23753528\rCMS>\r", &mut st);
    let l = out_lines(&mut s, &mut st);
    assert_eq!(l[2], ";PR: 72768415");
    assert!(!l.iter().any(|x| x.contains("FOOBAR")));
    assert_eq!(st.password_asked_for, vec![b"W1BAW".to_vec()]);
}

/// The CMS's own refusal line (recorded in wl2k-go, IP address left out).
#[test]
fn cms_login_failure_line() {
    let mut st = MemStore {
        password: Some(PASSWORD.to_vec()),
        ..Default::default()
    };
    let mut s = client(b"WL2K");
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\r;PQ: 23753528\rCMS>\r", &mut st);
    let _ = out_lines(&mut s, &mut st);
    s.on_rx(
        b"*** [1] Secure login failed - account password does not match. - Disconnecting\r",
        &mut st,
    );
    assert_eq!(s.state(), State::Failed(Error::LoginFailed));
    let t = String::from_utf8_lossy(s.error_text()).into_owned();
    assert!(t.contains("Secure login failed"));
    assert!(!t.contains(std::str::from_utf8(PASSWORD).unwrap()));
}

#[test]
fn recorded_proposal_and_answer_lines() {
    let p = parse_proposal(b"FC EM TJKYEIMMHSRB 527 123 0").unwrap();
    assert_eq!((p.mid(), p.size, p.csize), (&b"TJKYEIMMHSRB"[..], 527, 123));

    let mut a = [Answer::Defer; MAX_PROPS];
    assert_eq!(parse_answers(b"YLA3350RH", &mut a), Some(5));
    assert_eq!(
        a,
        [
            Answer::Accept,
            Answer::Defer,
            Answer::Resume(3350),
            Answer::Reject,
            Answer::Defer
        ]
    );
    assert_eq!(parse_answers(b"+=!3350-+", &mut a), Some(5));
    assert_eq!(
        a,
        [
            Answer::Accept,
            Answer::Defer,
            Answer::Resume(3350),
            Answer::Reject,
            Answer::Accept
        ]
    );
    // F6FBB: "I don't want the first (-), I need the second (+), defer the
    // third (=)"
    assert_eq!(parse_answers(b"-+=", &mut a), Some(3));
    assert_eq!(&a[..3], &[Answer::Reject, Answer::Accept, Answer::Defer]);
}

/// Every handshake state times out (300 s by default) while the link is
/// idle, and each says so once.
#[test]
fn every_waiting_state_times_out() {
    // Handshake: nothing from the gateway
    let mut st = MemStore::default();
    let mut s = client(b"WL2K");
    s.start(0, &mut st);
    s.tick(300_000, true);
    assert_eq!(s.state(), State::Failed(Error::Timeout));

    // WaitAnswer: our proposal sent, no FS
    let mut st = MemStore::default();
    st.add(b"MID000000001", b"Test", b"Hello");
    let mut s = client(b"WL2K");
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\rCMS>\r", &mut st);
    s.tick(1_000, true);
    let _ = out_lines(&mut s, &mut st);
    assert_eq!(s.state(), State::WaitAnswer);
    s.tick(300_999, true);
    assert_eq!(s.state(), State::WaitAnswer);
    s.tick(301_000, true);
    assert_eq!(s.state(), State::Failed(Error::Timeout));
    // nothing was confirmed as sent
    assert!(st.results.is_empty());
    assert_eq!(st.outbox.len(), 1);

    // WaitProposals: we said FF, the gateway never answers
    let mut st = MemStore::default();
    let mut s = client(b"WL2K");
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\rCMS>\r", &mut st);
    s.tick(5_000, true);
    let _ = out_lines(&mut s, &mut st);
    assert_eq!(s.state(), State::WaitProposals);
    s.tick(305_000, true);
    assert_eq!(s.state(), State::Failed(Error::Timeout));

    // Receiving: a message accepted, its data stops half way
    let mut st = MemStore::default();
    let mut s = client(b"WL2K");
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\rCMS>\r", &mut st);
    let _ = out_lines(&mut s, &mut st);
    let raw = make_message(b"MID000000002", b"Down", b"Some text for the test", &[]);
    let c = compress(&raw);
    let line = format!("FC EM MID000000002 {} {} 0", raw.len(), c.len());
    let mut sum = PropSum::default();
    sum.add_line(line.as_bytes());
    s.on_rx(
        format!("{line}\rF> {:02X}\r", sum.value()).as_bytes(),
        &mut st,
    );
    assert_eq!(out_lines(&mut s, &mut st), vec!["FS +".to_string()]);
    s.tick(10_000, true);
    // SOH, header, STX, part of the data
    let mut f = vec![0x01, 0];
    f.extend_from_slice(b"Down\x000\x00");
    f[1] = (f.len() - 2) as u8;
    f.push(0x02);
    f.push(c.len() as u8);
    f.extend_from_slice(&c[..c.len() / 2]);
    s.on_rx(&f, &mut st);
    assert_eq!(s.state(), State::Receiving);
    s.tick(309_999, true);
    assert_eq!(s.state(), State::Receiving);
    s.tick(310_000, true);
    assert_eq!(s.state(), State::Failed(Error::Timeout));
    // half a message kept for a resume, nothing claimed received
    assert!(st.inbox.is_empty());
    assert!(st.failed.is_empty());
    assert!(!st.partial.is_empty());
    let ev = events(&mut s);
    assert_eq!(ev.last(), Some(&Event::Failed(Error::Timeout)));
}
