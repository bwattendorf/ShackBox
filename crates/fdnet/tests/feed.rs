//! The Field Day feed (`fdnet::feed`) as JSON: checked by a small
//! independent strict parser written for this test, against numbers worked
//! out here straight from the contacts, at every buffer size and page.

use contest::fieldday::{Class, Source};
use fdnet::feed::{
    feed_json, rate_age, rate_in, sums, sums_at, Claim, Header, Heard, Setup, BANDS, HEAD_MAX,
    RATE_SKEW,
};
use fdnet::{Contact, Entry, Log, Mode, Text, What, MAX_NODES};
use std::collections::{BTreeMap, BTreeSet};

#[derive(Debug, Clone, PartialEq)]
enum J {
    Null,
    Bool(bool),
    Num(String),
    Str(String),
    Arr(Vec<J>),
    Obj(Vec<(String, J)>),
}

impl J {
    fn get(&self, k: &str) -> Option<&J> {
        match self {
            J::Obj(m) => m.iter().find(|(n, _)| n == k).map(|(_, v)| v),
            _ => None,
        }
    }
    fn s(&self, k: &str) -> &str {
        match self.get(k) {
            Some(J::Str(s)) => s,
            o => panic!("{k}: {o:?}"),
        }
    }
    fn n(&self, k: &str) -> &str {
        match self.get(k) {
            Some(J::Num(s)) => s,
            o => panic!("{k}: {o:?}"),
        }
    }
    fn arr(&self, k: &str) -> &[J] {
        match self.get(k) {
            Some(J::Arr(a)) => a,
            o => panic!("{k}: {o:?}"),
        }
    }
}

/// Strict JSON (RFC 8259) for what the feed can hold; `None` on any error.
fn parse(s: &str) -> Option<J> {
    struct P<'a>(&'a [u8], usize);
    impl P<'_> {
        fn ws(&mut self) {
            while matches!(self.0.get(self.1), Some(b' ' | b'\n' | b'\r' | b'\t')) {
                self.1 += 1;
            }
        }
        fn lit(&mut self, l: &str) -> Option<()> {
            self.0[self.1..]
                .starts_with(l.as_bytes())
                .then(|| self.1 += l.len())
        }
        fn string(&mut self) -> Option<String> {
            (*self.0.get(self.1)? == b'"').then_some(())?;
            self.1 += 1;
            let mut o = String::new();
            loop {
                let c = *self.0.get(self.1)?;
                self.1 += 1;
                match c {
                    b'"' => return Some(o),
                    b'\\' => {
                        let e = *self.0.get(self.1)?;
                        self.1 += 1;
                        match e {
                            b'"' | b'\\' | b'/' => o.push(e as char),
                            _ => return None,
                        }
                    }
                    0..=0x1f | 0x80.. => return None,
                    c => o.push(c as char),
                }
            }
        }
        fn number(&mut self) -> Option<String> {
            let st = self.1;
            let d = |p: &mut Self| {
                let s = p.1;
                while p.0.get(p.1).is_some_and(u8::is_ascii_digit) {
                    p.1 += 1;
                }
                p.1 - s
            };
            if self.0.get(self.1) == Some(&b'-') {
                self.1 += 1;
            }
            if self.0.get(self.1) == Some(&b'0') {
                self.1 += 1;
            } else if d(self) == 0 {
                return None;
            }
            if self.0.get(self.1) == Some(&b'.') {
                self.1 += 1;
                if d(self) == 0 {
                    return None;
                }
            }
            String::from_utf8(self.0[st..self.1].to_vec()).ok()
        }
        fn value(&mut self) -> Option<J> {
            self.ws();
            let v = match *self.0.get(self.1)? {
                b'{' => {
                    self.1 += 1;
                    let mut m = Vec::new();
                    self.ws();
                    if self.0.get(self.1) == Some(&b'}') {
                        self.1 += 1;
                        return Some(J::Obj(m));
                    }
                    loop {
                        self.ws();
                        let k = self.string()?;
                        self.ws();
                        (*self.0.get(self.1)? == b':').then_some(())?;
                        self.1 += 1;
                        let v = self.value()?;
                        if m.iter().any(|(n, _)| *n == k) {
                            return None; // duplicate key
                        }
                        m.push((k, v));
                        self.ws();
                        match *self.0.get(self.1)? {
                            b',' => self.1 += 1,
                            b'}' => {
                                self.1 += 1;
                                break J::Obj(m);
                            }
                            _ => return None,
                        }
                    }
                }
                b'[' => {
                    self.1 += 1;
                    let mut a = Vec::new();
                    self.ws();
                    if self.0.get(self.1) == Some(&b']') {
                        self.1 += 1;
                        return Some(J::Arr(a));
                    }
                    loop {
                        a.push(self.value()?);
                        self.ws();
                        match *self.0.get(self.1)? {
                            b',' => self.1 += 1,
                            b']' => {
                                self.1 += 1;
                                break J::Arr(a);
                            }
                            _ => return None,
                        }
                    }
                }
                b'"' => J::Str(self.string()?),
                b't' => self.lit("true").map(|_| J::Bool(true))?,
                b'f' => self.lit("false").map(|_| J::Bool(false))?,
                b'n' => self.lit("null").map(|_| J::Null)?,
                _ => J::Num(self.number()?),
            };
            Some(v)
        }
    }
    let mut p = P(s.as_bytes(), 0);
    let v = p.value()?;
    p.ws();
    (p.1 == s.len()).then_some(v)
}

