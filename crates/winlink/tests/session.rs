//! B2F sessions: our client against a hand-written gateway script (bytes
//! written from the protocol description, not by our code), and our
//! client against our gateway role through a byte pipe with chunking,
//! corruption, cuts and silence.

mod common;
use common::*;
use winlink::proto::{write_proposal, PropSum};
use winlink::secure::login_response;
use winlink::session::{Config, Error, Event, Role, Session, State};
use winlink::store::{Answer, Delivery};

fn client() -> Session {
    let mut c = Config::new(Role::Client, b"N0CALL");
    c.set_target(b"N0GATE");
    c.set_locator(b"FN31");
    c.block = 100;
    Session::new(c)
}

fn gateway(challenge: &[u8]) -> Session {
    let mut c = Config::new(Role::Gateway, b"N0GATE");
    c.set_challenge(challenge);
    c.block = 250;
    Session::new(c)
}

fn drain(s: &mut Session, st: &mut MemStore) -> Vec<u8> {
    let mut all = vec![];
    let mut buf = [0u8; 97];
    loop {
        let n = s.poll_tx(&mut buf, st);
        if n == 0 {
            return all;
        }
        all.extend_from_slice(&buf[..n]);
    }
}

fn lines(b: &[u8]) -> Vec<String> {
    b.split(|&c| c == b'\r')
        .map(|l| String::from_utf8_lossy(l).into_owned())
        .collect()
}

/// The FBB/B2F block framing, written here from the description: SOH,
/// header length, title NUL, offset NUL, STX len data..., EOT checksum.
fn frame(title: &[u8], offset: u32, data: &[u8], block: usize) -> Vec<u8> {
    let off = offset.to_string();
    let mut v = vec![1u8, (title.len() + off.len() + 2) as u8];
    v.extend_from_slice(title);
    v.push(0);
    v.extend_from_slice(off.as_bytes());
    v.push(0);
    let mut sum: u8 = 0;
    for chunk in data.chunks(block) {
        v.push(2);
        v.push(if chunk.len() == 256 {
            0
        } else {
            chunk.len() as u8
        });
        v.extend_from_slice(chunk);
        for &b in chunk {
            sum = sum.wrapping_add(b);
        }
    }
    v.push(4);
    v.push(sum.wrapping_neg());
    v
}

/// Undo `frame`: (title, offset, data), checking the checksum.
fn unframe(b: &[u8]) -> (Vec<u8>, u32, Vec<u8>, usize) {
    assert_eq!(b[0], 1, "SOH");
    let hl = b[1] as usize;
    let head = &b[2..2 + hl];
    let nul = head.iter().position(|&c| c == 0).unwrap();
    let title = head[..nul].to_vec();
    let off: u32 = std::str::from_utf8(&head[nul + 1..hl - 1])
        .unwrap()
        .parse()
        .unwrap();
    assert_eq!(head[hl - 1], 0);
    let mut i = 2 + hl;
    let mut data = vec![];
    let mut sum: u8 = 0;
    loop {
        match b[i] {
            2 => {
                let n = if b[i + 1] == 0 {
                    256
                } else {
                    b[i + 1] as usize
                };
                data.extend_from_slice(&b[i + 2..i + 2 + n]);
                for &c in &b[i + 2..i + 2 + n] {
                    sum = sum.wrapping_add(c);
                }
                i += 2 + n;
            }
            4 => {
                assert_eq!(sum.wrapping_add(b[i + 1]), 0, "EOT checksum");
                return (title, off, data, i + 2);
            }
            x => panic!("unexpected byte {x}"),
        }
    }
}

fn hand_checksum(lines: &[&[u8]]) -> String {
    let mut sum: u32 = 0;
    for l in lines {
        sum += l.iter().map(|&c| c as u32).sum::<u32>() + 13;
    }
    format!("{:02X}", (256 - sum % 256) % 256)
}

