//! A node that restarts (its log made afresh) must not number its next
//! entry 1 again: the others already hold its entries 1, 2, ... and would
//! take a new contact numbered 1 as a repeat, so the logs would never agree
//! again. The number goes on from the highest of this node's own entries
//! seen on the network (a STATUS or an ENTRY) or given by the caller (from
//! the card).
use fdnet::wire::{entry, handle, status, MSG_MAX};
use fdnet::{Contact, Entry, Log, Mode, Text};

type L = Log<64>;

fn c(time: u32, khz: u32, call: &str) -> Contact {
    Contact {
        time,
        khz,
        mode: Mode::Cw,
        call: Text::new(call.as_bytes()).expect("call"),
        class: Text::new(b"2A").expect("class"),
        section: Text::new(b"CT").expect("section"),
    }
}

fn msg_entry(log: &L, e: &Entry) -> Vec<u8> {
    let mut out = [0u8; MSG_MAX];
    let n = entry(log.me(), e, &mut out).expect("entry fits");
    out[..n].to_vec()
}

fn msg_status(log: &L) -> Vec<u8> {
    let mut out = [0u8; MSG_MAX];
    let n = status(log, &mut out).expect("status fits");
    out[..n].to_vec()
}

/// Deliver `queue` to every node but its sender, answers too, and swap
/// STATUS until nothing more moves (no loss).
fn settle(logs: &mut [&mut L], mut queue: Vec<(usize, Vec<u8>)>) {
    for _ in 0..20 {
        for (i, l) in logs.iter().enumerate() {
            queue.push((i, msg_status(l)));
        }
        while let Some((from, m)) = queue.pop() {
            for (i, l) in logs.iter_mut().enumerate() {
                if i != from {
                    handle(l, &m, &mut |b: &[u8]| queue.push((i, b.to_vec())));
                }
            }
        }
    }
}

fn sorted(log: &L) -> Vec<Entry> {
    let mut v: Vec<Entry> = log.entries().copied().collect();
    v.sort_by_key(|e| (e.node, e.seq));
    v
}

/// Node 1 logs three contacts, node 2 gets them; node 1 restarts.
fn before_restart() -> (Box<L>, Box<L>) {
    let mut a = Box::new(L::new(1));
    let mut b = Box::new(L::new(2));
    let mut q = Vec::new();
    for (t, call) in [(100, "K1ABC"), (200, "N0CALL"), (300, "K2XYZ")] {
        let e = a.log(c(t, 14030, call)).expect("logged");
        q.push((0, msg_entry(&a, &e)));
    }
    settle(&mut [&mut a, &mut b], q);
    assert_eq!(b.have(1), 3);
    (Box::new(L::new(1)), b)
}

#[test]
fn after_a_restart_the_number_goes_on_from_what_the_network_holds() {
    let (mut a, mut b) = before_restart();
    // The restarted node hears node 2's STATUS (node 1: 3 entries) and asks
    // for them; before the answers arrive, it logs a new contact.
    let mut asked = Vec::new();
    handle(&mut a, &msg_status(&b), &mut |m: &[u8]| {
        asked.push((0, m.to_vec()))
    });
    assert_eq!(asked.len(), 1, "a REQUEST for node 1's entries");
    let e = a.log(c(400, 7030, "K3DEF")).expect("logged");
    assert_eq!(e.seq, 4, "numbered after the three the others hold");
    // Logged here, so it counts here at once.
    assert!(a.is_dupe(&c(0, 7040, "K3DEF")));
    assert_eq!(a.tally().contacts, 1);
    let mut q = asked;
    q.push((0, msg_entry(&a, &e)));
    settle(&mut [&mut a, &mut b], q);
    // Both hold all four, the same, and score the same.
    assert_eq!(a.have(1), 4);
    assert_eq!(b.have(1), 4);
    assert_eq!(sorted(&a), sorted(&b));
    assert_eq!(a.tally(), b.tally());
    assert_eq!(a.tally().contacts, 4);
}