impl J {
    fn u(&self, k: &str) -> u64 {
        self.n(k).parse().unwrap_or_else(|_| panic!("{k}"))
    }
    fn obj(&self, k: &str) -> &J {
        self.get(k).unwrap_or_else(|| panic!("{k}"))
    }
}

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

fn c(time: u32, khz: u32, mode: Mode, call: &str) -> Contact {
    Contact {
        time,
        khz,
        mode,
        call: Text::new(call.as_bytes()).unwrap(),
        class: Text::new(b"2A").unwrap(),
        section: Text::new(b"CT").unwrap(),
    }
}

fn setup() -> Setup<'static> {
    Setup {
        call: b"n0call",
        transmitters: 3,
        class: Class::A,
        section: b"CT",
        max_mw: 100_000,
        source: Source::Commercial,
    }
}

/// The documented example: node 1 (this one) and node 2, a dupe, a void.
fn example() -> Box<Log<64>> {
    let mut log = Box::new(Log::<64>::new(1));
    log.log(c(1_797_596_000, 14_030, Mode::Cw, "K1ABC"))
        .unwrap();
    log.log(c(1_797_597_000, 7_200, Mode::Phone, "K1ABC"))
        .unwrap();
    log.log(c(1_797_598_000, 14_031, Mode::Cw, "K1ABC"))
        .unwrap(); // dupe
    log.log(c(1_797_598_500, 14_250, Mode::Phone, "N0CALL"))
        .unwrap();
    log.void(1, 4).unwrap();
    let theirs = [
        (1, What::Contact(c(1_797_598_800, 7_040, Mode::Cw, "K3ABC"))),
        (
            2,
            What::Contact(c(1_797_599_100, 14_074, Mode::Digital, "K2XYZ")),
        ),
        (3, What::Contact(c(1_797_599_400, 7_045, Mode::Cw, "K2XYZ"))),
    ];
    for (seq, what) in theirs {
        assert!(log.take(Entry { node: 2, seq, what }).unwrap());
    }
    log
}

const CLAIMS: [Claim; 4] = [
    Claim { kind: 1, count: 0 },
    Claim { kind: 5, count: 3 },
    Claim { kind: 5, count: 12 }, // replaces 3: capped at 10 messages
    Claim { kind: 18, count: 0 }, // site responsibilities: not for class A
];
const HEARD: [Heard; 3] = [
    Heard {
        node: 2,
        utc: 1_797_599_990,
    },
    Heard { node: 0, utc: 5 },
    Heard {
        node: 4,
        utc: 1_797_599_000,
    },
];

fn header() -> Header<'static> {
    Header {
        utc: 1_797_600_000,
        setup: setup(),
        bonus: &CLAIMS,
        heard: &HEARD,
    }
}

fn feed<const N: usize>(log: &Log<N>, h: &Header, from: usize, cap: usize) -> String {
    let mut b = vec![0xAAu8; cap];
    let n = feed_json(log, h, from, &mut b);
    String::from_utf8(b[..n].to_vec()).unwrap()
}

const FIXTURE: &str = concat!(
    env!("CARGO_MANIFEST_DIR"),
    "/../../web/test/fieldday_feed.json"
);

