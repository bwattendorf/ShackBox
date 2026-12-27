//! The JS8 store-and-forward inbox and relay (`crates/js8/src/inbox.rs`).
//!
//! Made-up Q-prefix calls only. The first group of tests feeds the text a
//! completed message renders to; the last drives the real pipeline
//! (build_frames -> unpack -> render -> assemble) so the parse is checked
//! against what the receiver actually produces.

use js8::assemble::{Assembler, Piece};
use js8::code::Frame;
use js8::inbox::{Action, Entry, Inbox, FLAG_DELIVERED};
use js8::message::{self, build_frames, Message, Outgoing};
use js8::text::Text;
use js8::Submode;

type Box8 = Inbox<8>;

fn body_of(e: &Entry) -> &str {
    e.body.as_str()
}

#[test]
fn a_msg_to_us_is_stored_for_us() {
    let mut ib = Box8::new();
    let a = ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG HELLO FROM ME", 100);
    assert_eq!(a, Action::Stored(0));
    assert_eq!(ib.len(), 1);
    let e = ib.get(0).unwrap();
    assert_eq!(e.to.as_str(), "Q2BBB");
    assert_eq!(e.from.as_str(), "Q1AAA");
    assert_eq!(body_of(e), "HELLO FROM ME");
    assert_eq!(e.utc_s, 100);
    assert_eq!(e.flags, 0);
}

#[test]
fn a_msg_to_a_third_station_is_stored_for_that_station() {
    let mut ib = Box8::new();
    let a = ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG TO: Q3CCC CALL ME ON 20M", 50);
    assert_eq!(a, Action::Stored(0));
    let e = ib.get(0).unwrap();
    assert_eq!(e.to.as_str(), "Q3CCC");
    assert_eq!(e.from.as_str(), "Q1AAA");
    assert_eq!(body_of(e), "CALL ME ON 20M");
    // The note is held FOR Q3CCC, not for us.
    assert_eq!(ib.for_call(b"Q3CCC").count(), 1);
    assert_eq!(ib.for_call(b"Q2BBB").count(), 0);
}

#[test]
fn a_query_asks_for_the_senders_messages() {
    let mut ib = Box8::new();
    // One note is waiting for Q3CCC.
    ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG TO: Q3CCC WELCOME BACK", 10);
    // Q3CCC asks us whether we hold anything.
    let a = ib.handle(b"Q2BBB", b"Q3CCC: Q2BBB QUERY MSGS", 20);
    match a {
        Action::Query(who) => assert_eq!(who.as_str(), "Q3CCC"),
        other => panic!("{other:?}"),
    }
    // The app lists and delivers them.
    let idx: Vec<usize> = ib.for_call(b"Q3CCC").collect();
    assert_eq!(idx, vec![0]);
    let mut out: Text<160> = Text::new();
    assert!(ib.deliver_text(idx[0], &mut out));
    assert_eq!(out.as_str(), "Q3CCC MSG WELCOME BACK");
    ib.mark_delivered(idx[0]);
    assert_eq!(ib.get(0).unwrap().flags & FLAG_DELIVERED, FLAG_DELIVERED);
}

#[test]
fn query_msgs_with_a_question_mark_is_the_same() {
    let mut ib = Box8::new();
    let a = ib.handle(b"Q2BBB", b"Q3CCC: Q2BBB QUERY MSGS?", 20);
    assert!(matches!(a, Action::Query(_)));
}

#[test]
fn a_relay_hands_back_the_next_hop_and_text() {
    let mut ib = Box8::new();
    let a = ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB> Q3CCC PASS THIS ON", 0);
    match a {
        Action::Relay(t) => assert_eq!(t.as_str(), "Q3CCC PASS THIS ON"),
        other => panic!("{other:?}"),
    }
    // A relay stores nothing and keys nothing itself.
    assert_eq!(ib.len(), 0);
}

#[test]
fn messages_not_directed_at_us_are_ignored() {
    let mut ib = Box8::new();
    assert_eq!(
        ib.handle(b"Q2BBB", b"Q1AAA: Q9ZZZ MSG NOT FOR US", 0),
        Action::Ignore
    );
    assert_eq!(
        ib.handle(b"Q2BBB", b"Q1AAA: Q9ZZZ> Q3CCC RELAY ELSEWHERE", 0),
        Action::Ignore
    );
    assert_eq!(
        ib.handle(b"Q2BBB", b"Q1AAA: Q9ZZZ QUERY MSGS", 0),
        Action::Ignore
    );
    assert_eq!(ib.len(), 0);
}