#[test]
fn client_against_scripted_gateway() {
    let mut st = MemStore {
        password: Some(PASSWORD.to_vec()),
        ..Default::default()
    };
    st.add(
        b"OUTMSG000001",
        b"Hello gateway",
        b"First message from the radio.\r\n",
    );
    let out_c = st.outbox[0].2.clone();
    let out_size = st.outbox[0].1;
    let mut s = client();
    s.start(0, &mut st);
    assert!(
        drain(&mut s, &mut st).is_empty(),
        "client waits for the gateway"
    );

    // the gateway's greeting, with some welcome text first
    s.on_rx(
        b"Welcome to a made-up gateway\r\n[WL2K-5.0-B2FWIHJM$]\r\n;PQ: 23753528\r\nCMS>\r\n",
        &mut st,
    );
    let out = drain(&mut s, &mut st);
    let l = lines(&out);
    let pr = String::from_utf8(login_response(b"23753528", PASSWORD).to_vec()).unwrap();
    let prop = format!("FC EM OUTMSG000001 {} {} 0", out_size, out_c.len());
    let sum = hand_checksum(&[prop.as_bytes()]);
    let want = vec![
        ";FW: N0CALL".to_string(),
        format!("[ShackBox-{}-B2FHM$]", env!("CARGO_PKG_VERSION")),
        format!(";PR: {pr}"),
        "; N0GATE DE N0CALL (FN31)".to_string(),
        prop,
        format!("F> {sum}"),
        String::new(),
    ];
    assert_eq!(l, want);
    assert!(
        !out.windows(PASSWORD.len()).any(|w| w == PASSWORD),
        "password sent in the clear"
    );
    assert_eq!(st.password_asked_for, vec![b"N0CALL".to_vec()]);
    assert_eq!(events(&mut s), vec![Event::LoggedIn]);
    assert_eq!(s.state(), State::WaitAnswer);

    // gateway accepts; the client sends the framed data
    s.on_rx(b"FS +\r", &mut st);
    let out = drain(&mut s, &mut st);
    let (title, off, data, used) = unframe(&out);
    assert_eq!(
        (title.as_slice(), off, used),
        (&b"Hello gateway"[..], 0, out.len())
    );
    assert_eq!(data, out_c);
    // block size 100: 100-byte blocks and the rest
    assert_eq!(out[2 + out[1] as usize + 1], 100.min(out_c.len()) as u8);
    assert_eq!(s.state(), State::WaitProposals);
    assert!(
        st.results.is_empty(),
        "not confirmed until the gateway turns over"
    );

    // the gateway's turn: one message for us
    let raw = make_message(
        b"INMSG0000001",
        b"Reply",
        b"Mail from the gateway, 73.\r\n",
        &[(b"a.txt", b"attached\x00\xffbytes")],
    );
    let c = compress(&raw);
    let p = format!("FC EM INMSG0000001 {} {} 0", raw.len(), c.len());
    let sum = hand_checksum(&[p.as_bytes()]);
    s.on_rx(
        format!(
            ";PM: N0CALL INMSG0000001 {} N0GATE Reply\r{p}\rF> {sum}\r",
            raw.len()
        )
        .as_bytes(),
        &mut st,
    );
    assert_eq!(st.results, vec![(b"OUTMSG000001".to_vec(), Delivery::Sent)]);
    assert!(st.outbox.is_empty());
    assert_eq!(
        lines(&drain(&mut s, &mut st)),
        vec!["FS +".to_string(), String::new()]
    );
    // data arriving in awkward pieces
    let f = frame(b"Reply", 0, &c, 250);
    for piece in f.chunks(7) {
        s.on_rx(piece, &mut st);
    }
    assert_eq!(st.received(b"INMSG0000001").unwrap(), raw);
    // our turn again: nothing left, FF
    assert_eq!(
        lines(&drain(&mut s, &mut st)),
        vec!["FF".to_string(), String::new()]
    );
    s.on_rx(b"FQ\r", &mut st);
    assert_eq!(s.state(), State::Done);
    let ev = events(&mut s);
    assert!(
        matches!(ev[0], Event::Sent(m) if m.as_bytes() == b"OUTMSG000001"),
        "{ev:?}"
    );
    assert!(
        matches!(ev[1], Event::Received(m) if m.as_bytes() == b"INMSG0000001"),
        "{ev:?}"
    );
    assert_eq!(ev[2], Event::Done);

    // the message reads back with its attachment
    let m = winlink::message::parse(&raw).unwrap();
    let files: Vec<_> = m.files().collect();
    assert_eq!(files, vec![(&b"a.txt"[..], &b"attached\x00\xffbytes"[..])]);
}

