//! `Log::init_in` makes the log `new` makes, in place: from a thread whose
//! stack is under half the log's size, and then used as a log.
use fdnet::{Contact, Log, Mode, Text};
use std::mem::MaybeUninit;

fn k1abc(time: u32, khz: u32) -> Contact {
    Contact {
        time,
        khz,
        mode: Mode::Cw,
        call: Text::new(b"K1ABC").expect("call"),
        class: Text::new(b"3A").expect("class"),
        section: Text::new(b"CT").expect("section"),
    }
}

fn use_log(log: &mut Log<1024>) -> (u8, usize, u32, bool, fdnet::Tally, Vec<(u8, u32)>) {
    let e = log.log(k1abc(1000, 14025)).map(|e| e.seq);
    let d = log.log(k1abc(1100, 14030)).map(|e| e.seq);
    (
        log.me(),
        log.len(),
        e.unwrap_or(0) + d.unwrap_or(0),
        log.is_dupe(&k1abc(0, 14040)),
        log.tally(),
        log.nodes().to_vec(),
    )
}

#[test]
fn a_log_made_in_place_is_the_log_new_makes() {
    let t = std::thread::Builder::new()
        .stack_size(16 * 1024)
        .spawn(|| {
            assert!(std::mem::size_of::<Log<1024>>() > 2 * 16 * 1024);
            let mut slot: Box<MaybeUninit<Log<1024>>> = Box::new_uninit();
            let log = Log::init_in(&mut slot, 3);
            use_log(log)
        })
        .expect("thread");
    let got = t.join().expect("ran out of stack");
    let mut want = Box::new(Log::<1024>::new(3));
    assert_eq!(got, use_log(&mut want));
    assert_eq!(got.4.contacts, 1);
    assert_eq!(got.4.dupes, 1);
}