#[test]
fn the_documented_example_comes_out_exactly() {
    let log = example();
    let got = feed(&log, &header(), 0, 16384);
    // The page's tests read the same bytes (web/test/fieldday.test.js).
    if std::env::var_os("FD_FEED_WRITE").is_some() {
        std::fs::write(FIXTURE, format!("{got}\n")).unwrap();
    }
    let want = std::fs::read_to_string(FIXTURE).unwrap();
    assert_eq!(got, want.trim_end());
    let j = parse(&got).expect("strict JSON");
    assert_eq!(j.u("v"), 1);
    assert_eq!(j.u("me"), 1);
    let club = j.obj("club");
    assert_eq!(
        (club.s("call"), club.s("class"), club.s("section")),
        ("N0CALL", "3A", "CT")
    );
    let s = j.obj("score");
    // Live: K1ABC 20 CW, K1ABC 40 PH, K1ABC 20 CW (dupe), K3ABC 40 CW, K2XYZ 20 DG,
    // K2XYZ 40 CW; N0CALL struck out.
    assert_eq!((s.u("contacts"), s.u("dupes"), s.u("voided")), (5, 1, 1));
    assert_eq!(s.u("points"), 2 + 1 + 2 + 2 + 2);
    assert_eq!((s.u("cw"), s.u("ph"), s.u("dg")), (3, 1, 1));
    assert_eq!(s.u("mult"), 2);
    // Media 100 + 10 messages 100; site responsibilities 0 for class A.
    assert_eq!(s.u("bonus"), 200);
    assert_eq!(s.u("total"), 9 * 2 + 200);
    assert_eq!(s.u("entries"), 8);
    assert_eq!(s.u("last_qso"), 1_797_599_400);
    let st = j.arr("stations");
    assert_eq!(
        st.len(),
        3,
        "node 1, node 2, and node 4 heard only; node 0 left out"
    );
    assert_eq!(st[0].get("me"), Some(&J::Bool(true)));
    assert_eq!(st[1].get("me"), None);
    assert_eq!(
        (
            st[0].u("contacts"),
            st[0].u("dupes"),
            st[0].u("voided"),
            st[0].u("points")
        ),
        (2, 1, 1, 3)
    );
    assert_eq!(
        (st[1].u("entries"), st[1].u("contacts"), st[1].u("points")),
        (3, 3, 6)
    );
    assert_eq!(st[1].u("heard"), 1_797_599_990);
    assert_eq!(st[0].get("heard"), None);
    assert_eq!(
        (st[2].u("node"), st[2].u("entries"), st[2].u("heard")),
        (4, 0, 1_797_599_000)
    );
    assert_eq!(st[2].get("last_qso"), None);
    let g = j.arr("grid");
    let bands: Vec<&str> = g.iter().map(|b| b.s("band")).collect();
    assert_eq!(bands, ["40m", "20m"]);
    assert_eq!(
        (g[0].u("cw"), g[0].u("ph"), g[0].u("dg"), g[0].u("dupes")),
        (2, 1, 0, 0)
    );
    assert_eq!(
        (g[1].u("cw"), g[1].u("ph"), g[1].u("dg"), g[1].u("dupes")),
        (1, 0, 1, 1)
    );
    let bonus = j.arr("bonus");
    let kinds: Vec<(u64, u64, u64)> = bonus
        .iter()
        .map(|b| (b.u("kind"), b.u("count"), b.u("points")))
        .collect();
    assert_eq!(kinds, [(1, 0, 100), (5, 12, 100), (18, 0, 0)]);
    let w = j.obj("worked");
    assert_eq!(w.u("from"), 0);
    assert_eq!(w.get("next"), None);
    let calls: Vec<Vec<String>> = w
        .arr("calls")
        .iter()
        .map(|c| match c {
            J::Arr(a) => a
                .iter()
                .map(|x| {
                    if let J::Str(s) = x {
                        s.clone()
                    } else {
                        panic!()
                    }
                })
                .collect(),
            o => panic!("{o:?}"),
        })
        .collect();
    assert_eq!(
        calls,
        [
            vec!["K1ABC", "40m PH", "20m CW"],
            vec!["K3ABC", "40m CW"],
            vec!["K2XYZ", "40m CW", "20m DG"]
        ]
    );
}

