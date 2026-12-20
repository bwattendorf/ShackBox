//! The PC side of the sync against the simulated radio, over TCP on this
//! machine: pairing, pulling each contact once, a dropped link at every
//! point, frames cut short, replays, contacts sent twice, malformed ADIF,
//! a stop part-way through a write, and confirmations back to the radio.

mod common;
use common::*;

use shackbox_sync::session::{check_records, pair, sync, Link, Report};
use shackbox_sync::sim::{Fault, SimRadio};
use shackbox_sync::store::{Pairing, Store};
use shackbox_sync::Error;

const PC_ID: [u8; 8] = *b"SBX-PC01";

use std::net::{TcpListener, TcpStream};
use std::time::Duration;

const RADIO_ID: [u8; 8] = *b"SBXRADIO";
const CODE: &str = "482916";

fn radio(n: u32) -> SimRadio {
    SimRadio::new(RADIO_ID, "N0CALL", contacts(n))
}

/// Run the simulated radio against the PC side over a real TCP
/// connection on this machine. The radio connects, as the real one will.
fn connect<T>(
    radio: SimRadio,
    pc: impl FnOnce(TcpStream) -> T,
) -> (SimRadio, Result<(), shackbox_sync::Error>, T) {
    let l = TcpListener::bind("127.0.0.1:0").unwrap();
    let addr = l.local_addr().unwrap();
    let h = std::thread::spawn(move || {
        let mut r = radio;
        let s = TcpStream::connect(addr).unwrap();
        s.set_read_timeout(Some(Duration::from_secs(10))).unwrap();
        let res = r.run(s);
        (r, res)
    });
    let (s, _) = l.accept().unwrap();
    s.set_read_timeout(Some(Duration::from_secs(10))).unwrap();
    let t = pc(s);
    let (r, res) = h.join().unwrap();
    (r, res, t)
}

/// The contact numbers in a store's log, in file order.
fn ids(store: &shackbox_sync::store::Store) -> Vec<u32> {
    store.contacts().unwrap().iter().map(|q| q.id).collect()
}

/// Pair a fresh radio with `n` contacts; the PC's store and pairing.
fn paired(tmp: &Tmp, n: u32) -> (SimRadio, Store, Pairing) {
    let mut r = radio(n);
    r.code = Some(CODE.into());
    let store = Store::open(tmp.path()).unwrap();
    let (r, res, p) = connect(r, |s| pair(&mut Link::new(s), CODE, PC_ID));
    res.unwrap();
    let p = p.unwrap();
    store.save_pairing(&p).unwrap();
    (r, store, p)
}

fn run_sync(
    r: SimRadio,
    store: &mut Store,
    p: &Pairing,
    chunk: u16,
) -> (SimRadio, Result<(), Error>, Result<Report, Error>) {
    connect(r, |s| sync(&mut Link::new(s), store, p, chunk))
}

#[test]
fn pairing_gives_both_sides_the_same_key_and_the_code_is_used_once() {
    let tmp = Tmp::new();
    let (r, store, p) = paired(&tmp, 3);
    let (pc_id, key) = r.paired.unwrap();
    assert_eq!(pc_id, PC_ID);
    assert_eq!(key, p.key);
    assert_eq!(p.radio_id, RADIO_ID);
    assert_eq!(store.pairing().unwrap(), Some(p.clone()));
    // The code is gone from the radio: pairing again with it is refused.
    let (_, res, got) = connect(r, |s| pair(&mut Link::new(s), CODE, PC_ID));
    assert!(matches!(res, Err(Error::Refused(_))));
    assert!(matches!(got, Err(Error::Refused(_))), "{got:?}");
    // The pairing file never shows the key in its Debug form.
    let dbg = format!("{p:?}");
    assert!(!dbg.contains(&shackbox_sync::hex(&p.key)), "{dbg}");
}

#[test]
fn a_wrong_code_pairs_nothing() {
    let mut r = radio(3);
    r.code = Some(CODE.into());
    let (r, res, got) = connect(r, |s| pair(&mut Link::new(s), "482917", PC_ID));
    assert!(matches!(res, Err(Error::Refused(_))));
    assert!(matches!(got, Err(Error::Refused(_))), "{got:?}");
    assert!(r.paired.is_none());
}

