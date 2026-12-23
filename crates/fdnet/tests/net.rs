use fdnet::wire::{entry, handle, parse, request, status, Msg, MSG_MAX};
use fdnet::{Contact, Entry, Error, Log, Mode, Tally, Text, What};

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    fn below(&mut self, n: u64) -> u64 {
        self.next() % n
    }
}

const BANDS_KHZ: [u32; 6] = [3550, 7040, 14050, 21050, 28050, 50100];

fn contact(rng: &mut Rng, t: u32) -> Contact {
    // A small pool of calls so dupes happen.
    let n = rng.below(40);
    let call = format!("N{}CALL", n % 10) + &"X".repeat((n / 10) as usize);
    Contact {
        time: t,
        khz: BANDS_KHZ[rng.below(6) as usize] + rng.below(20) as u32,
        mode: Mode::from_code(rng.below(3) as u8).unwrap(),
        call: Text::new(call.as_bytes()).unwrap(),
        class: Text::new(b"2A").unwrap(),
        section: Text::new(b"RI").unwrap(),
    }
}

/// A network of nodes over a lossy, reordering broadcast medium.
struct Net {
    logs: Vec<Log<1024>>,
    queue: Vec<(usize, Vec<u8>, u64)>, // (from, bytes, deliver at)
    now: u64,
    loss: u64, // percent
    up: Vec<bool>,
    rng: Rng,
}

impl Net {
    fn new(n: usize, loss: u64, seed: u64) -> Self {
        Net {
            logs: (1..=n as u8).map(Log::new).collect(),
            queue: Vec::new(),
            now: 0,
            loss,
            up: vec![true; n],
            rng: Rng(seed | 1),
        }
    }
    fn send(&mut self, from: usize, b: &[u8]) {
        let delay = 1 + self.rng.below(5);
        self.queue.push((from, b.to_vec(), self.now + delay));
    }
    fn log(&mut self, i: usize, c: Contact) {
        let e = self.logs[i].log(c).unwrap();
        let mut out = [0u8; MSG_MAX];
        let n = entry(self.logs[i].me(), &e, &mut out).unwrap();
        if self.up[i] {
            self.send(i, &out[..n]);
        }
    }
    fn void(&mut self, i: usize, node: u8, seq: u32) {
        let e = self.logs[i].void(node, seq).unwrap();
        let mut out = [0u8; MSG_MAX];
        let n = entry(self.logs[i].me(), &e, &mut out).unwrap();
        self.send(i, &out[..n]);
    }
    fn tick(&mut self, statuses: bool) {
        self.now += 1;
        if statuses {
            for i in 0..self.logs.len() {
                if self.up[i] && self.rng.below(3) == 0 {
                    let mut out = [0u8; MSG_MAX];
                    let n = status(&self.logs[i], &mut out).unwrap();
                    self.send(i, &out[..n]);
                }
            }
        }
        let due: Vec<_> = {
            let now = self.now;
            let (due, rest): (Vec<_>, Vec<_>) = self.queue.drain(..).partition(|q| q.2 <= now);
            self.queue = rest;
            due
        };
        for (from, b, _) in due {
            for to in 0..self.logs.len() {
                if to == from || !self.up[to] || !self.up[from] || self.rng.below(100) < self.loss {
                    continue;
                }
                let mut replies = Vec::new();
                handle(&mut self.logs[to], &b, &mut |m: &[u8]| {
                    replies.push(m.to_vec())
                });
                for r in replies {
                    self.send(to, &r);
                }
            }
        }
    }
    /// Run with STATUS messages until every node holds the same entries;
    /// the ticks it took.
    fn settle(&mut self) -> u32 {
        for k in 0..20_000 {
            self.tick(true);
            let key = |l: &Log<1024>| {
                let mut v = l.nodes().to_vec();
                v.sort();
                v
            };
            let k0 = key(&self.logs[0]);
            if self.logs.iter().all(|l| key(l) == k0) {
                return k;
            }
        }
        20_000
    }
    fn same(&self) -> Tally {
        let t0 = self.logs[0].tally();
        let mut set0: Vec<Entry> = self.logs[0].entries().copied().collect();
        set0.sort_by_key(|e| (e.node, e.seq));
        for l in &self.logs[1..] {
            let mut s: Vec<Entry> = l.entries().copied().collect();
            s.sort_by_key(|e| (e.node, e.seq));
            assert_eq!(s, set0, "node {} differs", l.me());
            assert_eq!(l.tally(), t0, "node {} score differs", l.me());
        }
        t0
    }
}