#[test]
fn client_with_nothing_quits_after_gateway_ff() {
    let mut st = MemStore::default();
    let mut s = client();
    s.start(0, &mut st);
    // no secure login challenge: no ;PR line and no password asked for
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\rCMS>\r", &mut st);
    let l = lines(&drain(&mut s, &mut st));
    assert_eq!(l.last().unwrap(), "");
    assert_eq!(l[l.len() - 2], "FF");
    assert!(!l.iter().any(|x| x.starts_with(";PR")));
    assert!(st.password_asked_for.is_empty());
    s.on_rx(b"FF\r", &mut st);
    assert_eq!(
        lines(&drain(&mut s, &mut st)),
        vec!["FQ".to_string(), String::new()]
    );
    assert_eq!(s.state(), State::Done);
}

#[test]
fn gateway_proposal_block_with_ff_marker_and_bad_checksum() {
    // An F> with no proposals is the same as FF.
    let mut st = MemStore::default();
    let mut s = client();
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\rCMS>\r", &mut st);
    drain(&mut s, &mut st);
    // wrong checksum on a proposal block
    let p = b"FC EM ABCDEF123456 100 80 0";
    let good = hand_checksum(&[p]);
    let bad = format!(
        "{:02X}",
        u8::from_str_radix(&good, 16).unwrap().wrapping_add(1)
    );
    s.on_rx(
        format!("{}\rF> {bad}\r", std::str::from_utf8(p).unwrap()).as_bytes(),
        &mut st,
    );
    assert_eq!(s.state(), State::Failed(Error::ProposalChecksum));
    let out = drain(&mut s, &mut st);
    assert!(out.starts_with(b"*** "), "{}", text(&out));
}

#[test]
fn refuses_gateway_without_b2f_and_reports_remote_errors() {
    let mut st = MemStore::default();
    let mut s = client();
    s.start(0, &mut st);
    s.on_rx(b"[FBB-7.00-AB1FHMX$]\rBBS>\r", &mut st);
    assert_eq!(s.state(), State::Failed(Error::NoB2f));

    let mut s = client();
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\r;PQ: 11112222\rCMS>\r", &mut st);
    assert_eq!(
        s.state(),
        State::Failed(Error::NoPassword),
        "challenged with no password lent"
    );

    st.password = Some(b"WrongPass".to_vec());
    let mut s = client();
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\r;PQ: 11112222\rCMS>\r", &mut st);
    drain(&mut s, &mut st);
    s.on_rx(
        b"*** [1] Secure login failed - account password does not match. - Disconnecting\r",
        &mut st,
    );
    assert_eq!(s.state(), State::Failed(Error::LoginFailed));
    assert!(text(s.error_text()).contains("Secure login failed"));
}

/// A gateway talks before the CMS does: its own greeting, a `***` line
/// about its connection to the CMS, a line longer than any of ours. None
/// of it ends the session: only the login's answer does.
#[test]
fn a_gateways_own_lines_before_the_cms_prompt_are_not_errors() {
    let mut st = MemStore {
        password: Some(PASSWORD.to_vec()),
        ..Default::default()
    };
    let mut s = client();
    s.start(0, &mut st);
    s.on_rx(b"Gateway N0GATE-10, 60 minutes left\r", &mut st);
    s.on_rx(b"*** Connected to CMS\r", &mut st);
    assert_eq!(s.state(), State::Handshake);
    let mut long = vec![b'x'; 2000];
    long.push(b'\r');
    s.on_rx(&long, &mut st);
    s.on_rx(
        b"[WL2K-5.0-B2FWIHJM$]\r*** 12 messages today\r;PQ: 23753528\rCMS>\r",
        &mut st,
    );
    let l = lines(&drain(&mut s, &mut st));
    assert!(l.iter().any(|x| x.starts_with(";PR: ")), "{l:?}");
    assert_eq!(s.state(), State::WaitProposals);
    s.on_rx(b"FQ\r", &mut st);
    assert_eq!(s.state(), State::Done);

    // after the login a `***` line is the CMS's refusal, at once
    let mut s = client();
    s.start(0, &mut st);
    s.on_rx(
        b"[WL2K-5.0-B2FWIHJM$]\rCMS>\r*** Callsign not authorized\r",
        &mut st,
    );
    assert_eq!(s.state(), State::Failed(Error::Remote));
}

