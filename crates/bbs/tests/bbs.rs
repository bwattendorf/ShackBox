//! A caller at the keyboard: mail goes in and out, privacy holds, and
//! nothing a caller types can break the screen.
use bbs::policy::{BandLock, IdTimer, Range, HF_AUTOMATIC, ID_INTERVAL_MS};
use bbs::session::Session;
use bbs::store::{MemStore, Message, Store};
use bbs::{parse_call, Call};

fn call(s: &str) -> Call {
    parse_call(s.as_bytes()).unwrap()
}

/// Type `text` as `caller` into a fresh session on `store`; the replies.
fn session(store: &mut dyn Store, caller: &str, text: &str) -> String {
    let mut s = Session::new(call("W1BAW-1"), call("W1BAW"));
    s.start(store, call(caller));
    let mut out = Vec::new();
    let mut buf = [0u8; 100];
    let mut input = text.as_bytes();
    for _ in 0..1000 {
        let used = s.feed(store, input);
        input = &input[used..];
        loop {
            let n = s.take_output(&mut buf);
            if n == 0 {
                break;
            }
            out.extend_from_slice(&buf[..n]);
        }
        if input.is_empty() {
            break;
        }
    }
    String::from_utf8_lossy(&out).replace('\r', "\n")
}

#[test]
fn a_caller_leaves_a_message_and_the_owner_reads_and_kills_it() {
    let mut st = MemStore::<8>::new();
    let r = session(
        &mut st,
        "K1ABC-7",
        "S W1BAW Hello Bruce\rFirst line\rSecond line\r/EX\rB\r",
    );
    assert!(r.contains("Message 1 saved"), "{r}");
    assert!(r.contains("73 de W1BAW-1"));
    assert_eq!(st.count(), 1);

    let r = session(&mut st, "W1BAW", "L\r");
    assert!(r.contains("1 N K1ABC-7>W1BAW Hello Bruce"), "{r}");
    assert!(
        r.contains("1 new message"),
        "banner says there is mail: {r}"
    );
    let r = session(&mut st, "W1BAW", "R 1\r");
    assert!(r.contains("First line\nSecond line"), "{r}");
    // Read now: the next listing no longer marks it new.
    assert!(!session(&mut st, "W1BAW", "L\r").contains(" N K1ABC"));
    let r = session(&mut st, "W1BAW", "K 1\rL\r");
    assert!(r.contains("Killed.") && r.contains("No messages."), "{r}");
    assert_eq!(st.count(), 0);
}

#[test]
fn callers_see_only_their_own_mail() {
    let mut st = MemStore::<8>::new();
    session(&mut st, "K1ABC", "S N0CALL secret\rfor you only\r/EX\r");
    session(&mut st, "W2XYZ", "S K1ABC hi\rhello\r/EX\r");
    // N0CALL sees the one for them, not the other, and asking for it by
    // number gets the same answer as a message that is not there.
    let r = session(&mut st, "N0CALL-3", "L\rR 1\rR 2\rK 2\r");
    assert!(r.contains("K1ABC>N0CALL secret"));
    assert!(!r.contains("W2XYZ"), "{r}");
    assert_eq!(r.matches("No such message.").count(), 2, "{r}");
    assert_eq!(st.count(), 2, "the other mail is untouched");
    // The sender can read what they sent but not delete someone else's mail.
    let r = session(&mut st, "K1ABC", "R 1\rK 1\r");
    assert!(r.contains("for you only"));
    assert!(!r.contains("Killed."), "{r}");
    assert_eq!(st.count(), 2);
    // The owner sees everything.
    let r = session(&mut st, "W1BAW", "L\r");
    assert!(
        r.contains("K1ABC>N0CALL") && r.contains("W2XYZ>K1ABC"),
        "{r}"
    );
}

#[test]
fn control_codes_and_long_text_are_made_safe() {
    let mut st = MemStore::<8>::new();
    let long = "x".repeat(700);
    let text = format!("S W1BAW sub\x1b[2Jject\rline\x1b]0;evil\x07one\r{long}\r/EX\r");
    session(&mut st, "K1ABC", &text);
    let mut m = Message::new();
    assert!(st.load(0, &mut m));
    for b in m.subject.as_bytes().iter().chain(m.body.as_bytes()) {
        assert!(*b == b'\r' || (0x20..=0x7E).contains(b), "bad byte {b:#x}");
    }
    assert!(m.body.len() <= 512);
    let r = session(&mut st, "W1BAW", "R 1\r");
    assert!(!r.contains('\x1b') && !r.contains('\x07'));
    // Cut-short messages say so.
    let r = session(
        &mut st,
        "K1ABC",
        &format!("S W1BAW t\r{long}\r{long}\r/EX\r"),
    );
    assert!(r.contains("too long"), "{r}");
}

#[test]
fn bad_input_gets_a_polite_answer_and_a_full_box_says_so() {
    let mut st = MemStore::<2>::new();
    let r = session(
        &mut st,
        "K1ABC",
        "Q\rS\rS toolongcall1 x\rR\rR abc\rK 99\rH\r",
    );
    assert!(r.matches("? Type H").count() == 1, "{r}");
    assert!(r.contains("Usage: S call"), "{r}");
    assert!(
        r.contains("Usage: R number") && r.contains("No such message."),
        "{r}"
    );
    for _ in 0..3 {
        session(&mut st, "K1ABC", "S W1BAW t\rx\r/EX\r");
    }
    assert_eq!(st.count(), 2);
    assert!(session(&mut st, "K1ABC", "S W1BAW t\rx\r/EX\r").contains("Mailbox full"));
}

