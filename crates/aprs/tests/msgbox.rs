//! The message inbox/outbox: retries, acks, rejs, reply-acks, duplicates,
//! full boxes, number wrap, bulletins. Made-up calls only.
use aprs::msg::{parse, Kind, Reply};
use aprs::msgbox::{Config, MsgBox, OutState, Rx, SendError, ACKQ, BOARD, INBOX, NUM_MAX, OUTBOX};

const ME: &[u8] = b"W1BAW-9";
const YOU: &[u8] = b"N0CALL-7";

fn mb(call: &[u8]) -> MsgBox {
    let mut b = MsgBox::new();
    assert!(b.set_call(call));
    b
}

/// Everything due at `now`, each reported sent.
fn drain(b: &mut MsgBox, now: u32) -> Vec<String> {
    let mut v = Vec::new();
    while let Some(f) = b.tick(now) {
        v.push(String::from_utf8(f.bytes().to_vec()).unwrap());
        assert!(b.sent(f.token, now));
        assert!(v.len() < 100);
    }
    v
}

/// Send times of outbox slot `slot`'s frames from `t0` until it settles,
/// stepping a second at a time, up to `end`.
fn send_times(b: &mut MsgBox, t0: u32, end: u32) -> Vec<u32> {
    let mut v = Vec::new();
    let mut t = t0;
    while t <= end {
        while let Some(f) = b.tick(t) {
            b.sent(f.token, t);
            v.push(t);
        }
        t += 1000;
    }
    v
}

#[test]
fn size_is_bounded() {
    let n = core::mem::size_of::<MsgBox>();
    println!("MsgBox: {n} bytes");
    assert!(n < 6 * 1024, "{n}");
}

#[test]
fn default_config_is_valid_and_documented() {
    let c = Config::DEFAULT;
    assert!(c.valid());
    // Never under the digipeaters' 30 s duplicate window.
    assert!(c.retry_first_ms >= 30_000 && c.ack_spacing_ms >= 30_000);
    // The dedup window covers every retry, so a retry is never shown twice.
    assert!(c.retry_span_ms().unwrap() <= c.dedup_window_ms);
    let mut bad = c;
    bad.retry_first_ms = 10_000;
    assert!(!bad.valid());
    let mut bad = c;
    bad.dedup_window_ms = c.retry_span_ms().unwrap() - 1;
    assert!(!bad.valid());
    let mut b = MsgBox::new();
    assert!(!b.set_config(bad));
    assert_eq!(*b.config(), c);
}

#[test]
fn retry_back_off_and_give_up() {
    let mut b = mb(ME);
    let slot = b.send(YOU, b"Anyone there?", 0).unwrap();
    let cfg = *b.config();
    let times = send_times(&mut b, 0, 3_600_000);
    assert_eq!(times.len(), cfg.max_tries as usize);
    let gaps: Vec<u32> = times.windows(2).map(|w| w[1] - w[0]).collect();
    for w in gaps.windows(2) {
        assert!(w[1] >= w[0], "{gaps:?}");
    }
    assert!(gaps.iter().all(|&g| g >= 30_000 && g <= cfg.retry_cap_ms));
    assert_eq!(*gaps.last().unwrap(), cfg.retry_cap_ms, "reaches the cap");
    let o = b.out_get(slot).unwrap();
    assert_eq!(o.state, OutState::GaveUp);
    assert_eq!(o.tries, cfg.max_tries);
}

#[test]
fn gave_up_only_after_last_wait() {
    let mut b = mb(ME);
    let slot = b.send(YOU, b"x", 0).unwrap();
    let times = send_times(&mut b, 0, 3_600_000);
    let last = *times.last().unwrap();
    let mut b2 = mb(ME);
    let s2 = b2.send(YOU, b"x", 0).unwrap();
    send_times(&mut b2, 0, last);
    assert_eq!(b2.out_get(s2).unwrap().state, OutState::Waiting);
    b2.expire(last + b2.config().retry_cap_ms - 1);
    assert_eq!(b2.out_get(s2).unwrap().state, OutState::Waiting);
    b2.expire(last + b2.config().retry_cap_ms);
    assert_eq!(b2.out_get(s2).unwrap().state, OutState::GaveUp);
    let _ = slot;
}