/// A random shared log: several nodes, a small pool of calls (dupes),
/// voids of any node's entries.
fn random_log(seed: u64, n: usize) -> Box<Log<512>> {
    let mut rng = Rng(seed);
    let mut log = Box::new(Log::<512>::new(1));
    let khz = [
        1_810, 3_550, 7_040, 14_050, 21_050, 28_050, 50_100, 144_200, 222_100, 432_100,
    ];
    let mut seqs = [0u32; 6];
    for t in 0..n {
        let node = 1 + rng.below(5) as u8;
        let what = if t > 5 && rng.below(10) == 0 {
            let vn = 1 + rng.below(5) as u8;
            What::Void {
                node: vn,
                seq: 1 + rng.below(u64::from(seqs[vn as usize].max(1))) as u32,
            }
        } else {
            let k = rng.below(30);
            What::Contact(c(
                1_000 + rng.below(5_000) as u32,
                khz[rng.below(10) as usize],
                Mode::from_code(rng.below(3) as u8).unwrap(),
                &format!("K{}AB{}", k % 10, "C".repeat((k / 10) as usize)),
            ))
        };
        if node == 1 {
            match what {
                What::Contact(c) => log.log(c).unwrap(),
                What::Void { node, seq } => log.void(node, seq).unwrap(),
            };
        } else {
            seqs[node as usize] += 1;
            assert!(log
                .take(Entry {
                    node,
                    seq: seqs[node as usize],
                    what
                })
                .unwrap());
        }
        if node == 1 {
            seqs[1] += 1;
        }
    }
    log
}

#[test]
fn sums_agree_with_the_tally_and_add_up_by_node_and_band() {
    for seed in 1..40u64 {
        let log = random_log(seed * 7919, 20 + (seed as usize * 11) % 480);
        let s = sums(&log);
        assert_eq!(s.tally, log.tally(), "seed {seed}");
        let by = |f: fn(&fdnet::feed::NodeSum) -> u32| s.nodes.iter().map(f).sum::<u32>();
        assert_eq!(by(|n| n.contacts), s.tally.contacts);
        assert_eq!(by(|n| n.dupes), s.tally.dupes);
        assert_eq!(by(|n| n.voided), s.tally.voided);
        assert_eq!(by(|n| n.points), s.tally.points);
        for m in 0..3 {
            assert_eq!(s.grid.iter().map(|g| g[m]).sum::<u32>(), s.tally.by_mode[m]);
        }
        assert_eq!(s.band_dupes.iter().sum::<u32>(), s.tally.dupes);
        assert_eq!(
            s.band_used.iter().sum::<u32>(),
            s.tally.contacts + s.tally.dupes + s.tally.voided
        );
        // The feed's numbers are these.
        let j = parse(&feed(&log, &header(), 0, 1 << 16)).unwrap();
        let sc = j.obj("score");
        assert_eq!(sc.u("contacts") as u32, s.tally.contacts);
        assert_eq!(sc.u("points") as u32, s.tally.points);
        for (i, st) in j.arr("stations").iter().take(log.nodes().len()).enumerate() {
            assert_eq!(st.u("node") as u8, log.nodes()[i].0);
            assert_eq!(st.u("contacts") as u32, s.nodes[i].contacts);
            assert_eq!(st.u("entries") as u32, log.nodes()[i].1);
        }
    }
}

/// The dupe sheet worked out here: call -> "band MODE" slots of live
/// contacts, calls in order of their first live contact.
fn sheet<const N: usize>(log: &Log<N>) -> Vec<(String, BTreeSet<(usize, u8)>)> {
    let mut order: Vec<String> = Vec::new();
    let mut m: BTreeMap<String, BTreeSet<(usize, u8)>> = BTreeMap::new();
    for e in log.entries() {
        let What::Contact(ct) = e.what else { continue };
        if log.counts(e).is_none() {
            continue; // struck out
        }
        let call = String::from_utf8(ct.call.as_bytes().to_vec()).unwrap();
        let band = BANDS
            .iter()
            .position(|b| b.eq_ignore_ascii_case(ct.band()))
            .unwrap();
        if !m.contains_key(&call) {
            order.push(call.clone());
        }
        m.entry(call).or_default().insert((band, ct.mode.code()));
    }
    order
        .into_iter()
        .map(|c| {
            let s = m[&c].clone();
            (c, s)
        })
        .collect()
}