#[test]
fn a_slow_link_holds_the_input_instead_of_losing_it() {
    let mut st = MemStore::<8>::new();
    let mut s = Session::new(call("W1BAW-1"), call("W1BAW"));
    s.start(&st, call("W1BAW"));
    // 200 list commands with the output never drained: feeding must stop
    // before the output buffer overflows, not drop replies.
    let cmds = "L\r".repeat(200);
    let used = s.feed(&mut st, cmds.as_bytes());
    assert!(used < cmds.len(), "input should be held back");
    assert!(s.output_len() <= 2048);
    // After draining, the rest is accepted.
    let mut buf = [0u8; 4096];
    while s.take_output(&mut buf) > 0 {}
    assert!(s.feed(&mut st, &cmds.as_bytes()[used..]) > 0);
}

#[test]
fn bye_closes_and_no_more_commands_run() {
    let mut st = MemStore::<8>::new();
    let mut s = Session::new(call("W1BAW-1"), call("W1BAW"));
    s.start(&st, call("K1ABC"));
    s.feed(&mut st, b"B\rS W1BAW x\ry\r/EX\r");
    assert!(s.wants_close());
    assert_eq!(st.count(), 0);
}

#[test]
fn band_lock_defaults_to_six_metres_and_up() {
    let mut lock = BandLock::new();
    for f in [50_100_000, 144_390_000, 146_520_000, 446_000_000] {
        assert!(lock.allows(f), "{f}");
    }
    for f in [
        7_100_000,
        14_100_000,
        28_150_000,
        29_000_000,
        100_000_000,
        0,
    ] {
        assert!(!lock.allows(f), "{f}");
    }
    // The operator can replace it, and a backwards range is refused.
    let hf = [Range {
        low_hz: 14_095_000,
        high_hz: 14_099_500,
    }];
    assert!(lock.set(&hf));
    assert!(lock.allows(14_097_000) && !lock.allows(146_000_000));
    assert!(!lock.set(&[Range {
        low_hz: 5,
        high_hz: 1
    }]));
    assert!(lock.allows(14_097_000), "a refused list changes nothing");
}

#[test]
fn the_default_stays_inside_where_part_97_allows_data_and_automatic_control() {
    let lock = BandLock::new();
    // CW-only slices, the part of 70 cm that is closed north of Line A, and
    // the gap between 2 m and 1.25 m.
    for f in [
        50_000_000,
        50_099_999,
        144_000_000,
        144_099_999,
        420_000_000,
        429_999_999,
        148_000_001,
        219_500_000,
    ] {
        assert!(!lock.allows(f), "{f}");
    }
    for f in [
        50_100_000,
        53_999_999,
        144_100_000,
        222_000_000,
        430_000_000,
        446_000_000,
        927_000_000,
    ] {
        assert!(lock.allows(f), "{f}");
    }
}

#[test]
fn the_hf_list_is_exactly_the_segments_named_in_97_221_b() {
    let mut lock = BandLock::new();
    assert!(lock.set(&HF_AUTOMATIC));
    // Inside each named segment (the ends included) ...
    for f in [
        3_585_000, 3_599_999, 7_100_000, 7_105_000, 10_140_000, 14_097_000, 14_101_000, 14_112_000,
        18_107_000, 21_095_000, 24_927_000, 28_150_000, 28_189_000,
    ] {
        assert!(lock.allows(f), "{f}");
    }
    // ... and just outside: the 14.0995-14.1005 beacon gap, and the ordinary
    // data and phone parts of the same bands.
    for f in [
        3_584_999,
        3_600_001,
        7_099_999,
        7_105_001,
        14_099_600,
        14_100_400,
        14_112_001,
        14_200_000,
        21_100_001,
        28_119_999,
        28_189_001,
        146_000_000,
    ] {
        assert!(!lock.allows(f), "{f}");
    }
}

#[test]
fn id_is_due_after_ten_minutes_of_transmitting_and_at_the_end() {
    let mut t = IdTimer::new();
    t.tick(ID_INTERVAL_MS * 3);
    assert!(!t.due() && !t.due_at_end(), "nothing sent, no ID needed");
    t.note_transmission();
    assert!(t.due_at_end());
    t.tick(ID_INTERVAL_MS - 1000);
    assert!(!t.due());
    t.tick(2000);
    assert!(t.due());
    t.id_sent();
    assert!(!t.due() && !t.due_at_end());
}

#[test]
fn callsigns_parse_sensibly() {
    for ok in ["W1BAW", "w1baw-1", "K1ABC-15", "3DA0XY", "N0CALL"] {
        assert!(parse_call(ok.as_bytes()).is_some(), "{ok}");
    }
    for bad in [
        "",
        "AB",
        "TOOLONG1",
        "ABCDEF",
        "W1BAW-16",
        "W1BAW-",
        "W1 BAW",
        "W1BAW-1-2",
    ] {
        assert!(parse_call(bad.as_bytes()).is_none(), "{bad}");
    }
}
