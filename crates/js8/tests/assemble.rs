//! Joining frames into messages.

use js8::assemble::{Assembler, Event, Piece};
use js8::code::{FIRST, LAST};

#[test]
fn a_single_frame_message_completes_at_once() {
    let mut a: Assembler<4> = Assembler::new(60);
    let e = a.push(
        15,
        1000.0,
        FIRST | LAST,
        Piece::Header,
        b"W1BAW: @ALLCALL CQ CQ CQ HM50",
    );
    assert_eq!(e, Event::Complete);
    assert_eq!(a.done().as_str(), "W1BAW: @ALLCALL CQ CQ CQ HM50");
    assert_eq!(a.pending().count(), 0);
}

#[test]
fn frames_join_by_frequency_and_two_messages_stay_apart() {
    let mut a: Assembler<4> = Assembler::new(60);
    assert_eq!(
        a.push(15, 1000.0, FIRST, Piece::Header, b"W1BAW: QA1BC"),
        Event::Open
    );
    assert_eq!(
        a.push(15, 1600.0, FIRST, Piece::Text, b"QB2DEF: HELLO "),
        Event::Open
    );
    assert_eq!(a.push(30, 1003.0, 0, Piece::Text, b"HOW ARE "), Event::Open);
    assert_eq!(
        a.push(30, 1598.0, LAST, Piece::Text, b"THERE"),
        Event::Complete
    );
    assert_eq!(a.done().as_str(), "QB2DEF: HELLO THERE");
    assert_eq!(
        a.push(45, 997.0, LAST, Piece::Text, b"YOU"),
        Event::Complete
    );
    assert_eq!(a.done().as_str(), "W1BAW: QA1BC HOW ARE YOU");
}

#[test]
fn a_frame_far_off_frequency_or_late_is_an_orphan() {
    let mut a: Assembler<4> = Assembler::new(60);
    a.push(15, 1000.0, FIRST, Piece::Header, b"W1BAW: QA1BC");
    assert_eq!(
        a.push(30, 1020.0, 0, Piece::Text, b"ELSEWHERE "),
        Event::Orphan
    );
    // 100 s later the first is gone.
    assert_eq!(
        a.push(130, 1000.0, LAST, Piece::Text, b"LATE"),
        Event::Complete
    );
    assert_eq!(a.done().as_str(), "LATE");
    a.expire(1000);
    assert_eq!(a.pending().count(), 0);
}

#[test]
fn a_new_first_frame_restarts_the_message() {
    let mut a: Assembler<2> = Assembler::new(60);
    a.push(15, 1000.0, FIRST, Piece::Text, b"LOST ");
    a.push(30, 1000.0, FIRST, Piece::Text, b"NEW ");
    assert_eq!(
        a.push(45, 1000.0, LAST, Piece::Text, b"ONE"),
        Event::Complete
    );
    assert_eq!(a.done().as_str(), "NEW ONE");
}

#[test]
fn when_full_the_oldest_message_gives_way() {
    let mut a: Assembler<2> = Assembler::new(600);
    a.push(10, 500.0, FIRST, Piece::Text, b"A ");
    a.push(20, 900.0, FIRST, Piece::Text, b"B ");
    a.push(30, 1300.0, FIRST, Piece::Text, b"C ");
    let open: Vec<f32> = a.pending().map(|p| p.0).collect();
    assert_eq!(open.len(), 2);
    assert!(!open.contains(&500.0));
}