fn slot_text((b, m): (usize, u8)) -> String {
    format!("{} {}", BANDS[b], ["CW", "PH", "DG"][m as usize])
}

/// Every page from `from` = 0 on, following `next`, at buffer size `cap`.
fn all_pages<const N: usize>(log: &Log<N>, cap: usize) -> Option<Vec<Vec<String>>> {
    let mut from = 0usize;
    let mut out = Vec::new();
    for _ in 0..10_000 {
        let s = feed(log, &header(), from, cap);
        if s.is_empty() {
            return None;
        }
        let j = parse(&s).expect("whole JSON");
        let w = j.obj("worked");
        assert_eq!(w.u("from") as usize, from);
        for c in w.arr("calls") {
            let J::Arr(a) = c else { panic!() };
            out.push(
                a.iter()
                    .map(|x| {
                        if let J::Str(s) = x {
                            s.clone()
                        } else {
                            panic!()
                        }
                    })
                    .collect(),
            );
        }
        match w.get("next") {
            None => return Some(out),
            Some(_) => {
                let next = w.u("next") as usize;
                if next == from {
                    return None; // not even one call fits
                }
                assert!(next > from);
                from = next;
            }
        }
    }
    panic!("pages never end");
}

#[test]
fn the_dupe_sheet_comes_out_whole_over_pages_at_any_buffer_size() {
    for seed in [3u64, 17, 99] {
        let log = random_log(seed, 400);
        let want: Vec<Vec<String>> = sheet(&log)
            .into_iter()
            .map(|(c, s)| {
                std::iter::once(c)
                    .chain(s.into_iter().map(slot_text))
                    .collect()
            })
            .collect();
        assert!(want.len() > 20);
        let one = all_pages(&log, 1 << 16).unwrap();
        assert_eq!(one, want, "seed {seed}");
        let head = feed(&log, &header(), log.len(), 1 << 16).len();
        let mut paged = 0;
        for cap in (head..head + 3000).step_by(37) {
            if let Some(p) = all_pages(&log, cap) {
                assert_eq!(p, want, "seed {seed} cap {cap}");
                paged += 1;
            }
        }
        assert!(paged > 50);
    }
}

#[test]
fn every_buffer_size_gives_whole_json_or_nothing() {
    let log = example();
    let full = feed(&log, &header(), 0, 1 << 16);
    let mut last_calls = 0;
    for cap in 0..full.len() + 40 {
        let s = feed(&log, &header(), 0, cap);
        assert!(s.len() <= cap);
        if s.is_empty() {
            continue;
        }
        let j = parse(&s).unwrap_or_else(|| panic!("cap {cap}: {s}"));
        let n = j.obj("worked").arr("calls").len();
        assert!(n >= last_calls, "never fewer calls in a bigger buffer");
        last_calls = n;
        if n < 3 {
            assert!(j.obj("worked").get("next").is_some(), "cap {cap}");
        } else {
            assert_eq!(s, full);
        }
    }
    assert_eq!(last_calls, 3);
}