#[test]
fn the_to_match_ignores_case() {
    let mut ib = Box8::new();
    assert_eq!(
        ib.handle(b"q2bbb", b"Q1AAA: Q2BBB MSG HI", 0),
        Action::Stored(0)
    );
}

#[test]
fn plain_chatter_and_other_commands_are_ignored() {
    let mut ib = Box8::new();
    assert_eq!(
        ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB SNR -10", 0),
        Action::Ignore
    );
    assert_eq!(
        ib.handle(b"Q2BBB", b"Q1AAA: @ALLCALL CQ CQ CQ", 0),
        Action::Ignore
    );
    assert_eq!(
        ib.handle(b"Q2BBB", b"just some text with no colon", 0),
        Action::Ignore
    );
    assert_eq!(ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG", 0), Action::Ignore); // empty body
    assert_eq!(
        ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG TO: Q3CCC", 0),
        Action::Ignore
    ); // no text
    assert_eq!(ib.len(), 0);
}

#[test]
fn an_identical_repeat_is_not_stored_twice() {
    let mut ib = Box8::new();
    let a = ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG HELLO", 1);
    let b = ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG HELLO", 9);
    assert_eq!(a, Action::Stored(0));
    assert_eq!(b, Action::Stored(0));
    assert_eq!(ib.len(), 1);
    // The first time's timestamp is kept.
    assert_eq!(ib.get(0).unwrap().utc_s, 1);
}

#[test]
fn full_inbox_replaces_the_oldest_delivered_first() {
    let mut ib: Inbox<2> = Inbox::new();
    ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG ONE", 10);
    ib.handle(b"Q1AAA", b"Q4DDD: Q1AAA MSG TWO", 20); // for Q1AAA? no: to=Q1AAA, mycall Q1AAA
                                                      // Both slots used. Mark the newer delivered, then store a third:
                                                      // the delivered one goes first even though it is newer.
    ib.mark_delivered(1);
    let a = ib.handle(b"Q2BBB", b"Q5EEE: Q2BBB MSG THREE", 30);
    assert_eq!(ib.len(), 2);
    match a {
        Action::Stored(i) => assert_eq!(body_of(ib.get(i).unwrap()), "THREE"),
        other => panic!("{other:?}"),
    }
    // "ONE" (older but not delivered) survived; "TWO" (delivered) was dropped.
    let bodies: Vec<&str> = (0..ib.len()).map(|i| body_of(ib.get(i).unwrap())).collect();
    assert!(bodies.contains(&"ONE"));
    assert!(bodies.contains(&"THREE"));
    assert!(!bodies.contains(&"TWO"));
}

#[test]
fn remove_shifts_the_rest_down() {
    let mut ib = Box8::new();
    ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG A", 1);
    ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG B", 2);
    ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG C", 3);
    ib.remove(1);
    assert_eq!(ib.len(), 2);
    assert_eq!(body_of(ib.get(0).unwrap()), "A");
    assert_eq!(body_of(ib.get(1).unwrap()), "C");
    ib.remove(9); // out of range: no change, no panic
    assert_eq!(ib.len(), 2);
}

#[test]
fn a_long_note_is_truncated_not_overflowed() {
    let mut ib = Box8::new();
    let long = [b'X'; 300];
    let mut text = b"Q1AAA: Q2BBB MSG ".to_vec();
    text.extend_from_slice(&long);
    ib.handle(b"Q2BBB", &text, 0);
    assert_eq!(ib.get(0).unwrap().body.len(), js8::inbox::BODY);
}

#[test]
fn save_and_load_round_trip() {
    let mut ib = Box8::new();
    ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG FIRST NOTE", 100);
    ib.handle(b"Q2BBB", b"Q4DDD: Q2BBB MSG TO: Q3CCC SECOND", 200);
    ib.mark_delivered(0);
    let mut buf = [0u8; 4096];
    let n = ib.save(&mut buf);
    assert_eq!(n, ib.save_len());
    assert!(n > 0);

    let mut ib2 = Box8::new();
    assert!(ib2.load(&buf[..n]));
    assert_eq!(ib2.len(), 2);
    assert_eq!(ib2.get(0).unwrap(), ib.get(0).unwrap());
    assert_eq!(ib2.get(1).unwrap(), ib.get(1).unwrap());
    assert_eq!(ib2.get(0).unwrap().flags & FLAG_DELIVERED, FLAG_DELIVERED);
}

#[test]
fn a_damaged_file_loads_as_empty() {
    let mut ib = Box8::new();
    ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG NOTE", 1);
    let mut buf = [0u8; 4096];
    let n = ib.save(&mut buf);

    // Wrong magic.
    let mut bad = buf;
    bad[0] = b'X';
    let mut r = Box8::new();
    assert!(!r.load(&bad[..n]));
    assert_eq!(r.len(), 0);

    // A flipped CRC byte.
    let mut bad = buf;
    bad[n - 1] ^= 0xFF;
    let mut r = Box8::new();
    assert!(!r.load(&bad[..n]));
    assert_eq!(r.len(), 0);

    // Too short, empty, and a count that does not fit.
    assert!(!Box8::new().load(&[]));
    assert!(!Box8::new().load(&buf[..4]));
}

#[test]
fn save_refuses_a_small_buffer() {
    let mut ib = Box8::new();
    ib.handle(b"Q2BBB", b"Q1AAA: Q2BBB MSG NOTE", 1);
    let mut small = [0u8; 8];
    assert_eq!(ib.save(&mut small), 0);
}

#[test]
fn an_empty_inbox_saves_and_loads() {
    let ib = Box8::new();
    let mut buf = [0u8; 64];
    let n = ib.save(&mut buf);
    assert!(n > 0);
    let mut r = Box8::new();
    assert!(r.load(&buf[..n]));
    assert_eq!(r.len(), 0);
}

// --- end to end: the real pipeline ----------------------------------------

/// The text a completed message of `line`, sent by `mycall`, renders to
/// when received: build its frames (Normal, Huffman text, no dictionary),
/// read each back, render it, and join them as the receiver does.
fn completed(mycall: &[u8], line: &[u8]) -> String {
    let msg = Outgoing {
        mycall,
        mygrid: b"",
        selected: b"",
        text: line,
        force_identify: false,
        force_data: false,
        sub: Submode::Normal,
    };
    let mut frames = [Frame::default(); 16];
    let n = build_frames::<&[u8]>(&msg, None, &mut frames).expect("frames");
    let mut asm: Assembler<4> = Assembler::new(300);
    let mut out = String::new();
    for f in &frames[..n] {
        let m = message::unpack_nodict(f).expect("a readable frame");
        let piece = match m {
            Message::Text { .. } | Message::NeedsDict => Piece::Text,
            _ => Piece::Header,
        };
        let mut t: Text<512> = Text::new();
        message::render(&m, &mut t);
        let ev = asm.push(0, 1000.0, f.kind, piece, t.as_bytes());
        if ev == js8::assemble::Event::Complete {
            out = asm.done().as_str().to_string();
        }
    }
    out
}

#[test]
fn end_to_end_msg_to_a_third_station() {
    // Q1AAA sends a MSG TO:Q3CCC, directed at us (Q2BBB).
    let text = completed(b"Q1AAA", b"Q2BBB MSG TO:Q3CCC MEET AT NOON");
    let mut ib = Box8::new();
    let a = ib.handle(b"Q2BBB", text.as_bytes(), 42);
    assert_eq!(a, Action::Stored(0), "assembled: {text:?}");
    let e = ib.get(0).unwrap();
    assert_eq!(e.to.as_str(), "Q3CCC");
    assert_eq!(e.from.as_str(), "Q1AAA");
    assert_eq!(body_of(e), "MEET AT NOON");
}

#[test]
fn end_to_end_plain_msg_and_query() {
    let text = completed(b"Q1AAA", b"Q2BBB MSG SEE YOU TONIGHT");
    let mut ib = Box8::new();
    assert_eq!(
        ib.handle(b"Q2BBB", text.as_bytes(), 1),
        Action::Stored(0),
        "{text:?}"
    );
    assert_eq!(body_of(ib.get(0).unwrap()), "SEE YOU TONIGHT");

    let q = completed(b"Q3CCC", b"Q2BBB QUERY MSGS?");
    assert!(
        matches!(ib.handle(b"Q2BBB", q.as_bytes(), 2), Action::Query(_)),
        "{q:?}"
    );
}

#[test]
fn end_to_end_relay() {
    let text = completed(b"Q1AAA", b"Q2BBB>Q3CCC RELAY ME");
    let mut ib = Box8::new();
    match ib.handle(b"Q2BBB", text.as_bytes(), 0) {
        Action::Relay(t) => {
            assert!(
                t.as_str().starts_with("Q3CCC"),
                "{:?} from {text:?}",
                t.as_str()
            );
            assert!(t.as_str().contains("RELAY ME"));
        }
        other => panic!("{other:?} from {text:?}"),
    }
}
