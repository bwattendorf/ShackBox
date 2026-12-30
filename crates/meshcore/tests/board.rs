//! A made-up board on the other end, laid out as MeshCore's companion
//! firmware sends its frames.

use meshcore::client::{ANSWER_MS, MESSAGES, NODES, POLL_MS};
use meshcore::{Client, Link, SendState, Target, FRAME_MAX, TEXT_MAX};

struct Board {
    channels: Vec<&'static str>,
    nodes: Vec<Vec<u8>>,
    queue: Vec<Vec<u8>>,
    asked: Vec<Vec<u8>>,
    mute: bool,
    refuse: Option<u8>,
}

fn node(id: u8, name: &str, lat: i32, lon: i32) -> Vec<u8> {
    let mut f = vec![3u8];
    f.extend([id; 32]);
    f.extend([1, 0, 0]);
    f.extend([0; 64]);
    let mut n = name.as_bytes().to_vec();
    n.resize(32, 0);
    f.extend(n);
    f.extend(1_798_000_000u32.to_le_bytes());
    f.extend(lat.to_le_bytes());
    f.extend(lon.to_le_bytes());
    f.extend([0; 4]);
    assert_eq!(f.len(), 148);
    f
}

fn channel_msg(ch: u8, snr4: i8, text: &[u8]) -> Vec<u8> {
    let mut f = vec![0x11, snr4 as u8, 0, 0, ch, 0xFF, 0];
    f.extend(1_798_000_001u32.to_le_bytes());
    f.extend(text);
    f
}

fn wire(f: &[u8]) -> Vec<u8> {
    let mut w = vec![b'>', f.len() as u8, (f.len() >> 8) as u8];
    w.extend(f);
    w
}

impl Board {
    fn new() -> Board {
        Board {
            channels: vec!["Public", "#test", ""],
            nodes: vec![
                node(1, "Anna", 0, 0),
                node(2, "Hill repeater", 41_000_000, -71_500_000),
            ],
            queue: vec![],
            asked: vec![],
            mute: false,
            refuse: None,
        }
    }

    fn answer(&mut self, bytes: &[u8]) -> Vec<Vec<u8>> {
        assert_eq!(bytes[0], b'<');
        let len = usize::from(bytes[1]) | usize::from(bytes[2]) << 8;
        assert!(len == bytes.len() - 3 && len <= FRAME_MAX);
        let c = bytes[3..].to_vec();
        self.asked.push(c.clone());
        if self.mute {
            return vec![];
        }
        match c[0] {
            22 => {
                assert_eq!(c, [22, 3]);
                let mut f = vec![0x0D, 12, 175, self.channels.len() as u8, 0x40, 0xE2, 1, 0];
                f.resize(82, 0);
                vec![f]
            }
            1 => {
                assert_eq!(&c[8..], b"ShackBox");
                let mut f = vec![5, 1, 22, 22];
                f.extend([9; 32]);
                f.extend([0; 12]);
                f.extend(910_525u32.to_le_bytes());
                f.extend(62_500u32.to_le_bytes());
                f.extend([7, 5]);
                f.extend(b"My board");
                vec![f]
            }
            6 => vec![vec![0]],
            31 => {
                let mut f = vec![0x12, c[1]];
                let mut n = self.channels[usize::from(c[1])].as_bytes().to_vec();
                n.resize(32, 0);
                f.extend(n);
                f.extend([0xAA; 16]);
                vec![f]
            }
            4 => {
                let mut v = vec![vec![2, self.nodes.len() as u8, 0, 0, 0]];
                v.extend(self.nodes.clone());
                v.push(vec![4, 0, 0, 0, 0]);
                v
            }
            10 if self.queue.is_empty() => vec![vec![10]],
            10 => vec![self.queue.remove(0)],
            2 | 3 => match self.refuse {
                Some(e) => vec![vec![1, e]],
                None if c[0] == 3 => vec![vec![0]],
                None => vec![vec![6, 0, 0x78, 0x56, 0x34, 0x12, 0x10, 0x27, 0, 0]],
            },
            x => panic!("command {x}"),
        }
    }
}