#[test]
fn the_head_at_its_widest_fits_head_max() {
    // Every node, every band and mode, every bonus kind, numbers at their widest.
    let mut log = Box::new(Log::<1024>::new(255));
    let khz = [
        136, 475, 1_850, 3_600, 5_300, 7_100, 10_120, 14_100, 18_100, 21_100, 24_900, 28_500,
        50_500, 146_000, 223_000, 432_000, 915_000, 1_296_000,
    ];
    let mut seq = [0u32; 256];
    let nodes: Vec<u8> = (0..MAX_NODES as u8).map(|i| 255 - i).collect();
    let mut k = 0;
    for &f in &khz {
        for m in 0..3 {
            for &node in &nodes {
                k += 1;
                let ct = c(u32::MAX - k, f, Mode::from_code(m).unwrap(), "N0CALL/MM");
                if node == 255 {
                    log.log(ct).unwrap();
                } else {
                    seq[node as usize] += 1;
                    log.take(Entry {
                        node,
                        seq: seq[node as usize],
                        what: What::Contact(ct),
                    })
                    .unwrap();
                }
            }
        }
    }
    log.refused = u32::MAX;
    let claims: Vec<Claim> = (0..19)
        .map(|kind| Claim {
            kind,
            count: u16::MAX,
        })
        .collect();
    let heard: Vec<Heard> = (0..=255u8)
        .map(|node| Heard {
            node,
            utc: u32::MAX,
        })
        .collect();
    let h = Header {
        utc: u32::MAX,
        setup: Setup {
            call: b"N0CALL/MM123",
            transmitters: 99,
            class: Class::F,
            section: b"WWWW",
            max_mw: u32::MAX,
            source: Source::Natural,
        },
        bonus: &claims,
        heard: &heard,
    };
    // A page from the end of the log has no calls: just the head.
    let s = feed(&log, &h, log.len(), 1 << 16);
    let head_len = s.len();
    assert!(!s.is_empty());
    assert!(s.len() + 64 <= HEAD_MAX, "head {} bytes", s.len());
    let j = parse(&s).unwrap();
    assert_eq!(j.arr("stations").len(), MAX_NODES);
    assert_eq!(j.arr("grid").len(), BANDS.len());
    assert_eq!(j.arr("bonus").len(), 19);
    // And with every call (one call in every slot): one item at its widest.
    let s = feed(&log, &h, 0, 1 << 16);
    assert!(
        s.len() <= head_len + fdnet::feed::CALL_MAX,
        "item {} bytes",
        s.len() - head_len
    );
    let j = parse(&s).unwrap();
    let calls = j.obj("worked").arr("calls");
    assert_eq!(calls.len(), 1);
    let J::Arr(a) = &calls[0] else { panic!() };
    assert_eq!(a.len(), 1 + 3 * BANDS.len());
    // Always room for the head and one call in HEAD_MAX + CALL_MAX.
    let s = feed(&log, &h, 0, HEAD_MAX + fdnet::feed::CALL_MAX);
    assert_eq!(parse(&s).unwrap().obj("worked").arr("calls").len(), 1);
}

#[test]
fn bad_setup_text_is_left_out_and_text_is_upper_cased() {
    let log = example();
    for (call, section, transmitters, has_call, has_section, has_class) in [
        (&b""[..], &b""[..], 0u8, false, false, false),
        (b"N0\"CALL", b"C T", 100, false, false, false),
        (b"n0call/p", b"ema", 12, true, true, true),
        (b"ABCDEFGHIJKLM", b"DX", 1, false, true, true),
    ] {
        let mut h = header();
        h.setup.call = call;
        h.setup.section = section;
        h.setup.transmitters = transmitters;
        let s = feed(&log, &h, 0, 1 << 16);
        let j = parse(&s).unwrap();
        let club = j.obj("club");
        assert_eq!(club.get("call").is_some(), has_call, "{s}");
        assert_eq!(club.get("section").is_some(), has_section);
        assert_eq!(club.get("class").is_some(), has_class);
        if has_call {
            assert_eq!(club.s("call"), "N0CALL/P");
        }
        if has_section && section == b"ema" {
            assert_eq!(club.s("section"), "EMA");
            assert_eq!(club.s("class"), "12A");
        }
    }
}

#[test]
fn power_multiplier_and_bonus_follow_the_setup() {
    let log = example();
    let mut h = header();
    h.bonus = &[Claim { kind: 99, count: 1 }, Claim { kind: 0, count: 30 }];
    h.setup.max_mw = 5_000;
    h.setup.source = Source::Natural;
    let j = parse(&feed(&log, &h, 0, 1 << 16)).unwrap();
    let s = j.obj("score");
    assert_eq!(s.u("mult"), 5);
    // Emergency power: 100 a transmitter, at most 20; unknown kind 99 left out.
    assert_eq!(s.u("bonus"), 2000);
    assert_eq!(s.u("total"), s.u("points") * 5 + 2000);
    assert_eq!(j.arr("bonus").len(), 1);
    assert_eq!(j.obj("club").get("natural"), Some(&J::Bool(true)));
    h.setup.max_mw = 150_000;
    h.setup.source = Source::Commercial;
    let j = parse(&feed(&log, &h, 0, 1 << 16)).unwrap();
    assert_eq!(j.obj("score").u("mult"), 1);
    assert_eq!(j.obj("club").get("natural"), Some(&J::Bool(false)));
}

