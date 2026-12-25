//! Conversation threads per correspondent over the message inbox/outbox:
//! grouping, ordering, unread counts, and what a thread leaves out
//! (bulletins, announcements and ALL/QST/CQ group messages). Made-up
//! calls only; nothing transmits.
use aprs::msgbox::{Call, MsgBox, OutState, THREADS_MAX};

const ME: &[u8] = b"W1BAW-9";
const A: &[u8] = b"N0CALL-7";
const B: &[u8] = b"K1ABC-1";

fn mb() -> MsgBox {
    let mut b = MsgBox::new();
    assert!(b.set_call(ME));
    b
}

fn call(s: &[u8]) -> Call {
    Call::new(s).unwrap()
}

/// Send a numbered message from `src` to us.
fn rx(b: &mut MsgBox, src: &[u8], info: &str, now: u32) {
    b.receive(src, info.as_bytes(), now);
}

#[test]
fn empty_box_has_no_threads() {
    let b = mb();
    assert_eq!(b.thread_count(), 0);
    assert_eq!(b.thread_call(0), None);
    assert_eq!(b.thread_len(&call(A)), 0);
    assert_eq!(b.thread_item(&call(A), 0), None);
}

#[test]
fn a_thread_merges_both_directions_oldest_first() {
    let mut b = mb();
    // Interleave sends and receives so seq order is in <- out <- in <- out.
    rx(&mut b, A, ":W1BAW-9  :hi there{01", 1_000); // in, seq s1
    b.send(A, b"hello back", 2_000).unwrap(); //        out, seq later
    rx(&mut b, A, ":W1BAW-9  :how are you{02", 3_000); // in
    b.send(A, b"doing well", 4_000).unwrap(); //        out

    assert_eq!(b.thread_count(), 1);
    assert_eq!(b.thread_call(0), Some(call(A)));
    assert_eq!(b.thread_len(&call(A)), 4);

    let who = call(A);
    let it0 = b.thread_item(&who, 0).unwrap();
    let it1 = b.thread_item(&who, 1).unwrap();
    let it2 = b.thread_item(&who, 2).unwrap();
    let it3 = b.thread_item(&who, 3).unwrap();
    // Oldest first, strictly increasing seq.
    assert!(it0.seq < it1.seq && it1.seq < it2.seq && it2.seq < it3.seq);
    // Direction alternates in <- out <- in <- out as fed.
    assert_eq!(
        [it0.outgoing, it1.outgoing, it2.outgoing, it3.outgoing],
        [false, true, false, true]
    );
    assert_eq!(it0.text.as_bytes(), b"hi there");
    assert_eq!(it1.text.as_bytes(), b"hello back");
    // Incoming carries its arrival time; outgoing keeps none.
    assert_eq!(it0.at, 1_000);
    assert_eq!(it1.at, 0);
    // Outgoing carries a state; incoming does not.
    assert!(it0.state.is_none());
    assert!(matches!(
        it1.state,
        Some(OutState::Queued | OutState::Waiting)
    ));
    let _ = it3;
    assert_eq!(b.thread_item(&who, 4), None);
}

#[test]
fn newest_activity_first_across_correspondents() {
    let mut b = mb();
    rx(&mut b, A, ":W1BAW-9  :first from A{01", 1_000);
    rx(&mut b, B, ":W1BAW-9  :first from B{01", 2_000);
    // A is oldest so far, B newest.
    assert_eq!(b.thread_count(), 2);
    assert_eq!(b.thread_call(0), Some(call(B)));
    assert_eq!(b.thread_call(1), Some(call(A)));
    // A new word with A moves A to the front.
    b.send(A, b"reply to A", 3_000).unwrap();
    assert_eq!(b.thread_call(0), Some(call(A)));
    assert_eq!(b.thread_call(1), Some(call(B)));
    assert_eq!(b.thread_call(2), None);
}

#[test]
fn bulletins_announcements_and_group_messages_are_not_threads() {
    let mut b = mb();
    rx(&mut b, A, ":BLN1     :club net at 8", 1_000); // bulletin
    rx(&mut b, A, ":BLNA     :announcement", 2_000); // announcement
    rx(&mut b, A, ":ALL      :cq cq", 3_000); // group message (no thread)
    assert_eq!(b.thread_count(), 0);
    // A direct message from A then makes exactly one thread.
    rx(&mut b, A, ":W1BAW-9  :direct now{01", 4_000);
    assert_eq!(b.thread_count(), 1);
    assert_eq!(b.thread_len(&call(A)), 1);
}

#[test]
fn unread_count_and_mark_read_are_per_thread() {
    let mut b = mb();
    rx(&mut b, A, ":W1BAW-9  :one{01", 1_000);
    rx(&mut b, A, ":W1BAW-9  :two{02", 2_000);
    rx(&mut b, B, ":W1BAW-9  :hi{01", 3_000);
    b.send(A, b"my reply", 4_000).unwrap(); // outgoing never counts unread
    assert_eq!(b.thread_unread(&call(A)), 2);
    assert_eq!(b.thread_unread(&call(B)), 1);
    assert_eq!(b.thread_mark_read(&call(A)), 2);
    assert_eq!(b.thread_unread(&call(A)), 0);
    assert_eq!(b.thread_unread(&call(B)), 1); // B untouched
    assert_eq!(b.thread_mark_read(&call(A)), 0); // nothing left
}

#[test]
fn slot_points_back_at_the_inbox_or_outbox_entry() {
    let mut b = mb();
    rx(&mut b, A, ":W1BAW-9  :keep me{01", 1_000);
    let slot = b.send(A, b"outgoing", 2_000).unwrap();
    let who = call(A);
    let inc = b.thread_item(&who, 0).unwrap();
    let out = b.thread_item(&who, 1).unwrap();
    assert!(!inc.outgoing && out.outgoing);
    // The incoming item's slot is a real inbox slot.
    assert_eq!(
        b.in_get(inc.slot).map(|m| m.text.as_bytes().to_vec()),
        Some(b"keep me".to_vec())
    );
    // The outgoing item's slot is the one send() returned.
    assert_eq!(out.slot, slot);
    assert_eq!(out.tries, 0);
}

#[test]
fn threads_do_not_overflow_their_bound() {
    // Never return more correspondents than the bound, whatever arrives.
    let mut b = mb();
    for i in 0..40u32 {
        let src = format!("T{i}");
        b.receive(src.as_bytes(), b":W1BAW-9  :hi{01", 1_000 + i);
    }
    assert!(b.thread_count() <= THREADS_MAX);
    // Every listed correspondent resolves and has at least one message.
    for n in 0..b.thread_count() {
        let who = b.thread_call(n).unwrap();
        assert!(b.thread_len(&who) >= 1);
    }
}