/// A gateway that refuses before the prompt says why and hangs up (or
/// goes silent): its words, not "link lost".
#[test]
fn a_gateways_refusal_is_told_in_its_own_words() {
    let mut st = MemStore::default();
    for silent in [false, true] {
        let mut s = client();
        s.start(0, &mut st);
        s.on_rx(b"*** No connection to the CMS\r", &mut st);
        if silent {
            s.tick(1_000_000, true);
        } else {
            s.link_lost();
        }
        assert_eq!(s.state(), State::Failed(Error::Remote));
        assert_eq!(text(s.error_text()), "*** No connection to the CMS");
    }
    // a login failure is one wherever it comes
    let mut s = client();
    s.start(0, &mut st);
    s.on_rx(b"*** Secure login failed\r", &mut st);
    assert_eq!(s.state(), State::Failed(Error::LoginFailed));
    // nothing said: link lost, and timed out
    let mut s = client();
    s.start(0, &mut st);
    s.link_lost();
    assert_eq!(s.state(), State::Failed(Error::LinkLost));
}

// ---- client against our gateway role through a pipe ----

struct Pipe {
    a2b: Vec<u8>,
    b2a: Vec<u8>,
    now: u64,
    rng: Rng,
}

/// Run until both finish (or `steps` run out). `mangle` sees each chunk
/// going client to gateway (`true`) or back, and may change it; it
/// returns false to cut the link.
fn run(
    c: &mut Session,
    cs: &mut MemStore,
    g: &mut Session,
    gs: &mut MemStore,
    steps: usize,
    mangle: &mut dyn FnMut(bool, &mut Vec<u8>) -> bool,
) -> Pipe {
    let mut p = Pipe {
        a2b: vec![],
        b2a: vec![],
        now: 0,
        rng: Rng(9),
    };
    c.start(0, cs);
    g.start(0, gs);
    for _ in 0..steps {
        if c.finished() && g.finished() {
            break;
        }
        for dir in [true, false] {
            let (from, fs, to, ts) = if dir {
                (&mut *c, &mut *cs, &mut *g, &mut *gs)
            } else {
                (&mut *g, &mut *gs, &mut *c, &mut *cs)
            };
            let mut buf = vec![0u8; 1 + (p.rng.next() % 300) as usize];
            let n = from.poll_tx(&mut buf, fs);
            buf.truncate(n);
            if n > 0 {
                if !mangle(dir, &mut buf) {
                    c.link_lost();
                    g.link_lost();
                    return p;
                }
                if dir {
                    p.a2b.extend_from_slice(&buf)
                } else {
                    p.b2a.extend_from_slice(&buf)
                }
                to.on_rx(&buf, ts);
            }
        }
        p.now += 10;
        c.tick(p.now, true);
        g.tick(p.now, true);
    }
    p
}

fn stores() -> (MemStore, MemStore) {
    let cs = MemStore {
        password: Some(PASSWORD.to_vec()),
        ..Default::default()
    };
    let gs = MemStore {
        password: Some(PASSWORD.to_vec()),
        ..Default::default()
    };
    (cs, gs)
}

#[test]
fn both_ways_more_than_one_block() {
    let (mut cs, mut gs) = stores();
    let mut rng = Rng(3);
    let mut sent = vec![];
    for i in 0..7 {
        let mid = format!("C{i:011}");
        let body = rng.text(200 + 900 * i);
        sent.push((
            mid.clone(),
            cs.add(mid.as_bytes(), format!("Report {i}").as_bytes(), &body),
        ));
    }
    let mut back = vec![];
    for i in 0..3 {
        let mid = format!("G{i:011}");
        let body = rng.text(3000 + 100 * i);
        back.push((
            mid.clone(),
            gs.add(mid.as_bytes(), b"From the gateway", &body),
        ));
    }
    let mut c = client();
    let mut g = gateway(b"58204417");
    let p = run(&mut c, &mut cs, &mut g, &mut gs, 100_000, &mut |_, _| true);
    assert_eq!(c.state(), State::Done, "{}", text(c.error_text()));
    assert_eq!(g.state(), State::Done);
    for (mid, raw) in &sent {
        assert_eq!(gs.received(mid.as_bytes()).as_ref(), Some(raw), "{mid}");
    }
    for (mid, raw) in &back {
        assert_eq!(cs.received(mid.as_bytes()).as_ref(), Some(raw), "{mid}");
    }
    assert!(cs.outbox.is_empty() && gs.outbox.is_empty());
    assert_eq!(gs.password_asked_for, vec![b"N0CALL".to_vec()]);
    assert_eq!(g.remote_call(), b"N0CALL");
    // two proposal blocks from the client (5 + 2)
    let a2b = text(&p.a2b);
    assert_eq!(a2b.matches("F> ").count(), 2, "{a2b}");
    assert!(!p.a2b.windows(PASSWORD.len()).any(|w| w == PASSWORD));
    let cev = events(&mut c);
    assert_eq!(
        cev.iter().filter(|e| matches!(e, Event::Sent(_))).count(),
        7
    );
    assert_eq!(
        cev.iter()
            .filter(|e| matches!(e, Event::Received(_)))
            .count(),
        3
    );
    println!(
        "client sent {} bytes, gateway {} bytes, {} ms",
        p.a2b.len(),
        p.b2a.len(),
        p.now
    );
}

