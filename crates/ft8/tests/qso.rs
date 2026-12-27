//! Two sequencers working each other through the real message packing.
use ft8::qso::{Sequencer, State, MAX_TRIES};

/// Pass a message through pack and unpack, as the air would.
fn over_the_air(text: &str) -> String {
    let p = ft8::message::pack(text).unwrap_or_else(|e| panic!("cannot send {text:?}: {e:?}"));
    match ft8::message::unpack(&p) {
        ft8::message::Unpacked::Text(m) => m.as_str().to_string(),
        _ => panic!("unsupported"),
    }
}

/// One slot each way until both are quiet; `drop` loses the n-th message.
fn qso(a: &mut Sequencer, b: &mut Sequencer, drop: &[usize]) -> Vec<String> {
    let mut log = Vec::new();
    let mut n = 0;
    for _ in 0..40 {
        for turn in 0..2 {
            let (tx, rx, snr) = if turn == 0 {
                (&mut *a, &mut *b, -9)
            } else {
                (&mut *b, &mut *a, -14)
            };
            if let Some(t) = tx.next_tx() {
                let t = over_the_air(t.as_str());
                log.push(t.clone());
                n += 1;
                if !drop.contains(&(n - 1)) {
                    rx.hear(&t, snr);
                }
            }
        }
        if a.state() == State::Idle && b.state() == State::Idle {
            break;
        }
    }
    log
}

fn pair() -> (Sequencer, Sequencer) {
    let mut cq = Sequencer::new("W1BAW", "FN42");
    let mut cc = Sequencer::new("K1ABC", "FN31");
    cq.call_cq();
    cc.answer("W1BAW", -9);
    (cq, cc)
}

#[test]
fn a_whole_contact_and_both_sides_agree_on_the_reports() {
    let (mut cq, mut cc) = pair();
    let log = qso(&mut cq, &mut cc, &[]);
    assert_eq!(
        log,
        [
            "CQ W1BAW FN42",
            "W1BAW K1ABC FN31",
            "K1ABC W1BAW -14",
            "W1BAW K1ABC R-09",
            "K1ABC W1BAW RR73",
            "W1BAW K1ABC 73"
        ]
    );
    let (a, b) = (
        cq.take_done().expect("cq side logged"),
        cc.take_done().expect("caller logged"),
    );
    assert_eq!((a.call.as_str(), a.grid.as_str()), ("K1ABC", "FN31"));
    assert_eq!(b.call.as_str(), "W1BAW");
    // What one sent the other received.
    assert_eq!((a.sent_db, a.rcvd_db), (b.rcvd_db, b.sent_db));
    assert_eq!((a.sent_db, a.rcvd_db), (-14, -9));
    // Reported once only.
    assert!(cq.take_done().is_none() && cc.take_done().is_none());
    assert_eq!((cq.state(), cc.state()), (State::Idle, State::Idle));
}

#[test]
fn a_lost_message_is_sent_again_and_the_contact_still_completes() {
    // Lose each of the first seven messages in turn.
    for lost in 0..7 {
        let (mut cq, mut cc) = pair();
        let log = qso(&mut cq, &mut cc, &[lost]);
        assert!(cq.take_done().is_some(), "message {lost} lost: {log:?}");
        // The caller learns it is complete from RR73; if that was the lost
        // one, it asks again and still gets there.
        assert!(cc.take_done().is_some(), "message {lost} lost: {log:?}");
    }
}

#[test]
fn a_station_is_called_until_it_answers_or_we_stop() {
    let mut cc = Sequencer::new("K1ABC", "FN31");
    cc.answer("W1BAW", -9);
    for _ in 0..600 {
        assert_eq!(cc.next_tx().unwrap().as_str(), "W1BAW K1ABC FN31");
    }
    assert!(cc.hear("K1ABC W1BAW -07", -9)); // and still answers
    for _ in 0..600 {
        assert_eq!(cc.next_tx().unwrap().as_str(), "W1BAW K1ABC R-09");
    }
    cc.abort();
    assert!(cc.next_tx().is_none());
    assert!(cc.take_done().is_none());
}

#[test]
fn a_caller_gone_silent_is_given_up_on_and_cq_goes_on() {
    let mut cq = Sequencer::new("W1BAW", "FN42");
    cq.call_cq();
    assert!(cq.hear("W1BAW K1ABC FN31", -5));
    for _ in 0..MAX_TRIES {
        assert_eq!(cq.next_tx().unwrap().as_str(), "K1ABC W1BAW -05");
    }
    for _ in 0..50 {
        assert_eq!(cq.next_tx().unwrap().as_str(), "CQ W1BAW FN42");
    }
    assert_eq!((cq.state(), cq.partner()), (State::Cq, ""));
    assert!(cq.take_done().is_none());
    assert!(cq.hear("W1BAW N2XYZ FN20", -3)); // the next one is worked
}

#[test]
fn a_complete_contact_ends_by_itself() {
    let mut cq = Sequencer::new("W1BAW", "FN42");
    cq.call_cq();
    assert!(cq.hear("W1BAW K1ABC FN31", -5));
    assert!(cq.hear("W1BAW K1ABC R-12", -5));
    for _ in 0..MAX_TRIES {
        assert_eq!(cq.next_tx().unwrap().as_str(), "K1ABC W1BAW RR73");
    }
    assert!(cq.next_tx().is_none());
    assert_eq!(cq.state(), State::Idle);
}

#[test]
fn calling_cq_goes_on_until_answered() {
    let mut cq = Sequencer::new("W1BAW", "FN42");
    cq.call_cq();
    for _ in 0..50 {
        assert_eq!(cq.next_tx().unwrap().as_str(), "CQ W1BAW FN42");
    }
    assert!(!cq.hear("W1BAW K1ABC FN31 extra", -5));
    assert!(cq.hear("W1BAW K1ABC FN31", -5));
    assert_eq!(cq.partner(), "K1ABC");
}

#[test]
fn other_stations_are_ignored_once_a_contact_runs() {
    let (mut cq, _) = pair();
    assert!(cq.hear("W1BAW K1ABC FN31", -5));
    assert_eq!(cq.next_tx().unwrap().as_str(), "K1ABC W1BAW -05");
    // A third station calls, and one that is not for us.
    assert!(!cq.hear("W1BAW N2XYZ FN20", -3));
    assert!(!cq.hear("K1ABC N2XYZ R-04", -3));
    assert!(!cq.hear("CQ N2XYZ FN20", -3));
    // The right step, from the wrong station: must not complete the contact.
    assert!(!cq.hear("W1BAW N2XYZ R-04", -3));
    assert!(cq.take_done().is_none());
    assert_eq!(cq.partner(), "K1ABC");
    // And the partner sending the wrong step does nothing.
    assert!(!cq.hear("W1BAW K1ABC RR73", -5));
    assert_eq!(cq.state(), ft8::qso::State::SendReport);
}

#[test]
fn reports_are_clamped_and_every_text_packs() {
    for snr in [-60, -30, -7, 0, 5, 30, 60] {
        let mut cq = Sequencer::new("W1BAW", "FN42");
        cq.call_cq();
        assert!(cq.hear("W1BAW K1ABC FN31", snr));
        let t = cq.next_tx().unwrap();
        let back = over_the_air(t.as_str());
        assert_eq!(back, t.as_str());
        let r: i32 = back.rsplit(' ').next().unwrap().parse().unwrap();
        assert_eq!(r, snr.clamp(-30, 30));
    }
}