fn first_frame(b: &mut MsgBox, now: u32) -> String {
    let f = b.tick(now).expect("a frame");
    b.sent(f.token, now);
    String::from_utf8(f.bytes().to_vec()).unwrap()
}

fn number_of(frame: &str) -> String {
    match parse(frame.as_bytes()).unwrap().kind {
        Kind::Message { id: Some(i), .. } => String::from_utf8(i.as_bytes().to_vec()).unwrap(),
        k => panic!("{k:?}"),
    }
}

#[test]
fn ack_stops_retries() {
    let mut b = mb(ME);
    let slot = b.send(YOU, b"Hello", 0).unwrap();
    let f = first_frame(&mut b, 0);
    assert!(f.starts_with(":N0CALL-7 :Hello{"), "{f}");
    let n = number_of(&f);
    let ack = format!(":W1BAW-9  :ack{n}");
    assert_eq!(b.receive(YOU, ack.as_bytes(), 5_000), Rx::Acked { slot });
    assert_eq!(b.out_get(slot).unwrap().state, OutState::Acked);
    assert!(send_times(&mut b, 5_000, 3_600_000).is_empty());
    // The same ack again is stale.
    assert_eq!(b.receive(YOU, ack.as_bytes(), 6_000), Rx::StaleAck);
}

#[test]
fn ack_from_wrong_station_or_number_ignored() {
    let mut b = mb(ME);
    let slot = b.send(YOU, b"Hello", 0).unwrap();
    let n = number_of(&first_frame(&mut b, 0));
    let ack = format!(":W1BAW-9  :ack{n}");
    assert_eq!(b.receive(b"KX0AAA", ack.as_bytes(), 1), Rx::StaleAck);
    assert_eq!(b.receive(YOU, b":W1BAW-9  :ackQQ", 1), Rx::StaleAck);
    // An ack to another station is not ours.
    let other = format!(":KX0AAA   :ack{n}");
    assert_eq!(b.receive(YOU, other.as_bytes(), 1), Rx::NotForUs);
    assert_eq!(b.out_get(slot).unwrap().state, OutState::Waiting);
}

#[test]
fn lost_ack_then_late_ack() {
    let mut b = mb(ME);
    let slot = b.send(YOU, b"Hello", 0).unwrap();
    let n = number_of(&first_frame(&mut b, 0));
    // Acks lost: it keeps retrying.
    let t = send_times(&mut b, 1000, 200_000);
    assert!(t.len() >= 2);
    // The late ack still settles it.
    let ack = format!(":W1BAW-9  :ack{n}");
    assert_eq!(b.receive(YOU, ack.as_bytes(), 200_500), Rx::Acked { slot });
    assert!(send_times(&mut b, 201_000, 3_600_000).is_empty());
    // Even after giving up, a late ack marks it acked (it did arrive).
    let s2 = b.send(YOU, b"Again", 4_000_000).unwrap();
    let n2 = number_of(&first_frame(&mut b, 4_000_000));
    send_times(&mut b, 4_001_000, 8_000_000);
    assert_eq!(b.out_get(s2).unwrap().state, OutState::GaveUp);
    let ack = format!(":W1BAW-9  :ack{n2}");
    assert_eq!(
        b.receive(YOU, ack.as_bytes(), 8_000_000),
        Rx::Acked { slot: s2 }
    );
}

#[test]
fn rej_stops_and_reports_refused() {
    let mut b = mb(ME);
    let slot = b.send(YOU, b"Hello", 0).unwrap();
    let n = number_of(&first_frame(&mut b, 0));
    let rej = format!(":W1BAW-9  :rej{n}");
    assert_eq!(b.receive(YOU, rej.as_bytes(), 1000), Rx::Rejected { slot });
    assert_eq!(b.out_get(slot).unwrap().state, OutState::Rejected);
    assert!(send_times(&mut b, 1000, 3_600_000).is_empty());
}

#[test]
fn reply_ack_cancels_retries() {
    let mut b = mb(ME);
    let slot = b.send(YOU, b"Hello", 0).unwrap();
    let f = first_frame(&mut b, 0);
    // Our messages carry the reply-ack form: "{MM}".
    assert!(f.ends_with('}'), "{f}");
    let n = number_of(&f);
    // Their reply message acknowledges ours with "}MM".
    let reply = format!(":W1BAW-9  :Hi back{{7}}{n}");
    assert!(matches!(
        b.receive(YOU, reply.as_bytes(), 3000),
        Rx::New { .. }
    ));
    assert_eq!(b.out_get(slot).unwrap().state, OutState::Acked);
    // We ack their message, echoing its whole number field.
    let out = drain(&mut b, 3000);
    assert_eq!(out, vec![format!(":N0CALL-7 :ack7}}{n}")]);
    // Our next message to them carries their number as our reply-ack.
    b.send(YOU, b"Got it", 4000).unwrap();
    let f = first_frame(&mut b, 4000);
    assert!(f.ends_with("}7"), "{f}");
}