#[test]
fn nothing_either_way() {
    let (mut cs, mut gs) = stores();
    let mut c = client();
    let mut g = gateway(b"");
    let p = run(&mut c, &mut cs, &mut g, &mut gs, 1000, &mut |_, _| true);
    assert_eq!((c.state(), g.state()), (State::Done, State::Done));
    assert!(text(&p.a2b).contains("FF\n"));
    assert!(text(&p.b2a).ends_with("FQ\n"));
    assert!(gs.password_asked_for.is_empty() && cs.password_asked_for.is_empty());
}

#[test]
fn rejected_and_deferred_proposals() {
    let (mut cs, mut gs) = stores();
    cs.add(b"HAVEIT000001", b"dup", b"already there\r\n");
    cs.add(b"LATER0000001", b"later", b"not now\r\n");
    let raw = cs.add(b"TAKEIT000001", b"new", b"wanted\r\n");
    gs.have.push(b"HAVEIT000001".to_vec());
    gs.later.push(b"LATER0000001".to_vec());
    let mut c = client();
    let mut g = gateway(b"12345678");
    let p = run(&mut c, &mut cs, &mut g, &mut gs, 10_000, &mut |_, _| true);
    assert_eq!((c.state(), g.state()), (State::Done, State::Done));
    assert!(text(&p.b2a).contains("FS -=+\n"), "{}", text(&p.b2a));
    assert_eq!(gs.received(b"TAKEIT000001"), Some(raw));
    assert!(gs.received(b"HAVEIT000001").is_none());
    // the deferred one stays for next time, proposed once only
    assert_eq!(cs.outbox.len(), 1);
    assert_eq!(cs.outbox[0].0, b"LATER0000001");
    assert_eq!(text(&p.a2b).matches("LATER0000001").count(), 1);
    let r: Vec<_> = cs
        .results
        .iter()
        .map(|(m, d)| (String::from_utf8_lossy(m).into_owned(), *d))
        .collect();
    assert!(r.contains(&("HAVEIT000001".into(), Delivery::AlreadyHad)));
    assert!(r.contains(&("LATER0000001".into(), Delivery::Deferred)));
    assert!(r.contains(&("TAKEIT000001".into(), Delivery::Sent)));
}

#[test]
fn corrupted_data_is_caught_and_thrown_away() {
    for which in 0..3 {
        let (mut cs, mut gs) = stores();
        let raw = cs.add(b"CORRUPT00001", b"x", &Rng(1).text(2000));
        let mut c = client();
        let mut g = gateway(b"");
        let mut armed = true;
        run(
            &mut c,
            &mut cs,
            &mut g,
            &mut gs,
            10_000,
            &mut |dir, chunk| {
                // flip a byte inside the data (after the SOH header)
                if dir && armed {
                    if let Some(i) = chunk.iter().position(|&b| b == 2) {
                        let at = (i + 5 + which * 40).min(chunk.len() - 1);
                        if at > i + 1 {
                            chunk[at] ^= 0x10;
                            armed = false;
                        }
                    }
                }
                true
            },
        );
        assert_eq!(g.state(), State::Failed(Error::BadData), "case {which}");
        assert_eq!(c.state(), State::Failed(Error::Remote), "case {which}");
        assert!(gs.inbox.is_empty() && gs.failed == vec![b"CORRUPT00001".to_vec()]);
        assert!(gs.partial.is_empty(), "damaged bytes kept");
        assert_eq!(cs.outbox.len(), 1, "not confirmed, kept for next time");
        assert!(cs.results.is_empty());
        let _ = raw;
    }
}