#[test]
fn a_radio_answer_under_another_key_is_not_a_pairing() {
    let mut r = radio(3);
    r.code = Some(CODE.into());
    r.fault = Fault::BadPairedProof;
    let (_, _, got) = connect(r, |s| pair(&mut Link::new(s), CODE, PC_ID));
    assert!(matches!(got, Err(Error::Refused(_))), "{got:?}");
}

#[test]
fn sync_pulls_every_contact_once_in_pieces_and_then_only_new_ones() {
    let tmp = Tmp::new();
    let (r, mut store, p) = paired(&tmp, 40);
    let (mut r, res, rep) = run_sync(r, &mut store, &p, 512);
    res.unwrap();
    let rep = rep.unwrap();
    assert!(
        rep.frames > 3,
        "small chunks: several frames, got {}",
        rep.frames
    );
    assert_eq!(rep.stored, 40);
    assert_eq!(rep.offer, Some((1, 40, 40)));
    assert_eq!(ids(&store), (1..=40).collect::<Vec<_>>());
    assert_eq!(r.marker, 40, "the radio's marker follows the ACKs");

    // Nothing new: no RECORDS at all.
    let (rr, res, rep) = run_sync(r, &mut store, &p, 512);
    res.unwrap();
    assert_eq!((rep.as_ref().unwrap().frames, rep.unwrap().stored), (0, 0));
    r = rr;

    // Five more logged on the radio: only those come.
    r.log.extend((41..=45).map(contact));
    let (r, res, rep) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    assert_eq!(rep.unwrap().stored, 5);
    assert_eq!(ids(&store), (1..=45).collect::<Vec<_>>());
    assert_eq!(r.marker, 45);

    // The records are kept as the radio wrote them.
    let text = std::fs::read_to_string(store.log_path()).unwrap();
    assert_eq!(text.matches("<EOR>").count(), 45);
    assert_eq!(text.matches("<STATION_CALLSIGN:6>N0CALL").count(), 45);
}

#[test]
fn a_store_reopened_keeps_its_marker() {
    let tmp = Tmp::new();
    let (r, mut store, p) = paired(&tmp, 12);
    let (r, res, _) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    drop(store);
    let mut store = Store::open(tmp.path()).unwrap();
    assert_eq!(store.state.marker, 12);
    let (_, res, rep) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    assert_eq!(rep.unwrap().stored, 0);
}

/// Frames a full pull of `n` contacts takes at `chunk`.
fn frames_needed(n: u32, chunk: u16) -> u32 {
    let tmp = Tmp::new();
    let (r, mut store, p) = paired(&tmp, n);
    let (_, _, rep) = run_sync(r, &mut store, &p, chunk);
    rep.unwrap().frames
}

/// After a failed session the log is 1..=k with no gaps or repeats, and
/// the radio's marker never passes what the PC stored.
fn check_prefix(store: &Store, r: &SimRadio) {
    let got = ids(store);
    let k = got.len() as u32;
    assert_eq!(got, (1..=k).collect::<Vec<_>>());
    assert_eq!(store.state.marker, k);
    assert!(r.marker <= k, "radio marker {} above PC's {}", r.marker, k);
}

fn resume_and_finish(r: SimRadio, store: &mut Store, p: &Pairing, n: u32) {
    let mut r = r;
    r.fault = Fault::None;
    let (r, res, rep) = run_sync(r, store, p, 512);
    res.unwrap();
    rep.unwrap();
    assert_eq!(ids(store), (1..=n).collect::<Vec<_>>());
    assert_eq!(r.marker, n);
}

#[test]
fn a_link_dropped_after_any_frame_loses_nothing_and_doubles_nothing() {
    let n = 30;
    let frames = frames_needed(n, 512);
    assert!(frames >= 4);
    for k in 1..=frames {
        let tmp = Tmp::new();
        let (mut r, mut store, p) = paired(&tmp, n);
        r.fault = Fault::DropAfterRecords(k);
        let (r, _, rep) = run_sync(r, &mut store, &p, 512);
        assert!(matches!(rep, Err(Error::Closed)), "frame {k}: {rep:?}");
        check_prefix(&store, &r);
        // The PC stored the dropped frame's contacts before the link went:
        // the radio never got that ACK, but the next session asks from the
        // PC's marker, so they are not sent again.
        assert!(store.state.marker > r.marker, "frame {k}");
        resume_and_finish(r, &mut store, &p, n);
    }
}