#[test]
fn reply_acks_off_sends_old_form() {
    let mut b = mb(ME);
    let mut c = *b.config();
    c.reply_acks = false;
    assert!(b.set_config(c));
    b.send(YOU, b"Hello", 0).unwrap();
    let f = first_frame(&mut b, 0);
    assert!(!f.contains('}'), "{f}");
}

#[test]
fn ack_in_reply_form_settles_only_its_number() {
    // "ackMM}AA" echoes the field of OUR message MM, which carried AA, a
    // reply-ack of THEIR message AA. AA is not one of our numbers, even if
    // we happen to have a message with that number (both sides count
    // from 01). Found by the two-station modem test at 50 % loss.
    let mut b = mb(ME);
    let s1 = b.send(YOU, b"one", 0).unwrap();
    let n1 = number_of(&first_frame(&mut b, 0));
    let s2 = b.send(YOU, b"two", 0).unwrap();
    let n2 = number_of(&first_frame(&mut b, 0));
    let ack = format!(":W1BAW-9  :ack{n2}}}{n1}");
    assert_eq!(b.receive(YOU, ack.as_bytes(), 1000), Rx::Acked { slot: s2 });
    assert_eq!(b.out_get(s1).unwrap().state, OutState::Waiting);
}

#[test]
fn incoming_numbered_is_acked_and_shown_once() {
    let mut b = mb(ME);
    let m = b":W1BAW-9  :Testing{003";
    let Rx::New { slot } = b.receive(YOU, m, 0) else {
        panic!()
    };
    let msg = b.in_get(slot).unwrap();
    assert_eq!(msg.from.as_bytes(), YOU);
    assert_eq!(msg.text.as_bytes(), b"Testing");
    assert!(msg.unread && !msg.group);
    assert_eq!(drain(&mut b, 0), vec![":N0CALL-7 :ack003".to_string()]);
    // The sender's retries (ack lost): each acked again, shown once, acks
    // at least 30 s apart.
    let mut acks = vec![0u32];
    for t in [10_000u32, 31_000, 45_000, 95_000, 300_000] {
        assert_eq!(b.receive(YOU, m, t), Rx::Duplicate);
        let mut s = t;
        while s < t + 60_000 {
            if let Some(f) = b.tick(s) {
                assert_eq!(f.bytes(), b":N0CALL-7 :ack003");
                b.sent(f.token, s);
                acks.push(s);
            }
            s += 1000;
            if b.acks_pending() == 0 {
                break;
            }
        }
    }
    for w in acks.windows(2) {
        assert!(w[1] - w[0] >= 30_000, "{acks:?}");
    }
    assert!(acks.len() >= 4, "{acks:?}");
    assert_eq!(b.in_count(), 1);
}

#[test]
fn unnumbered_not_acked_but_deduplicated() {
    let mut b = mb(ME);
    assert!(matches!(
        b.receive(YOU, b":W1BAW-9  :no number", 0),
        Rx::New { .. }
    ));
    assert!(b.tick(0).is_none());
    assert_eq!(
        b.receive(YOU, b":W1BAW-9  :no number", 10_000),
        Rx::Duplicate
    );
    assert!(matches!(
        b.receive(YOU, b":W1BAW-9  :other", 10_000),
        Rx::New { .. }
    ));
    assert_eq!(b.in_count(), 2);
}

#[test]
fn duplicate_after_window_is_new() {
    // The spec says nothing about it; numbers wrap and get reused, so the
    // same number from the same station after the window is a new message.
    let mut b = mb(ME);
    let w = b.config().dedup_window_ms;
    assert!(matches!(
        b.receive(YOU, b":W1BAW-9  :Hi{01", 0),
        Rx::New { .. }
    ));
    assert_eq!(b.receive(YOU, b":W1BAW-9  :Hi{01", w - 1), Rx::Duplicate);
    assert!(matches!(
        b.receive(YOU, b":W1BAW-9  :Hi{01", w + 1),
        Rx::New { .. }
    ));
}