/// Reference score computed directly from all the contacts.
fn reference(all: &[(u8, u32, Contact)], voided: &[(u8, u32)]) -> Tally {
    let mut live: Vec<&(u8, u32, Contact)> = all
        .iter()
        .filter(|e| !voided.contains(&(e.0, e.1)))
        .collect();
    live.sort_by_key(|e| (e.2.time, e.0, e.1));
    let mut t = Tally {
        voided: (all.len() - live.len()) as u32,
        ..Tally::default()
    };
    let mut seen: Vec<(Vec<u8>, &str, Mode)> = Vec::new();
    for (_, _, c) in live {
        let k = (c.call.as_bytes().to_vec(), c.band(), c.mode);
        if seen.contains(&k) {
            t.dupes += 1;
        } else {
            seen.push(k);
            t.contacts += 1;
            t.points += if c.mode == Mode::Phone { 1 } else { 2 };
            t.by_mode[c.mode.code() as usize] += 1;
        }
    }
    t
}

#[test]
fn four_stations_lossy_network_agree() {
    for (loss, seed) in [(0, 1), (30, 2), (60, 3)] {
        let mut net = Net::new(4, loss, seed);
        let mut all = Vec::new();
        let mut t = 1_750_000_000u32;
        for step in 0..600 {
            if step % 2 == 0 {
                let i = net.rng.below(4) as usize;
                let c = contact(&mut net.rng, t);
                t += 7;
                net.log(i, c);
                let me = net.logs[i].me();
                all.push((me, net.logs[i].have(me), c));
            }
            net.tick(step % 5 == 0);
        }
        let ticks = net.settle();
        println!("loss {loss}%: agreed {ticks} ticks after the last contact");
        assert!(ticks < 2000, "loss {loss}%: {ticks} ticks");
        let got = net.same();
        assert_eq!(got, reference(&all, &[]), "loss {loss}%");
        assert_eq!(got.contacts + got.dupes, 300);
        assert!(got.dupes > 20, "the test should make dupes: {}", got.dupes);
    }
}

#[test]
fn voids_and_the_same_contact_logged_twice() {
    let mut net = Net::new(3, 20, 9);
    let c = |call: &[u8], khz, mode, time| Contact {
        time,
        khz,
        mode,
        call: Text::new(call).unwrap(),
        class: Text::new(b"1D").unwrap(),
        section: Text::new(b"CT").unwrap(),
    };
    // Two stations log K2XYZ on 20 m CW, the second a minute later: one
    // counts, one is a dupe, on every node.
    net.log(0, c(b"K2XYZ", 14030, Mode::Cw, 1000));
    net.log(1, c(b"k2xyz", 14060, Mode::Cw, 1060));
    // Same call on 40 m and on 20 m phone: both count.
    net.log(2, c(b"K2XYZ", 7030, Mode::Cw, 1100));
    net.log(2, c(b"K2XYZ", 14250, Mode::Phone, 1200));
    net.settle();
    let t = net.same();
    assert_eq!((t.contacts, t.dupes, t.points), (3, 1, 5));
    // Node 3 strikes out node 1's first contact (a typo): node 2's
    // contact now counts.
    net.void(2, 1, 1);
    net.settle();
    let t = net.same();
    assert_eq!((t.contacts, t.dupes, t.voided, t.points), (3, 0, 1, 5));
    assert!(net.logs[0].is_dupe(&c(b"K2XYZ", 14070, Mode::Cw, 2000)));
    assert!(!net.logs[0].is_dupe(&c(b"K2XYZ", 21030, Mode::Cw, 2000)));
}

#[test]
fn a_station_offline_catches_up() {
    let mut net = Net::new(3, 10, 5);
    let mut all = Vec::new();
    let mut t = 2000u32;
    net.up[2] = false;
    for step in 0..200 {
        let i = (step % 3) as usize;
        let c = contact(&mut net.rng, t);
        t += 11;
        net.log(i, c);
        let me = net.logs[i].me();
        all.push((me, net.logs[i].have(me), c));
        net.tick(true);
    }
    // While apart the two sides differ.
    assert_ne!(net.logs[2].len(), net.logs[0].len());
    net.up[2] = true;
    net.settle();
    assert_eq!(net.same(), reference(&all, &[]));
    assert_eq!(net.logs[0].len(), 200);
}

#[test]
fn out_of_order_entries_wait_for_the_gap() {
    let mut a: Log<64> = Log::new(1);
    let mut b: Log<64> = Log::new(2);
    let mut r = Rng(7);
    let e1 = a.log(contact(&mut r, 1)).unwrap();
    let e2 = a.log(contact(&mut r, 2)).unwrap();
    assert_eq!(b.take(e2), Ok(false));
    assert_eq!(b.have(1), 0);
    assert_eq!(b.take(e1), Ok(true));
    assert_eq!(b.take(e1), Ok(false), "a repeat is ignored");
    assert_eq!(b.take(e2), Ok(true));
    assert_eq!(b.have(1), 2);
}