/// Until nothing more is asked; the board's bytes come @cut at a time.
fn settle(c: &mut Client, b: &mut Board, now: &mut u32, cut: usize) {
    for _ in 0..1000 {
        *now = now.wrapping_add(10);
        let Some(out) = c.poll(*now).map(<[u8]>::to_vec) else {
            return;
        };
        for f in b.answer(&out) {
            for part in wire(&f).chunks(cut) {
                c.received(*now, part);
            }
        }
    }
    panic!("never settles");
}

fn ready() -> (Client, Board, u32) {
    let (mut c, mut b, mut now) = (Client::new(), Board::new(), 0u32.wrapping_sub(50));
    c.connected(now, 1_798_000_000);
    assert_eq!(c.link, Link::Starting);
    settle(&mut c, &mut b, &mut now, 1);
    (c, b, now)
}

#[test]
fn start() {
    let (c, b, _) = ready();
    assert_eq!(c.link, Link::Ready);
    assert_eq!((c.name.as_str(), c.khz), ("My board", 910_525));
    let names: Vec<_> = c.channels().iter().map(|c| c.as_str()).collect();
    assert_eq!(names, ["Public", "#test", ""]);
    assert_eq!(c.nodes().len(), 2);
    let hill = c.node(&[2; 6]).unwrap();
    assert_eq!(
        (hill.name.as_str(), hill.lat, hill.lon),
        ("Hill repeater", 41_000_000, -71_500_000)
    );
    let order: Vec<_> = b.asked.iter().map(|a| a[0]).collect();
    assert_eq!(order, [22, 1, 6, 31, 31, 31, 4, 10]);
}

#[test]
fn no_time_no_clock_set() {
    let (mut c, mut b, mut now) = (Client::new(), Board::new(), 0);
    c.connected(now, 0);
    settle(&mut c, &mut b, &mut now, 200);
    assert_eq!(c.link, Link::Ready);
    assert!(b.asked.iter().all(|a| a[0] != 6));
    assert!(!c.send(Target::Channel(0), "hi", 0));
}

#[test]
fn messages() {
    let (mut c, mut b, mut now) = ready();
    b.queue
        .push(channel_msg(0, -22, "Anna: hello \u{1F600}\n".as_bytes()));
    b.queue.push(vec![0x1B, 0, 0, 0, 0, 0, 1, 1, 1, 7]); // data: skipped, not the end
    let mut direct = vec![0x10, 8, 0, 0, 1, 1, 1, 1, 1, 1, 0, 2];
    direct.extend(5u32.to_le_bytes());
    direct.extend(*b"SIGNroom text");
    b.queue.push(direct);
    let mut old = vec![0x08, 1, 0, 0];
    old.extend(6u32.to_le_bytes());
    old.extend(*b"old\xFFkind");
    b.queue.push(old);
    settle(&mut c, &mut b, &mut now, 7);
    assert!(c.messages().is_empty()); // nothing asked for before the notice
    c.received(now, &wire(&[0x83]));
    settle(&mut c, &mut b, &mut now, 7);
    let m = c.messages();
    assert_eq!(m.len(), 3);
    assert_eq!(
        (m[0].with, m[0].snr4, m[0].text.as_str()),
        (Target::Channel(0), Some(-22), "Anna: hello \u{1F600} ")
    );
    assert_eq!(
        (m[1].with, m[1].time, m[1].text.as_str()),
        (Target::Node([1; 6]), 5, "room text")
    );
    assert_eq!(
        (m[2].with, m[2].snr4, m[2].text.as_str()),
        (Target::Channel(1), None, "old?kind")
    );

    for i in 0..MESSAGES + 5 {
        b.queue.push(channel_msg(0, 0, format!("n{i}").as_bytes()));
    }
    now = now.wrapping_add(POLL_MS); // without a notice too
    settle(&mut c, &mut b, &mut now, 64);
    assert_eq!(c.messages().len(), MESSAGES);
    assert_eq!(c.messages()[0].text.as_str(), "n5");
}