#[test]
fn group_messages_read_not_acked() {
    let mut b = mb(ME);
    for a in [
        ":ALL      :hello all{5",
        ":QST      :net at 8",
        ":CQ       :cq cq{9",
    ] {
        let Rx::New { slot } = b.receive(YOU, a.as_bytes(), 0) else {
            panic!("{a}")
        };
        assert!(b.in_get(slot).unwrap().group);
    }
    assert_eq!(b.acks_pending(), 0);
    assert!(b.tick(0).is_none());
}

#[test]
fn not_for_us_and_own_echo() {
    let mut b = mb(ME);
    assert_eq!(b.receive(YOU, b":KX0AAA   :hi{1", 0), Rx::NotForUs);
    // Our own frame back through a digipeater.
    assert_eq!(b.receive(ME, b":N0CALL-7 :hi{1", 0), Rx::Ignored);
    assert_eq!(b.receive(b"w1baw-9", b":N0CALL-7 :hi{1", 0), Rx::Ignored);
    assert_eq!(b.receive(YOU, b"!4903.50N/07201.75W-", 0), Rx::Ignored);
    assert_eq!(b.receive(b"", b":W1BAW-9  :hi", 0), Rx::Ignored);
    // The addressee is matched without regard to case.
    assert!(matches!(
        b.receive(YOU, b":w1baw-9  :hi", 0),
        Rx::New { .. }
    ));
    // Telemetry definitions are not shown.
    assert_eq!(b.receive(YOU, b":N0CALL-7 :PARM.Batt", 0), Rx::Telemetry);
    assert_eq!(b.in_count(), 1);
}

#[test]
fn full_inbox_drops_oldest_read_then_rejects() {
    let mut b = mb(ME);
    for i in 0..INBOX {
        let m = format!(":W1BAW-9  :m{i}{{{i}");
        assert!(matches!(
            b.receive(YOU, m.as_bytes(), i as u32),
            Rx::New { .. }
        ));
    }
    drain(&mut b, 100);
    // All unread: a numbered message is refused with a rej.
    assert_eq!(b.receive(YOU, b":W1BAW-9  :one more{X1", 200), Rx::Refused);
    assert_eq!(drain(&mut b, 200), vec![":N0CALL-7 :rejX1".to_string()]);
    // Its retry is rejected again, not stored.
    assert_eq!(
        b.receive(YOU, b":W1BAW-9  :one more{X1", 40_000),
        Rx::Duplicate
    );
    assert_eq!(drain(&mut b, 40_000), vec![":N0CALL-7 :rejX1".to_string()]);
    // Unnumbered or group: dropped without a rej.
    assert_eq!(b.receive(YOU, b":W1BAW-9  :plain", 200), Rx::Refused);
    assert_eq!(b.receive(YOU, b":ALL      :all", 200), Rx::Refused);
    assert!(b.tick(300).is_none());
    // Mark two read: the older read one goes first.
    let oldest = b.in_newest(INBOX - 1).unwrap();
    let second = b.in_newest(INBOX - 2).unwrap();
    b.mark_read(second);
    b.mark_read(oldest);
    let Rx::New { slot } = b.receive(YOU, b":W1BAW-9  :new{Y1", 300) else {
        panic!()
    };
    assert_eq!(slot, oldest);
    assert_eq!(b.in_count(), INBOX);
    assert_eq!(
        b.in_get(b.in_newest(0).unwrap()).unwrap().text.as_bytes(),
        b"new"
    );
}

#[test]
fn full_outbox() {
    let mut b = mb(ME);
    for i in 0..OUTBOX {
        b.send(YOU, format!("m{i}").as_bytes(), 0).unwrap();
    }
    assert_eq!(b.send(YOU, b"too many", 0), Err(SendError::Full));
    // A finished entry makes room.
    assert!(b.cancel(3));
    assert_eq!(b.out_get(3).unwrap().state, OutState::Cancelled);
    assert_eq!(b.send(YOU, b"now fits", 0), Ok(3));
}

