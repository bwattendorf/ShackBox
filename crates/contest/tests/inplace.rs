//! `ContestLog::init_in` makes the log `new` makes, in place: from a thread
//! whose stack is under a third of the log's size, and then used as a log.
use contest::{fieldday, ContestLog, Entry};
use std::mem::MaybeUninit;

#[test]
fn a_log_made_in_place_is_the_log_new_makes() {
    let t = std::thread::Builder::new()
        .stack_size(16 * 1024)
        .spawn(|| {
            let mut slot: Box<MaybeUninit<ContestLog<500>>> = Box::new_uninit();
            let log = ContestLog::init_in(&mut slot, fieldday::rules());
            assert!(std::mem::size_of::<ContestLog<500>>() > 3 * 16 * 1024);
            let e =
                Entry::new("K1ABC", 20260627, 180100, 14_025_000, "CW").exchange("1B CT", "3A CT");
            let o = log.add(e).map(|o| (o.dupe, o.points));
            (
                log.len(),
                log.rules().contest.as_bytes().to_vec(),
                o,
                log.qso_points(),
            )
        })
        .expect("thread");
    let got = t.join().expect("ran out of stack");
    let mut want_log = ContestLog::<500>::new(fieldday::rules());
    let e = Entry::new("K1ABC", 20260627, 180100, 14_025_000, "CW").exchange("1B CT", "3A CT");
    let o = want_log.add(e).map(|o| (o.dupe, o.points));
    assert_eq!(
        got,
        (
            1,
            want_log.rules().contest.as_bytes().to_vec(),
            o,
            want_log.qso_points()
        )
    );
}