#[test]
fn a_frame_cut_short_is_not_stored_and_comes_again() {
    let n = 30;
    let frames = frames_needed(n, 512);
    for k in 1..=frames {
        let tmp = Tmp::new();
        let (mut r, mut store, p) = paired(&tmp, n);
        r.fault = Fault::CutRecords(k);
        let (r, _, rep) = run_sync(r, &mut store, &p, 512);
        assert!(matches!(rep, Err(Error::Closed)), "frame {k}: {rep:?}");
        check_prefix(&store, &r);
        assert_eq!(
            store.state.marker, r.marker,
            "frame {k}: nothing of the cut frame kept"
        );
        resume_and_finish(r, &mut store, &p, n);
    }
}

#[test]
fn a_replayed_frame_ends_the_session_and_is_not_stored_twice() {
    for k in 1..=3 {
        let tmp = Tmp::new();
        let (mut r, mut store, p) = paired(&tmp, 30);
        r.fault = Fault::ReplayRecords(k);
        let (r, _, rep) = run_sync(r, &mut store, &p, 512);
        match rep {
            Err(Error::Protocol(s)) => assert!(s.contains("Replay"), "{s}"),
            other => panic!("frame {k}: {other:?}"),
        }
        check_prefix(&store, &r);
        resume_and_finish(r, &mut store, &p, 30);
    }
}

#[test]
fn contacts_sent_again_in_a_new_frame_are_skipped() {
    let tmp = Tmp::new();
    let (mut r, mut store, p) = paired(&tmp, 30);
    r.fault = Fault::ResendFromStart(2);
    let (r, res, rep) = run_sync(r, &mut store, &p, 512);
    res.unwrap();
    let rep = rep.unwrap();
    assert!(rep.already > 0, "{rep:?}");
    assert_eq!(rep.stored, 30);
    assert_eq!(ids(&store), (1..=30).collect::<Vec<_>>());
    assert_eq!(r.marker, 30);
}

#[test]
fn a_radio_that_only_resends_is_dropped() {
    let tmp = Tmp::new();
    let (r, mut store, p) = paired(&tmp, 30);
    let (mut r, res, _) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    // One more contact offered, but every answer starts from contact 1.
    r.log.push(contact(31));
    r.fault = Fault::AlwaysFromStart;
    let (_, _, rep) = run_sync(r, &mut store, &p, 256);
    match rep {
        Err(Error::Protocol(s)) => assert!(s.contains("already has"), "{s}"),
        other => panic!("{other:?}"),
    }
    assert_eq!(ids(&store), (1..=30).collect::<Vec<_>>());
}

fn malformed(bytes: &[u8]) -> (Error, SimRadio, Store, Pairing, Tmp) {
    let tmp = Tmp::new();
    let (mut r, mut store, p) = paired(&tmp, 8);
    r.fault = Fault::Malformed(1, bytes.to_vec());
    let (r, radio_res, rep) = run_sync(r, &mut store, &p, 4000);
    // The radio was told: ERROR 1.
    match radio_res {
        Err(Error::Refused(s)) => assert!(s.contains("ERROR 1"), "{s}"),
        other => panic!("radio: {other:?}"),
    }
    (rep.unwrap_err(), r, store, p, tmp)
}

#[test]
fn malformed_adif_is_refused_whole_and_the_pull_resumes() {
    let rec = |id: &str, call: &str| {
        format!(
            "<CALL:{}>{call} <QSO_DATE:8>20261201 <TIME_ON:6>100000 <BAND:3>20M <MODE:3>FT8 <APP_SHACKBOX_ID:{}>{id} <EOR>\n",
            call.len(),
            id.len()
        )
    };
    let cases: Vec<(&str, Vec<u8>)> = vec![
        ("not ADIF", b"hello radio".to_vec()),
        ("empty", Vec::new()),
        (
            "no EOR",
            rec("1", "K1ABC").replace("<EOR>", "").into_bytes(),
        ),
        (
            "cut mid-record",
            format!("{}{}", rec("1", "K1ABC"), "<CALL:5>K1A").into_bytes(),
        ),
        ("length past the end", b"<CALL:50>K1ABC <EOR>".to_vec()),
        (
            "no number",
            rec("1", "K1ABC")
                .replace("<APP_SHACKBOX_ID:1>1 ", "")
                .into_bytes(),
        ),
        (
            "no call",
            rec("1", "K1ABC").replace("<CALL:5>K1ABC ", "").into_bytes(),
        ),
        ("number outside the frame", rec("99", "K1ABC").into_bytes()),
        (
            "out of order",
            format!("{}{}", rec("2", "K1ABC"), rec("1", "K1ABC")).into_bytes(),
        ),
        (
            "repeated number",
            format!("{}{}", rec("1", "K1ABC"), rec("1", "K1ABC")).into_bytes(),
        ),
        // A good record, but the frame says it runs to 8.
        ("last does not match", rec("1", "K1ABC").into_bytes()),
    ];
    for (what, bytes) in cases {
        let (err, r, mut store, p, _tmp) = malformed(&bytes);
        match &err {
            Error::Protocol(s) => assert!(s.contains("malformed"), "{what}: {s}"),
            other => panic!("{what}: {other:?}"),
        }
        assert_eq!(store.state.marker, 0, "{what}");
        assert!(ids(&store).is_empty(), "{what}");
        assert_eq!(r.marker, 0, "{what}");
        resume_and_finish(r, &mut store, &p, 8);
    }
}