#[test]
fn send_refuses_bad_input() {
    let mut b = mb(ME);
    assert!(matches!(b.send(YOU, b"a|b", 0), Err(SendError::Build(_))));
    assert!(matches!(
        b.send(b"WAY-TOO-LONG", b"x", 0),
        Err(SendError::Build(_))
    ));
    assert!(matches!(
        b.send(YOU, &[b'x'; 68], 0),
        Err(SendError::Build(_))
    ));
    assert!(matches!(b.send(YOU, b"", 0), Err(SendError::Build(_))));
}

#[test]
fn number_wrap_skips_numbers_in_use() {
    let mut b = mb(ME);
    assert!(b.set_next_number(NUM_MAX - 1));
    let s1 = b.send(YOU, b"a", 0).unwrap();
    let s2 = b.send(YOU, b"b", 0).unwrap();
    let s3 = b.send(YOU, b"c", 0).unwrap();
    let ids: Vec<Vec<u8>> = [s1, s2, s3]
        .iter()
        .map(|&s| b.out_get(s).unwrap().id.as_bytes().to_vec())
        .collect();
    assert_eq!(ids, vec![b"ZY".to_vec(), b"ZZ".to_vec(), b"01".to_vec()]);
    // Only one wrap later: "01" is still in the outbox, so it is skipped.
    assert!(b.set_next_number(NUM_MAX));
    let s4 = b.send(YOU, b"d", 0).unwrap();
    assert_eq!(b.out_get(s4).unwrap().id.as_bytes(), b"02");
    assert!(!b.set_next_number(0) && !b.set_next_number(NUM_MAX + 1));
}

#[test]
fn refused_is_retried_not_counted() {
    let mut b = mb(ME);
    let slot = b.send(YOU, b"Hello", 0).unwrap();
    let f = b.tick(0).unwrap();
    assert!(b.refused(f.token, 0));
    assert_eq!(b.out_get(slot).unwrap().tries, 0);
    assert!(b.tick(1000).is_none());
    let f2 = b.tick(b.config().refused_retry_ms).unwrap();
    assert_eq!(f2.bytes(), f.bytes());
    // Not reported at all: it stays due.
    let f3 = b.tick(b.config().refused_retry_ms + 1).unwrap();
    assert_eq!(f3.bytes(), f.bytes());
    assert!(b.sent(f3.token, 20_000));
    assert_eq!(b.out_get(slot).unwrap().tries, 1);
}

#[test]
fn stale_token_does_nothing() {
    let mut b = mb(ME);
    let slot = b.send(YOU, b"Hello", 0).unwrap();
    let f = b.tick(0).unwrap();
    let n = number_of(std::str::from_utf8(f.bytes()).unwrap());
    // The ack arrives while the frame is still with the transmit guard.
    let ack = format!(":W1BAW-9  :ack{n}");
    assert_eq!(b.receive(YOU, ack.as_bytes(), 0), Rx::Acked { slot });
    assert!(!b.sent(f.token, 1));
    assert!(!b.refused(f.token, 1));
    assert_eq!(b.out_get(slot).unwrap().state, OutState::Acked);
    // A slot reused by a new message: the old token stays stale.
    assert!(b.out_delete(slot));
    b.send(YOU, b"new", 2).unwrap();
    assert!(!b.sent(f.token, 3));
}

#[test]
fn full_ack_queue_drops_oldest() {
    let mut b = mb(ME);
    for i in 0..ACKQ + 2 {
        let src = format!("KX0AA{i}");
        let m = format!(":W1BAW-9  :hi{{{i}");
        b.receive(src.as_bytes(), m.as_bytes(), 0);
    }
    assert_eq!(b.acks_pending(), ACKQ);
    let out = drain(&mut b, 0);
    assert!(!out.iter().any(|s| s.starts_with(":KX0AA0 ")));
    assert!(out
        .iter()
        .any(|s| s == &format!(":KX0AA{}   :ack{}", ACKQ + 1, ACKQ + 1)));
}