#[test]
fn the_caller_restores_the_number_from_the_card() {
    let (mut a, mut b) = before_restart();
    assert_eq!(a.last_own(), 0);
    a.resume(3);
    assert_eq!(a.last_own(), 3);
    // Logged before anything is heard, and its ENTRY is lost: the STATUS
    // swaps still bring both logs together.
    let e = a.log(c(400, 7030, "K3DEF")).expect("logged");
    assert_eq!(e.seq, 4);
    assert_eq!(a.have(1), 0, "1 to 3 not held yet");
    settle(&mut [&mut a, &mut b], Vec::new());
    assert_eq!((a.have(1), b.have(1)), (4, 4));
    assert_eq!(sorted(&a), sorted(&b));
    assert_eq!(a.tally(), b.tally());
    assert_eq!(a.last_own(), 4);
}

#[test]
fn an_own_entry_heard_from_another_node_raises_the_number() {
    let (mut a, b) = before_restart();
    // Node 2 answers someone with node 1's entry 3: heard out of order, not
    // kept, but its number is in use.
    let e3 = *b.get(1, 3).expect("held");
    handle(&mut a, &msg_entry(&b, &e3), &mut |_: &[u8]| ());
    assert_eq!(a.len(), 0);
    assert_eq!(a.log(c(400, 7030, "K3DEF")).expect("logged").seq, 4);
}

#[test]
fn resume_never_lowers_the_number() {
    let mut a = L::new(1);
    a.log(c(100, 14030, "K1ABC")).expect("logged");
    a.log(c(200, 14030, "N0CALL")).expect("logged");
    a.resume(1);
    assert_eq!(a.last_own(), 2);
    assert_eq!(a.void(1, 1).expect("voided").seq, 3);
    a.resume(10);
    assert_eq!(a.log(c(300, 7030, "K2XYZ")).expect("logged").seq, 11);
    assert_eq!(a.last_own(), 11);
    // Held: 1, 2, 3 in order; 11 ahead of the gap.
    assert_eq!(a.have(1), 3);
    assert_eq!(a.len(), 4);
    // The void struck out entry 1; the contact numbered 11 counts.
    assert_eq!(a.tally().contacts, 2);
    assert_eq!(a.tally().voided, 1);
}

#[test]
fn numbers_run_out_cleanly() {
    let mut a = L::new(1);
    a.resume(u32::MAX);
    assert!(a.log(c(100, 14030, "K1ABC")).is_err());
    assert_eq!(a.len(), 0);
}

/// The protocol's check value (CRC-16/X-25), to forge a message as anyone
/// on the network can.
fn crc16(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &b in data {
        crc ^= b as u16;
        for _ in 0..8 {
            crc = if crc & 1 != 0 {
                (crc >> 1) ^ 0x8408
            } else {
                crc >> 1
            };
        }
    }
    !crc
}

/// A STATUS from `sender` saying it holds `held` of node `node`'s entries.
fn forged_status(sender: u8, node: u8, held: u32) -> Vec<u8> {
    let mut m = vec![b'F', b'D', 1, 1, sender, 1, node];
    m.extend_from_slice(&held.to_le_bytes());
    let c = crc16(&m);
    m.extend_from_slice(&c.to_le_bytes());
    m
}

/// Anyone on the network can send a STATUS or ENTRY claiming this node's
/// numbers reach u32::MAX (there is no sign-on). That must not use up the
/// numbers: the node keeps logging and voiding, and the number kept for
/// the card stays a real one.
#[test]
fn a_forged_huge_own_number_from_the_network_is_ignored() {
    let mut a = L::new(1);
    let b = L::new(2);
    a.log(c(100, 14030, "K1ABC")).expect("logged");
    // The forged STATUS is a well-formed message.
    assert!(fdnet::wire::parse(&forged_status(2, 1, 5)).is_some());
    handle(&mut a, &forged_status(2, 1, u32::MAX), &mut |_: &[u8]| ());
    let e = Entry {
        node: 1,
        seq: u32::MAX - 1,
        what: fdnet::What::Void { node: 1, seq: 1 },
    };
    handle(&mut a, &msg_entry(&b, &e), &mut |_: &[u8]| ());
    assert_eq!(a.last_own(), 1);
    assert_eq!(a.log(c(200, 14030, "N0CALL")).expect("still logs").seq, 2);
    assert_eq!(a.void(1, 1).expect("still voids").seq, 3);
    // A real number seen on the network (after a restart) still counts.
    handle(&mut a, &forged_status(2, 1, 9), &mut |_: &[u8]| ());
    assert_eq!(a.log(c(300, 7030, "K2XYZ")).expect("logged").seq, 10);
}