#[test]
fn limits() {
    let mut a: Log<4> = Log::new(1);
    let mut r = Rng(3);
    for k in 0..4 {
        a.log(contact(&mut r, k)).unwrap();
    }
    assert_eq!(a.log(contact(&mut r, 9)), Err(Error::Full));
    assert_eq!(a.refused, 1);
    let mut b: Log<64> = Log::new(1);
    let mut off = contact(&mut r, 1);
    off.khz = 5000; // not an amateur band
    assert_eq!(b.log(off), Err(Error::Invalid));
    assert!(Text::<4>::new(b"TOOLONG").is_none());
    assert!(Text::<12>::new(b"N0 CALL").is_none());
    assert!(Text::<12>::new(b"").is_none());
    // Seventeen nodes: the last is refused.
    let mut c: Log<64> = Log::new(1);
    for n in 1..=17u8 {
        let e = Entry {
            node: n,
            seq: 1,
            what: What::Void { node: 99, seq: 1 },
        };
        let r = c.take(e);
        if n <= 16 {
            assert_eq!(r, Ok(true))
        } else {
            assert_eq!(r, Err(Error::TooManyNodes))
        }
    }
}

#[test]
fn messages_round_trip_and_damage_is_ignored() {
    let mut r = Rng(11);
    let mut a: Log<64> = Log::new(5);
    let e = a.log(contact(&mut r, 77)).unwrap();
    let v = a.void(5, 1).unwrap();
    let mut out = [0u8; MSG_MAX];
    for x in [e, v] {
        let n = entry(5, &x, &mut out).unwrap();
        assert_eq!(
            parse(&out[..n]),
            Some(Msg::Entry {
                sender: 5,
                entry: x
            })
        );
        // Every single-bit change and every cut is refused.
        for i in 0..n {
            for bit in 0..8 {
                let mut m = out[..n].to_vec();
                m[i] ^= 1 << bit;
                assert_eq!(parse(&m), None, "byte {i} bit {bit}");
            }
            assert_eq!(parse(&out[..i]), None);
        }
    }
    let n = status(&a, &mut out).unwrap();
    assert!(matches!(
        parse(&out[..n]),
        Some(Msg::Status {
            sender: 5,
            n: 1,
            ..
        })
    ));
    let n = request(5, 6, 5, 1, 200, &mut out).unwrap();
    assert_eq!(
        parse(&out[..n]),
        Some(Msg::Request {
            sender: 5,
            to: 6,
            of: 5,
            from: 1,
            count: 32
        })
    );
    // Random junk never panics and never changes the log.
    let before = a.len();
    for _ in 0..20000 {
        let len = r.below(90) as usize;
        let junk: Vec<u8> = (0..len).map(|_| r.next() as u8).collect();
        handle(&mut a, &junk, &mut |_| panic!("answered junk"));
    }
    assert_eq!(a.len(), before);
}

#[test]
fn tally_time_for_a_big_log() {
    let mut a: Log<2048> = Log::new(1);
    let mut r = Rng(13);
    for k in 0..2000 {
        a.log(contact(&mut r, k)).unwrap();
    }
    let t0 = std::time::Instant::now();
    let t = a.tally();
    println!("tally of 2000 entries: {:?} on the PC", t0.elapsed());
    assert_eq!(t.contacts + t.dupes, 2000);
    println!("Log<1024> is {} bytes", std::mem::size_of::<Log<1024>>());
}

#[test]
fn the_sender_of_each_kind_of_message_and_none_for_damage() {
    let mut r = Rng(5);
    let mut a: Log<16> = Log::new(9);
    let e = a.log(contact(&mut r, 1)).unwrap();
    let mut out = [0u8; MSG_MAX];
    let n = entry(9, &e, &mut out).unwrap();
    assert_eq!(fdnet::wire::sender(&out[..n]), Some(9));
    out[n - 1] ^= 1;
    assert_eq!(fdnet::wire::sender(&out[..n]), None);
    let n = status(&a, &mut out).unwrap();
    assert_eq!(fdnet::wire::sender(&out[..n]), Some(9));
    let n = request(12, 9, 9, 1, 1, &mut out).unwrap();
    assert_eq!(fdnet::wire::sender(&out[..n]), Some(12));
    assert_eq!(fdnet::wire::sender(&[]), None);
}