#[test]
fn bulletins_repeat_on_schedule_and_are_not_acked() {
    let mut b = mb(ME);
    let cfg = *b.config();
    let sb = b.bulletin(b'3', b"", b"Snow expected", 0).unwrap();
    let sa = b.announce(b'Q', b"Net tonight", 0).unwrap();
    let mut bt = Vec::new();
    let mut at = Vec::new();
    let end = cfg.announce_period_ms * cfg.announce_sends as u32 + 10;
    let mut t = 0u32;
    while t <= end {
        while let Some(f) = b.tick(t) {
            if f.bytes().starts_with(b":BLN3") {
                bt.push(t);
            } else {
                assert!(f.bytes().starts_with(b":BLNQ"));
                at.push(t);
            }
            b.sent(f.token, t);
        }
        t += 60_000;
    }
    assert_eq!(bt.len(), cfg.bulletin_sends as usize);
    assert_eq!(at.len(), cfg.announce_sends as usize);
    assert!(bt.windows(2).all(|w| w[1] - w[0] == cfg.bulletin_period_ms));
    assert!(at.windows(2).all(|w| w[1] - w[0] == cfg.announce_period_ms));
    // Announcements are much rarer than bulletins.
    assert!(cfg.announce_period_ms > cfg.bulletin_period_ms);
    assert_eq!(b.out_get(sb).unwrap().state, OutState::Done);
    assert_eq!(b.out_get(sa).unwrap().state, OutState::Done);
    // Received bulletins are never acked.
    let mut r = mb(b"KX0AAA");
    assert!(matches!(
        r.receive(ME, b":BLN3     :Snow expected", 0),
        Rx::Post { .. }
    ));
    assert_eq!(
        r.receive(ME, b":BLN3     :Snow expected", 1_200_000),
        Rx::PostRepeat
    );
    assert_eq!(r.acks_pending(), 0);
    assert!(r.tick(2_000_000).is_none());
    // A changed line replaces the old one in its slot.
    let Rx::Post { slot } = r.receive(ME, b":BLN3     :Snow cancelled", 1_300_000) else {
        panic!()
    };
    assert_eq!(r.post_get(slot).unwrap().text.as_bytes(), b"Snow cancelled");
}

#[test]
fn board_full_drops_oldest_read_first() {
    let mut r = mb(b"KX0AAA");
    for i in 0..BOARD {
        let s = format!(":BLN{i}     :b{i}");
        assert!(matches!(
            r.receive(ME, s.as_bytes(), i as u32),
            Rx::Post { .. }
        ));
    }
    r.post_read(5);
    let Rx::Post { slot } = r.receive(YOU, b":NWS-WARN :storm", 99) else {
        panic!()
    };
    assert_eq!(slot, 5);
    // None read: the oldest goes.
    let Rx::Post { slot } = r.receive(YOU, b":BLNA     :ann", 100) else {
        panic!()
    };
    assert_eq!(slot, 0);
}

#[test]
fn clock_wrap() {
    let mut b = mb(ME);
    let t0 = u32::MAX - 10_000;
    let slot = b.send(YOU, b"wrap", t0).unwrap();
    let f = b.tick(t0).unwrap();
    b.sent(f.token, t0);
    assert!(b.tick(t0.wrapping_add(29_999)).is_none());
    let f = b.tick(t0.wrapping_add(30_000)).unwrap();
    assert!(b.sent(f.token, t0.wrapping_add(30_000)));
    assert_eq!(b.out_get(slot).unwrap().tries, 2);
}

#[test]
fn receive_fuzz_never_panics() {
    let mut b = mb(ME);
    b.send(YOU, b"x", 0).unwrap();
    let mut x: u64 = 12345;
    let mut rnd = || {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        x
    };
    let seeds: [&[u8]; 5] = [
        b":W1BAW-9  :ack01}02",
        b":W1BAW-9  :Hi{12}34",
        b":BLN4WX   :x",
        b":ALL      :y{3",
        b":W1BAW-9  :rej01",
    ];
    for i in 0..100_000u32 {
        let mut v = seeds[(i % 5) as usize].to_vec();
        for _ in 0..1 + rnd() % 3 {
            let r = rnd();
            let k = (r as usize >> 8) % (v.len() + 1);
            match r % 3 {
                0 if k < v.len() => v[k] = (r >> 32) as u8,
                1 => v.insert(k, b"{}:ack0Z "[(r >> 40) as usize % 9]),
                _ => v.truncate(k),
            }
        }
        let src: &[u8] = if i % 7 == 0 { b"KX0AAA" } else { YOU };
        b.receive(src, &v, i * 997);
        if i % 13 == 0 {
            while let Some(f) = b.tick(i * 997) {
                assert!(parse(f.bytes()).is_some());
                b.sent(f.token, i * 997);
            }
        }
    }
    let _ = Reply::None;
}