#[test]
fn check_records_never_panics_on_junk() {
    let mut seed = 0x1234_5678u32;
    let mut rnd = || {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        seed
    };
    let good =
        b"\0\0\0\x01\0\0\0\x01<CALL:5>K1ABC <QSO_DATE:8>20261201 <APP_SHACKBOX_ID:1>1 <EOR>\n";
    assert!(check_records(good, 0).is_ok());
    assert_eq!(check_records(good, 1).unwrap().already, 1);
    for _ in 0..20000 {
        let mut b = good.to_vec();
        for _ in 0..(rnd() % 4 + 1) {
            let i = rnd() as usize % b.len();
            b[i] = rnd() as u8;
        }
        let cut = rnd() as usize % (b.len() + 1);
        let _ = check_records(&b[..cut], rnd() % 3);
    }
}

#[test]
fn a_stop_between_the_log_and_the_state_file_is_recovered() {
    let tmp = Tmp::new();
    let (r, mut store, p) = paired(&tmp, 20);
    let (mut r, res, _) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    drop(store);
    // As if the program stopped after appending but before state.txt:
    // the state says 0, and half a record trails the log.
    std::fs::write(tmp.path().join("state.txt"), "marker 0\n").unwrap();
    let mut log = std::fs::OpenOptions::new()
        .append(true)
        .open(tmp.path().join("log.adi"))
        .unwrap();
    use std::io::Write;
    log.write_all(b"<CALL:5>K1ABC <QSO_DATE:8>2026").unwrap();
    drop(log);
    let mut store = Store::open(tmp.path()).unwrap();
    assert_eq!(store.state.marker, 20, "marker from the log itself");
    assert_eq!(ids(&store), (1..=20).collect::<Vec<_>>());
    let text = std::fs::read_to_string(store.log_path()).unwrap();
    assert!(
        text.trim_end().ends_with("<EOR>"),
        "the cut record is dropped"
    );
    // The radio (which saw every ACK) has more; the pull carries on.
    r.log.extend((21..=25).map(contact));
    let (_, res, rep) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    assert_eq!(rep.unwrap().stored, 5);
    assert_eq!(ids(&store), (1..=25).collect::<Vec<_>>());
}

#[test]
fn a_log_out_of_order_is_reported_not_rewritten() {
    let tmp = Tmp::new();
    std::fs::write(
        tmp.path().join("log.adi"),
        "<CALL:5>K1ABC <QSO_DATE:8>20261201 <APP_SHACKBOX_ID:1>2 <EOR>\n<CALL:5>K1ABC <QSO_DATE:8>20261201 <APP_SHACKBOX_ID:1>1 <EOR>\n",
    )
    .unwrap();
    assert!(matches!(Store::open(tmp.path()), Err(Error::Store(_))));
}