#[test]
fn cut_link_then_resume_from_offset() {
    let (mut cs, mut gs) = stores();
    let body = Rng(5).text(20_000);
    let raw = cs.add(b"RESUME000001", b"long one", &body);
    let csize = cs.outbox[0].2.len();
    let mut c = client();
    let mut g = gateway(b"");
    let mut data_seen = 0usize;
    let mut started = false;
    run(
        &mut c,
        &mut cs,
        &mut g,
        &mut gs,
        100_000,
        &mut |dir, chunk| {
            if dir && (started || chunk.contains(&1)) {
                started = true;
                data_seen += chunk.len();
                if data_seen > csize / 2 {
                    return false; // link drops half way
                }
            }
            true
        },
    );
    assert_eq!(c.state(), State::Failed(Error::LinkLost));
    assert_eq!(g.state(), State::Failed(Error::LinkLost));
    let kept = gs
        .partial
        .get(&b"RESUME000001"[..])
        .map(|p| p.len())
        .unwrap_or(0);
    assert!(kept > 1000 && kept < csize, "kept {kept} of {csize}");
    assert!(gs.inbox.is_empty() && cs.outbox.len() == 1);

    // next session: the gateway asks for the rest
    let mut c = client();
    let mut g = gateway(b"");
    let p = run(&mut c, &mut cs, &mut g, &mut gs, 100_000, &mut |_, _| true);
    assert_eq!(
        (c.state(), g.state()),
        (State::Done, State::Done),
        "{}",
        text(g.error_text())
    );
    assert!(
        text(&p.b2a).contains(&format!("FS !{kept}\n")),
        "{}",
        text(&p.b2a)
    );
    assert_eq!(gs.received(b"RESUME000001"), Some(raw));
    // only the rest went over the air the second time
    assert!(
        p.a2b.len() < csize - kept + 400,
        "{} bytes for {} left",
        p.a2b.len(),
        csize - kept
    );
}

#[test]
fn resume_with_damaged_kept_bytes_fails_the_crc() {
    let (mut cs, mut gs) = stores();
    let raw = cs.add(b"STALE0000001", b"s", &Rng(8).text(3000));
    let c_data = cs.outbox[0].2.clone();
    // kept bytes from "an earlier try" with one wrong byte
    let mut kept = c_data[..900].to_vec();
    kept[500] ^= 1;
    gs.partial.insert(b"STALE0000001".to_vec(), kept);
    let mut c = client();
    let mut g = gateway(b"");
    run(&mut c, &mut cs, &mut g, &mut gs, 10_000, &mut |_, _| true);
    assert_eq!(g.state(), State::Failed(Error::BadData));
    assert!(
        gs.partial.is_empty(),
        "thrown away, so the next try starts over"
    );
    // and the next try works from the start
    let mut c = client();
    let mut g = gateway(b"");
    run(&mut c, &mut cs, &mut g, &mut gs, 10_000, &mut |_, _| true);
    assert_eq!(gs.received(b"STALE0000001"), Some(raw));
}

#[test]
fn gateway_refuses_a_wrong_login() {
    let (mut cs, mut gs) = stores();
    cs.password = Some(b"NotTheOne".to_vec());
    cs.add(b"NEVER0000001", b"x", b"should not go\r\n");
    let mut c = client();
    let mut g = gateway(b"90817263");
    run(&mut c, &mut cs, &mut g, &mut gs, 1000, &mut |_, _| true);
    assert_eq!(g.state(), State::Failed(Error::LoginFailed));
    assert_eq!(c.state(), State::Failed(Error::LoginFailed));
    assert!(gs.inbox.is_empty());
}

#[test]
fn silence_times_out_only_while_the_link_is_idle() {
    let mut st = MemStore::default();
    let mut s = client();
    s.start(0, &mut st);
    s.tick(299_000, true);
    assert_eq!(s.state(), State::Handshake);
    // the link still busy sending: no timeout however long
    s.tick(10_000_000, false);
    assert_eq!(s.state(), State::Handshake);
    s.tick(10_299_000, true);
    assert_eq!(s.state(), State::Handshake);
    s.tick(10_300_000, true);
    assert_eq!(s.state(), State::Failed(Error::Timeout));
    assert_eq!(events(&mut s), vec![Event::Failed(Error::Timeout)]);
}