#[test]
fn an_empty_log_gives_an_empty_board() {
    let log = Box::new(Log::<16>::new(7));
    let h = Header {
        utc: 0,
        setup: setup(),
        bonus: &[],
        heard: &[],
    };
    let s = feed(&log, &h, 0, 4096);
    let j = parse(&s).unwrap();
    assert_eq!(j.obj("score").u("contacts"), 0);
    assert_eq!(j.obj("score").get("last_qso"), None);
    assert!(j.arr("stations").is_empty());
    assert!(j.arr("grid").is_empty());
    assert!(j.obj("worked").arr("calls").is_empty());
    // From past the end: the same, from the end.
    let j = parse(&feed(&log, &h, 99, 4096)).unwrap();
    assert_eq!(j.obj("worked").u("from"), 0);
}

#[test]
fn the_rate_meter_counts_each_contact_in_the_windows_it_falls_in() {
    let now = 1_797_600_000u32;
    let min = 60u32;
    let mut log = Box::new(Log::<64>::new(1));
    log.log(c(now - 9 * min, 14_030, Mode::Cw, "K1ABC"))
        .unwrap(); // 10 and 60
    log.log(c(now - 11 * min, 14_031, Mode::Phone, "K2ABC"))
        .unwrap(); // 60 only
    log.log(c(now - 61 * min, 7_030, Mode::Cw, "K3ABC"))
        .unwrap(); // neither
    log.log(c(now - 5 * min, 14_032, Mode::Cw, "K1ABC"))
        .unwrap(); // a dupe: not counted
    log.log(c(now - 2 * min, 21_030, Mode::Cw, "K4ABC"))
        .unwrap(); // struck out below
    log.void(1, 5).unwrap();
    let theirs = [
        c(now - 30, 7_200, Mode::Phone, "K5ABC"),
        c(now + RATE_SKEW, 7_201, Mode::Phone, "K6ABC"),
        c(now + RATE_SKEW + 1, 7_202, Mode::Phone, "K7ABC"),
    ];
    for (k, ct) in theirs.into_iter().enumerate() {
        assert!(log
            .take(Entry {
                node: 2,
                seq: k as u32 + 1,
                what: What::Contact(ct)
            })
            .unwrap());
    }
    let s = sums_at(&log, now);
    // Node 1: K1ABC in both, K2ABC in 60. Node 2: K5ABC 30 s ago and K6ABC
    // a minute ahead (clock skew) in both; K7ABC too far ahead in neither.
    assert_eq!(s.nodes[0].rate, [1, 2]);
    assert_eq!(s.nodes[1].rate, [2, 2]);
    assert_eq!(s.rate, [3, 4]);
    assert_eq!(s.rate[0], s.nodes.iter().map(|n| n.rate[0]).sum::<u32>());
    assert_eq!(s.rate[1], s.nodes.iter().map(|n| n.rate[1]).sum::<u32>());
    // `sums` (no clock) gives no rate, and the rest is the same.
    let plain = sums(&log);
    assert_eq!(plain.rate, [0, 0]);
    assert_eq!(plain.tally, s.tally);
    // Exactly 10 and 60 minutes ago: outside (the windows are the last 600
    // and 3600 seconds, now included).
    assert_eq!(rate_in(now, now - 600), [false, true]);
    assert_eq!(rate_in(now, now - 599), [true, true]);
    assert_eq!(rate_in(now, now - 3600), [false, false]);
    assert_eq!(rate_in(now, now), [true, true]);
    // The feed carries them, per station and overall.
    let j = parse(&feed(
        &log,
        &Header {
            utc: now,
            setup: setup(),
            bonus: &[],
            heard: &[],
        },
        0,
        8192,
    ))
    .unwrap();
    let sc = j.obj("score");
    assert_eq!((sc.u("rate10"), sc.u("rate60")), (3, 4));
    let st = j.arr("stations");
    assert_eq!(
        (
            st[0].u("rate10"),
            st[0].u("rate60"),
            st[1].u("rate10"),
            st[1].u("rate60")
        ),
        (1, 2, 2, 2)
    );
}