#[test]
fn sending() {
    let (mut c, mut b, mut now) = ready();
    let n = b.asked.len();
    for (to, t) in [
        (Target::Channel(0), ""),
        (Target::Channel(0), "  "),
        (Target::Channel(0), &"x".repeat(TEXT_MAX + 1)),
        (Target::Channel(2), "an unnamed slot"),
        (Target::Channel(9), "none"),
        (Target::Node([7; 6]), "a stranger"),
    ] {
        assert!(!c.send(to, t, 100));
    }
    settle(&mut c, &mut b, &mut now, 9);
    assert_eq!(b.asked.len(), n);

    assert!(c.send(Target::Channel(1), "Hello", 1_234_567_890));
    assert!(!c.send(Target::Channel(1), "again", 1_234_567_891));
    settle(&mut c, &mut b, &mut now, 9);
    // the document's own example
    assert_eq!(
        b.asked[n],
        [3, 0, 1, 0xD2, 2, 0x96, 0x49, 0x48, 0x65, 0x6C, 0x6C, 0x6F]
    );
    assert_eq!(c.send, SendState::Sent);
    assert!(c.messages()[0].mine);

    assert!(c.send(Target::Node([1; 6]), &"y".repeat(TEXT_MAX), 7));
    settle(&mut c, &mut b, &mut now, 9);
    assert_eq!(
        b.asked[n + 1][..13],
        [2, 0, 0, 7, 0, 0, 0, 1, 1, 1, 1, 1, 1]
    );
    assert_eq!(c.send, SendState::Sent);
    c.received(now, &wire(&[0x82, 1, 2, 3, 4, 0, 0, 0, 0])); // someone else's
    assert_eq!(c.send, SendState::Sent);
    c.received(now, &wire(&[0x82, 0x78, 0x56, 0x34, 0x12, 9, 0, 0, 0]));
    assert_eq!(c.send, SendState::Confirmed);

    b.refuse = Some(3);
    assert!(c.send(Target::Channel(0), "full", 8));
    settle(&mut c, &mut b, &mut now, 9);
    assert_eq!((c.send, c.messages().len()), (SendState::Refused(3), 2));
}

#[test]
fn never_sent_twice() {
    let (mut c, mut b, mut now) = ready();
    b.mute = true;
    assert!(c.send(Target::Channel(0), "once", 8));
    settle(&mut c, &mut b, &mut now, 9);
    assert!(c.poll(now + ANSWER_MS).is_none());
    assert_eq!((c.link, c.send), (Link::NoAnswer, SendState::Unsure));
    b.mute = false;
    b.asked.clear();
    c.connected(now, 9);
    settle(&mut c, &mut b, &mut now, 9);
    assert!(c.link == Link::Ready && b.asked.iter().all(|a| a[0] != 3));
}

#[test]
fn nodes_heard() {
    let (mut c, _, now) = ready();
    let mut f = vec![0x80];
    f.extend([1; 32]);
    c.received(now, &wire(&f));
    assert_eq!(c.nodes()[0].name.as_str(), "Anna");
    for i in 0..NODES as u8 + 20 {
        let mut f = node(i + 10, "new", 0, 0);
        f[0] = 0x8A;
        c.received(now, &wire(&f));
    }
    assert_eq!(c.nodes().len(), NODES);
    assert_eq!(c.nodes()[0].key, [NODES as u8 + 29; 6]);
    assert!(c.node(&[1; 6]).is_none());
}

#[test]
fn wrong_port_and_rubbish() {
    let mut c = Client::new();
    c.connected(0, 0);
    c.received(0, b"HTTP/1.1 400 Bad Request\r\n");
    assert_eq!(c.link, Link::NotMeshCore);
    assert!(c.poll(1).is_none());

    // well-framed rubbish of every kind and length: no panic, nothing sent
    let (mut c, _, now) = ready();
    let mut x = 1u32;
    for code in 0..=255u8 {
        for len in 1..=FRAME_MAX {
            let mut f = vec![code];
            f.extend((1..len).map(|_| {
                x = x.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
                (x >> 24) as u8
            }));
            c.received(now, &wire(&f));
        }
    }
    assert_eq!(c.link, Link::Ready);
}

#[test]
fn kept_messages() {
    let (mut c, _, _) = ready();
    let first = meshcore::Message {
        mine: false,
        with: Target::Channel(1),
        snr4: Some(-9),
        time: 7,
        text: meshcore::Text::from_wire(b"old one"),
    };
    c.restore(first);
    assert_eq!(c.messages(), [first]);
    c.clear();
    assert!(c.messages().is_empty());
    for i in 0..MESSAGES as u32 + 5 {
        c.restore(meshcore::Message { time: i, ..first });
    }
    assert_eq!(c.messages().len(), MESSAGES);
    assert_eq!(c.messages()[0].time, 5);
}