#[test]
fn garbage_never_panics() {
    let mut rng = Rng(11);
    for round in 0..300 {
        let mut st = MemStore {
            password: Some(PASSWORD.to_vec()),
            ..Default::default()
        };
        st.add(b"GARBAGE00001", b"g", b"body\r\n");
        let mut s = if round % 2 == 0 {
            client()
        } else {
            gateway(b"11223344")
        };
        s.start(0, &mut st);
        // a valid start, then junk
        if round % 2 == 0 {
            s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\rCMS>\r", &mut st);
        }
        let mut sum = PropSum::new();
        let mut l = [0u8; 64];
        let n = write_proposal(&mut l, b"JUNKJUNK", 50, 40);
        sum.add_line(&l[..n]);
        for _ in 0..50 {
            let len = (rng.next() % 40) as usize;
            let junk: Vec<u8> = (0..len)
                .map(|_| match rng.next() % 8 {
                    0 => b'\r',
                    1 => 1,
                    2 => 2,
                    3 => 4,
                    4 => b'F',
                    _ => rng.next() as u8,
                })
                .collect();
            s.on_rx(&junk, &mut st);
            drain(&mut s, &mut st);
            s.tick(rng.next() % 1_000_000, rng.next().is_multiple_of(2));
        }
        let _ = sum;
    }
}

#[test]
fn store_write_failure_ends_the_session() {
    let (mut cs, mut gs) = stores();
    cs.add(b"NOROOM000001", b"x", &Rng(2).text(1000));
    gs.fail_writes = true;
    let mut c = client();
    let mut g = gateway(b"");
    run(&mut c, &mut cs, &mut g, &mut gs, 10_000, &mut |_, _| true);
    assert_eq!(g.state(), State::Failed(Error::Store));
    assert_eq!(cs.outbox.len(), 1);
}

#[test]
fn answer_enum_resume_zero_is_accept() {
    // a store answering Resume(0) is the same as Accept on the wire
    let (mut cs, mut gs) = stores();
    let raw = cs.add(b"ZERO00000001", b"z", b"zero offset\r\n");
    gs.partial.insert(b"ZERO00000001".to_vec(), vec![]);
    let mut c = client();
    let mut g = gateway(b"");
    let p = run(&mut c, &mut cs, &mut g, &mut gs, 10_000, &mut |_, _| true);
    assert!(text(&p.b2a).contains("FS +\n"));
    assert_eq!(gs.received(b"ZERO00000001"), Some(raw));
    let _ = Answer::Accept;
}

#[test]
fn start_again_forgets_the_last_session() {
    let mut st = MemStore::default();
    let mut s = client();
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\r;PQ: 11112222\rCMS>\r", &mut st);
    assert_eq!(s.state(), State::Failed(Error::NoPassword));
    // half a line left over must not leak into the next session either
    s.on_rx(b"junk without end", &mut st);
    st.password = Some(PASSWORD.to_vec());
    s.start(1000, &mut st);
    assert_eq!(s.state(), State::Handshake);
    assert!(events(&mut s).is_empty() && s.error_text().is_empty());
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\rCMS>\r", &mut st);
    let l = lines(&drain(&mut s, &mut st));
    assert!(
        !l.iter().any(|x| x.starts_with(";PR")),
        "old challenge kept: {l:?}"
    );
    assert_eq!(l[l.len() - 2], "FF");
    // a new configuration resets too
    let mut cfg = *s.config();
    cfg.set_target(b"N0OTHER");
    s.set_config(cfg);
    assert_eq!(s.state(), State::Idle);
}

#[test]
fn data_whose_length_disagrees_with_the_proposal_is_refused() {
    // Good blocks and CRC, but the proposal's uncompressed size differs
    // from the length inside the compressed data.
    let mut st = MemStore::default();
    let mut s = client();
    s.start(0, &mut st);
    s.on_rx(b"[WL2K-5.0-B2FWIHJM$]\rCMS>\r", &mut st);
    drain(&mut s, &mut st);
    let raw = make_message(b"LENGTH000001", b"L", b"length check\r\n", &[]);
    let c = compress(&raw);
    let p = format!("FC EM LENGTH000001 {} {} 0", raw.len() + 1, c.len());
    let sum = hand_checksum(&[p.as_bytes()]);
    s.on_rx(format!("{p}\rF> {sum}\r").as_bytes(), &mut st);
    drain(&mut s, &mut st);
    s.on_rx(&frame(b"L", 0, &c, 250), &mut st);
    assert_eq!(s.state(), State::Failed(Error::BadData));
    assert!(st.inbox.is_empty() && st.failed == vec![b"LENGTH000001".to_vec()]);
}