#[test]
fn confirmations_reach_the_radio_once_it_answers_done() {
    let tmp = Tmp::new();
    let (r, mut store, p) = paired(&tmp, 10);
    let (mut r, res, _) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    store.queue_confirm(3, awards::QSL_LOTW);
    store.queue_confirm(7, awards::QSL_LOTW | awards::QSL_EQSL);
    store.save().unwrap();

    // The radio takes CONFIRM and DONE but closes without answering: the
    // PC keeps them waiting.
    r.fault = Fault::NoDoneReply;
    let (mut r, _, rep) = run_sync(r, &mut store, &p, 4000);
    assert!(matches!(rep, Err(Error::Closed)), "{rep:?}");
    assert_eq!(store.state.pending.len(), 2);

    r.fault = Fault::None;
    let (r, res, rep) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    assert_eq!(rep.unwrap().confirms, 2);
    assert!(store.state.pending.is_empty());
    assert_eq!(r.confirms.get(&3), Some(&awards::QSL_LOTW));
    assert_eq!(
        r.confirms.get(&7),
        Some(&(awards::QSL_LOTW | awards::QSL_EQSL))
    );
    let q7 = r.log.iter().find(|q| q.id == 7).unwrap();
    assert_eq!(q7.qsl, awards::QSL_LOTW | awards::QSL_EQSL);
    // Delivered ones are not queued again.
    store.queue_confirm(3, awards::QSL_LOTW);
    assert!(store.state.pending.is_empty());
    // More than one CONFIRM frame's worth (255 a frame).
    let mut r = r;
    r.log.extend((11..=400).map(contact));
    let (r, res, _) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    for id in 1..=400 {
        store.queue_confirm(id, awards::QSL_CARD);
    }
    let (r, res, rep) = run_sync(r, &mut store, &p, 4000);
    res.unwrap();
    assert_eq!(rep.unwrap().confirms, 400);
    assert_eq!(r.confirms.len(), 400);
}

#[test]
fn sync_refuses_another_radio_and_a_radio_paired_elsewhere() {
    let tmp = Tmp::new();
    let (r, mut store, p) = paired(&tmp, 5);
    // A different radio id than the one paired.
    let mut other = SimRadio::new(*b"OTHERRAD", "N0CALL", contacts(5));
    other.paired = r.paired;
    let (_, _, rep) = run_sync(other, &mut store, &p, 4000);
    assert!(matches!(rep, Err(Error::Refused(_))), "{rep:?}");
    // The same radio, but paired with another PC since: it closes at AUTH.
    let mut r = r;
    r.paired = Some((*b"OTHER-PC", [9u8; 32]));
    let (_, _, rep) = run_sync(r, &mut store, &p, 4000);
    assert!(matches!(rep, Err(Error::Refused(_))), "{rep:?}");
    // A radio that says it is not paired at all.
    let (_, _, rep) = run_sync(radio(5), &mut store, &p, 4000);
    assert!(matches!(rep, Err(Error::Refused(_))), "{rep:?}");
    assert!(ids(&store).is_empty());
}

/// The program itself: `pair` then `listen --once` against the simulated
/// radio on this machine.
#[test]
fn the_program_pairs_and_pulls() {
    use std::time::Instant;
    let tmp = Tmp::new();
    let port = TcpListener::bind("127.0.0.1:0")
        .unwrap()
        .local_addr()
        .unwrap()
        .port();
    std::fs::write(
        tmp.path().join("config.txt"),
        format!("my_call = N0CALL\nport = {port}\nbind = 127.0.0.1\n"),
    )
    .unwrap();
    let start = |args: &[&str]| {
        std::process::Command::new(env!("CARGO_BIN_EXE_shackbox-sync"))
            .arg("--home")
            .arg(tmp.path())
            .args(args)
            .stdout(std::process::Stdio::piped())
            .spawn()
            .unwrap()
    };
    let dial = || {
        let t = Instant::now();
        loop {
            if let Ok(s) = TcpStream::connect(("127.0.0.1", port)) {
                s.set_read_timeout(Some(Duration::from_secs(10))).unwrap();
                return s;
            }
            assert!(
                t.elapsed() < Duration::from_secs(20),
                "program never listened"
            );
            std::thread::sleep(Duration::from_millis(50));
        }
    };
    let mut r = radio(25);
    r.code = Some(CODE.into());
    let child = start(&["pair", "--code", CODE]);
    r.run(dial()).unwrap();
    let out = child.wait_with_output().unwrap();
    let text = String::from_utf8_lossy(&out.stdout);
    assert!(out.status.success(), "{text}");
    let fp = awards::sync::proto::fingerprint(&r.paired.unwrap().1);
    assert!(text.contains(&format!("fingerprint {fp:08x}")), "{text}");

    let child = start(&["listen", "--once"]);
    r.run(dial()).unwrap();
    let out = child.wait_with_output().unwrap();
    let text = String::from_utf8_lossy(&out.stdout);
    assert!(text.contains("stored 25 new contact(s)"), "{text}");
    assert_eq!(r.marker, 25);
    let store = Store::open(tmp.path()).unwrap();
    assert_eq!(ids(&store), (1..=25).collect::<Vec<_>>());
}