#[test]
fn the_rate_meter_never_wraps_or_counts_a_contact_twice() {
    // Clock near zero, contacts near u32::MAX (a wrapped or bad clock): far
    // in the future, counted nowhere, no panic.
    for now in [0u32, 1, 59, 60, 61, 600, 3600] {
        for t in [
            u32::MAX,
            u32::MAX - 1,
            u32::MAX - 600,
            now.wrapping_sub(1),
            now.wrapping_add(RATE_SKEW),
            now.wrapping_add(RATE_SKEW + 1),
        ] {
            let got = rate_in(now, t);
            match rate_age(now, t) {
                Some(a) => {
                    assert!(t <= now || t - now <= RATE_SKEW, "{now} {t}");
                    assert_eq!(got, [a < 600, a < 3600]);
                }
                None => assert_eq!(got, [false, false], "{now} {t}"),
            }
        }
    }
    assert_eq!(rate_age(0, u32::MAX), None);
    assert_eq!(rate_age(u32::MAX, 0), Some(u32::MAX));
    // Random logs at random clocks: every window holds at most the counting
    // contacts, 10 min within 60 min, nodes add up, and the counts equal a
    // count done straight from each contact once.
    for seed in 1..=20u64 {
        let log = random_log(seed * 7919, 300);
        let mut rng = Rng(seed);
        for _ in 0..20 {
            let now = match rng.below(4) {
                0 => rng.next() as u32,
                1 => 0,
                2 => u32::MAX,
                _ => 1_000 + rng.below(7_000) as u32,
            };
            let s = sums_at(&*log, now);
            assert!(s.rate[0] <= s.rate[1] && s.rate[1] <= s.tally.contacts);
            for k in 0..2 {
                assert_eq!(s.rate[k], s.nodes.iter().map(|n| n.rate[k]).sum::<u32>());
            }
            let mut want = [0u32; 2];
            for e in log.entries() {
                if log.counts(e) == Some(true) {
                    let What::Contact(ct) = e.what else {
                        unreachable!()
                    };
                    let w = rate_in(now, ct.time);
                    want[0] += u32::from(w[0]);
                    want[1] += u32::from(w[1]);
                }
            }
            assert_eq!(s.rate, want, "seed {seed} now {now}");
        }
    }
}

#[test]
fn the_widest_head_with_the_rate_meter_still_fits_head_max() {
    // As the widest-head test, with the clock at the contacts' times so
    // every contact is in both windows, and room counted for every rate
    // number at ten digits.
    let mut log = Box::new(Log::<1024>::new(255));
    let khz = [
        136, 475, 1_850, 3_600, 5_300, 7_100, 10_120, 14_100, 18_100, 21_100, 24_900, 28_500,
        50_500, 146_000, 223_000, 432_000, 915_000, 1_296_000,
    ];
    let mut seq = [0u32; 256];
    let nodes: Vec<u8> = (0..MAX_NODES as u8).map(|i| 255 - i).collect();
    let mut k = 0;
    for &f in &khz {
        for m in 0..3 {
            for &node in &nodes {
                k += 1;
                let ct = c(u32::MAX - k, f, Mode::from_code(m).unwrap(), "N0CALL/MM");
                if node == 255 {
                    log.log(ct).unwrap();
                } else {
                    seq[node as usize] += 1;
                    log.take(Entry {
                        node,
                        seq: seq[node as usize],
                        what: What::Contact(ct),
                    })
                    .unwrap();
                }
            }
        }
    }
    log.refused = u32::MAX;
    let claims: Vec<Claim> = (0..19)
        .map(|kind| Claim {
            kind,
            count: u16::MAX,
        })
        .collect();
    let heard: Vec<Heard> = (0..=255u8)
        .map(|node| Heard {
            node,
            utc: u32::MAX,
        })
        .collect();
    let h = Header {
        utc: u32::MAX,
        setup: Setup {
            call: b"N0CALL/MM123",
            transmitters: 99,
            class: Class::F,
            section: b"WWWW",
            max_mw: u32::MAX,
            source: Source::Natural,
        },
        bonus: &claims,
        heard: &heard,
    };
    let s = feed(&log, &h, log.len(), 1 << 16);
    let j = parse(&s).unwrap();
    let st = j.arr("stations");
    assert_eq!(st.len(), MAX_NODES);
    let sc = j.obj("score");
    assert!(sc.u("rate10") > 0 && sc.u("rate60") > 0);
    let widen = |v: u64| 10 - v.to_string().len();
    let mut slack = widen(sc.u("rate10")) + widen(sc.u("rate60"));
    for x in st {
        slack += widen(x.u("rate10")) + widen(x.u("rate60"));
    }
    assert!(
        s.len() + slack + 64 <= HEAD_MAX,
        "head {} + {slack}",
        s.len()
    );
}
