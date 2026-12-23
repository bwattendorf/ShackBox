//! The reporter's rules, tested by relations, with an independent IPFIX
//! reader written here from the page's description (it knows nothing of
//! the encoder's layouts: it learns them from the descriptors sent).
//! Made-up call signs only.

use pskreport::encode::MAX_DATAGRAM;
use pskreport::report::{Core, Heard, Mode, Parts, Refused, Reporter, Seen, Spot, QUEUE};

/// The page's rules: a call at most once per five minutes, ideally once an
/// hour unchanged; at most one datagram every five minutes.
const MIN_INTERVAL_S: u32 = 300;
const SAME_BAND_S: u32 = 3600;
use std::collections::HashMap;

const T0: u32 = 1_766_000_000; // a Unix time in December 2025

#[derive(Debug, Clone)]
struct Rec {
    template: u16,
    fields: HashMap<u16, Vec<u8>>,
}

#[derive(Debug, Default)]
struct Reader {
    templates: HashMap<u16, Vec<(u16, u16)>>,
}

#[derive(Debug)]
struct Packet {
    time: u32,
    seq: u32,
    ident: u32,
    had_templates: bool,
    records: Vec<Rec>,
}

fn be16(b: &[u8], i: usize) -> u16 {
    u16::from_be_bytes([b[i], b[i + 1]])
}
fn be32(b: &[u8], i: usize) -> u32 {
    u32::from_be_bytes([b[i], b[i + 1], b[i + 2], b[i + 3]])
}

impl Reader {
    fn read(&mut self, p: &[u8]) -> Packet {
        assert!(p.len() <= MAX_DATAGRAM);
        assert_eq!(be16(p, 0), 10);
        assert_eq!(be16(p, 2) as usize, p.len());
        let mut out = Packet {
            time: be32(p, 4),
            seq: be32(p, 8),
            ident: be32(p, 12),
            had_templates: false,
            records: vec![],
        };
        let mut i = 16;
        while i < p.len() {
            let id = be16(p, i);
            let len = be16(p, i + 2) as usize;
            assert!(
                len >= 4 && len.is_multiple_of(4) && i + len <= p.len(),
                "set length"
            );
            let body = &p[i + 4..i + len];
            match id {
                2 | 3 => {
                    out.had_templates = true;
                    let tid = be16(body, 0);
                    let count = be16(body, 2) as usize;
                    let mut j = if id == 3 {
                        assert_eq!(be16(body, 4), 1);
                        6
                    } else {
                        4
                    };
                    let mut f = vec![];
                    for _ in 0..count {
                        let raw = be16(body, j);
                        let flen = be16(body, j + 2);
                        if raw & 0x8000 != 0 {
                            assert_eq!(be32(body, j + 4), 30351);
                            j += 8;
                        } else {
                            j += 4;
                        }
                        f.push((raw & 0x7FFF, flen));
                    }
                    assert!(body[j..].iter().all(|b| *b == 0));
                    self.templates.insert(tid, f);
                }
                tid => {
                    let t = self
                        .templates
                        .get(&tid)
                        .expect("data set before its descriptor")
                        .clone();
                    let mut j = 0;
                    while j < body.len()
                        && !(body.len() - j < 4 && body[j..].iter().all(|b| *b == 0))
                    {
                        let mut fields = HashMap::new();
                        for (fid, flen) in &t {
                            let v = if *flen == 0xFFFF {
                                let n = body[j] as usize;
                                j += 1;
                                &body[j..j + n]
                            } else {
                                &body[j..j + *flen as usize]
                            };
                            j += v.len();
                            fields.insert(*fid, v.to_vec());
                        }
                        out.records.push(Rec {
                            template: tid,
                            fields,
                        });
                    }
                }
            }
            i += len;
        }
        out
    }
}

fn s(v: &[u8]) -> String {
    String::from_utf8(v.to_vec()).unwrap()
}

fn senders(p: &Packet) -> Vec<&Rec> {
    p.records
        .iter()
        .filter(|r| r.fields.contains_key(&1))
        .collect()
}

fn reporter() -> Reporter {
    let mut r = Reporter::new(12345);
    r.set_station("n0call", "fn42", "", "ShackBox 0.1.0")
        .unwrap();
    r
}

fn heard(call: &str, freq: u32) -> Heard<'_> {
    Heard {
        call,
        grid: None,
        freq_hz: freq,
        mode: Mode::Ft8,
        snr: Some(-10),
        start: T0,
    }
}

/// Poll every second until a datagram comes (or `limit` seconds pass).
fn run_until_sent(r: &mut Reporter, mono: &mut u32, limit: u32) -> Option<Vec<u8>> {
    let mut out = [0u8; 2000];
    for _ in 0..limit {
        let n = r.poll(*mono, T0 + *mono, &mut out).unwrap();
        if n > 0 {
            return Some(out[..n].to_vec());
        }
        *mono += 1;
    }
    None
}

#[test]
fn off_by_default_and_off_drops_everything() {
    let mut r = reporter();
    assert!(!r.enabled());
    assert_eq!(r.add(0, &heard("K1ABC", 14_074_000)), Err(Refused::Off));
    let mut out = [0u8; 1400];
    for m in 0..2000 {
        assert_eq!(r.poll(m, T0 + m, &mut out), Ok(0));
    }
    r.enable(true, 0);
    r.add(0, &heard("K1ABC", 14_074_000)).unwrap();
    assert_eq!(r.stats().queued, 1);
    r.enable(false, 10);
    assert_eq!(r.stats().queued, 0);
    // on again: the old spot is gone and the call may be reported again
    r.enable(true, 20);
    r.add(20, &heard("K1ABC", 14_074_000)).unwrap();
}

#[test]
fn needs_a_station_and_good_input() {
    let mut r = Reporter::new(1);
    r.enable(true, 0);
    assert_eq!(
        r.add(0, &heard("K1ABC", 14_074_000)),
        Err(Refused::NoStation)
    );
    assert_eq!(
        r.set_station("<...>", "FN42", "", "ShackBox"),
        Err(Refused::BadCall)
    );
    assert_eq!(
        r.set_station("N0CALL", "FN4", "", "ShackBox"),
        Err(Refused::BadGrid)
    );
    assert_eq!(
        r.set_station("N0CALL", "FN42", "", ""),
        Err(Refused::BadText)
    );
    assert_eq!(
        r.set_station("N0CALL", "FN42", &"a".repeat(65), "ShackBox"),
        Err(Refused::BadText)
    );
    r.set_station("N0CALL", "FN42hn", "EFHW 20 m", "ShackBox 0.1.0")
        .unwrap();
    assert_eq!(r.add(0, &heard("<...>", 14_074_000)), Err(Refused::BadCall));
    assert_eq!(r.add(0, &heard("K1ABC", 0)), Err(Refused::BadFreq));
    assert_eq!(
        r.add(
            0,
            &Heard {
                start: 1000,
                ..heard("K1ABC", 14_074_000)
            }
        ),
        Err(Refused::BadTime)
    );
    assert_eq!(
        r.add(
            0,
            &Heard {
                grid: Some("ZZ99"),
                ..heard("K1ABC", 14_074_000)
            }
        ),
        Err(Refused::BadGrid)
    );
    // none of the refusals used up the call
    r.add(0, &heard("K1ABC", 14_074_000)).unwrap();
}

#[test]
fn the_same_spot_twice_is_sent_once() {
    let mut r = reporter();
    r.enable(true, 0);
    let mut mono = 0;
    r.add(mono, &heard("K1ABC", 14_074_000)).unwrap();
    assert_eq!(
        r.add(mono + 15, &heard("k1abc", 14_075_000)),
        Err(Refused::Duplicate)
    );
    let p = run_until_sent(&mut r, &mut mono, 1000).unwrap();
    let mut rd = Reader::default();
    let pk = rd.read(&p);
    assert_eq!(senders(&pk).len(), 1);
    assert_eq!(r.stats().duplicates, 1);
}

#[test]
fn duplicate_windows() {
    let mut r = reporter();
    r.enable(true, 0);
    r.add(0, &heard("K1ABC", 14_074_000)).unwrap();
    // another band, but inside five minutes: no
    assert_eq!(
        r.add(MIN_INTERVAL_S - 1, &heard("K1ABC", 7_074_000)),
        Err(Refused::Duplicate)
    );
    // another band after five minutes: yes
    r.add(MIN_INTERVAL_S, &heard("K1ABC", 7_074_000)).unwrap();
    // back on the first band, inside the hour since the 40 m report: no
    assert_eq!(
        r.add(MIN_INTERVAL_S + 600, &heard("K1ABC", 7_075_000)),
        Err(Refused::Duplicate)
    );
    // same band an hour later: yes
    r.add(MIN_INTERVAL_S + SAME_BAND_S, &heard("K1ABC", 7_074_000))
        .unwrap();
}

#[test]
fn pacing_never_faster_than_five_minutes_and_never_on_the_clock() {
    let mut r = reporter();
    r.enable(true, 1000);
    let mut out = [0u8; 1400];
    let mut rd = Reader::default();
    let mut sends: Vec<(u32, Packet)> = vec![];
    let mut k = 0u32;
    for mono in 1000..1000 + 6 * 3600 {
        // a new station every 7 s, an FT8-like burst at each slot edge
        if mono % 7 == 0 || mono % 15 == 0 {
            k += 1;
            let call = format!("K{}AB{}", k % 10, (b'A' + (k / 10 % 26) as u8) as char);
            let call = format!("{call}{}", k / 260);
            let _ = r.add(
                mono,
                &Heard {
                    start: T0 + mono,
                    ..heard(&call, 14_074_000)
                },
            );
        }
        let n = r.poll(mono, T0 + mono, &mut out).unwrap();
        if n > 0 {
            sends.push((mono, rd.read(&out[..n])));
        }
    }
    assert!(sends.len() > 30);
    // first send 1..5 minutes after turning on
    assert!((1060..=1300).contains(&sends[0].0), "{}", sends[0].0);
    for w in sends.windows(2) {
        assert!(w[1].0 - w[0].0 >= MIN_INTERVAL_S);
    }
    // the gaps are not all the same (random part)
    let gaps: std::collections::HashSet<u32> = sends.windows(2).map(|w| w[1].0 - w[0].0).collect();
    assert!(gaps.len() > 3);
    // descriptors in the first three, then at least once an hour
    assert!(sends[..3].iter().all(|(_, p)| p.had_templates));
    let tmpl: Vec<u32> = sends
        .iter()
        .filter(|(_, p)| p.had_templates)
        .map(|(m, _)| *m)
        .collect();
    assert!(tmpl.len() < sends.len());
    for w in tmpl.windows(2) {
        assert!(w[1] - w[0] <= 3600);
    }
    // sequence numbers count the data records sent before
    for w in sends.windows(2) {
        assert_eq!(w[1].1.seq, w[0].1.seq + w[0].1.records.len() as u32);
    }
    assert_eq!(sends[0].1.seq, 0);
    // one identifier for the session; header time is the radio's time
    assert!(sends.iter().all(|(_, p)| p.ident == sends[0].1.ident));
    assert!(sends.iter().all(|(m, p)| p.time == T0 + m));
}

#[test]
fn a_full_queue_never_grows_and_big_queues_split() {
    let mut r = reporter();
    r.enable(true, 0);
    let mut refused = 0;
    for k in 0..1000u32 {
        let call = format!("K{}A{:04}", k % 10, k);
        let h = Heard {
            grid: Some("EM12ab"),
            ..heard(&call, 14_074_000 + k)
        };
        match r.add(400, &h) {
            Ok(()) => {}
            Err(Refused::Full) => refused += 1,
            Err(e) => panic!("{e:?}"),
        }
        assert!(r.stats().queued as usize <= QUEUE);
    }
    assert_eq!(refused, 1000 - QUEUE);
    assert_eq!(r.stats().dropped_full, refused as u32);
    // they go out over several datagrams, each within the size limit
    let mut mono = 400;
    let mut rd = Reader::default();
    let mut got = 0;
    let mut packets = 0;
    while got < QUEUE {
        let p = run_until_sent(&mut r, &mut mono, 2000).expect("a send");
        assert!(p.len() <= MAX_DATAGRAM);
        let pk = rd.read(&p);
        for rec in senders(&pk) {
            assert_eq!(s(&rec.fields[&3]), "EM12ab");
        }
        got += senders(&pk).len();
        packets += 1;
        mono += 1;
    }
    assert!(packets >= 2);
    assert_eq!(r.stats().queued, 0);
    assert_eq!(r.stats().sent_records as usize, QUEUE);
}

#[test]
fn record_contents() {
    let mut r = Reporter::new(7);
    r.set_station("N0CALL", "fn42hn", "Vertical", "ShackBox 0.1.0")
        .unwrap();
    r.set_test(true);
    r.enable(true, 0);
    r.add(
        0,
        &Heard {
            call: "K1ABC/P",
            grid: Some("fn31"),
            freq_hz: 7_075_512,
            mode: Mode::Ft4,
            snr: Some(-300),
            start: T0 + 7,
        },
    )
    .unwrap();
    r.add(
        0,
        &Heard {
            call: "N0CALL/M",
            grid: None,
            freq_hz: 10_140_200,
            mode: Mode::Wspr,
            snr: None,
            start: T0,
        },
    )
    .unwrap();
    let mut mono = 0;
    let p = run_until_sent(&mut r, &mut mono, 1000).unwrap();
    let pk = Reader::default().read(&p);
    let rx: Vec<_> = pk
        .records
        .iter()
        .filter(|r| r.fields.contains_key(&2))
        .collect();
    assert_eq!(rx.len(), 1);
    assert_eq!(s(&rx[0].fields[&2]), "N0CALL");
    assert_eq!(s(&rx[0].fields[&4]), "FN42hn");
    assert_eq!(s(&rx[0].fields[&8]), "ShackBox 0.1.0");
    assert_eq!(s(&rx[0].fields[&9]), "Vertical");
    let tx = senders(&pk);
    assert_eq!(tx.len(), 2);
    let a = tx.iter().find(|r| s(&r.fields[&1]) == "K1ABC/P").unwrap();
    assert_eq!(s(&a.fields[&10]), "FT4");
    assert_eq!(s(&a.fields[&3]), "FN31");
    assert_eq!(a.fields[&5], 7_075_512u32.to_be_bytes());
    assert_eq!(a.fields[&11], [0x81]);
    assert_eq!(a.fields[&150], (T0 + 7).to_be_bytes());
    // standard descriptors only (0x9993 basic, 0x9994 with locator)
    assert!(tx.iter().all(|r| [0x9993, 0x9994].contains(&r.template)));
    assert_eq!(rx[0].template, 0x9990);
    // no SNR without the agreed descriptor
    assert!(!a.fields.contains_key(&6));
    let b = tx.iter().find(|r| s(&r.fields[&1]) == "N0CALL/M").unwrap();
    assert_eq!(s(&b.fields[&10]), "WSPR");
    assert!(!b.fields.contains_key(&3));
}

#[test]
fn snr_only_with_the_switch() {
    let mut r = reporter();
    r.set_snr_template(true);
    r.enable(true, 0);
    r.add(
        0,
        &Heard {
            snr: Some(-300),
            ..heard("K1ABC", 14_074_000)
        },
    )
    .unwrap();
    r.add(
        0,
        &Heard {
            snr: Some(12),
            ..heard("K2ABC", 14_074_100)
        },
    )
    .unwrap();
    r.add(
        0,
        &Heard {
            snr: None,
            ..heard("K3ABC", 14_074_200)
        },
    )
    .unwrap();
    let mut mono = 0;
    let pk = Reader::default().read(&run_until_sent(&mut r, &mut mono, 1000).unwrap());
    let snr = |c: &str| {
        senders(&pk)
            .iter()
            .find(|r| s(&r.fields[&1]) == c)
            .unwrap()
            .fields
            .get(&6)
            .cloned()
    };
    assert_eq!(snr("K1ABC"), Some(vec![0x80])); // clamped to -128
    assert_eq!(snr("K2ABC"), Some(vec![12]));
    assert_eq!(snr("K3ABC"), None);
    for rec in senders(&pk) {
        assert_eq!(rec.fields[&11], [1]);
    }
}

#[test]
fn holds_without_the_time_and_drops_old_spots() {
    let mut r = reporter();
    r.enable(true, 0);
    r.add(0, &heard("K1ABC", 14_074_000)).unwrap();
    let mut out = [0u8; 1400];
    // the radio does not know the time: nothing goes, the spot waits
    for m in 0..1000 {
        assert_eq!(r.poll(m, 0, &mut out), Ok(0));
    }
    assert_eq!(r.stats().queued, 1);
    // an hour and more after the spot: dropped as old, nothing sent
    assert_eq!(r.poll(1000, T0 + 3601, &mut out), Ok(0));
    assert_eq!(r.stats().queued, 0);
    assert_eq!(r.stats().dropped_old, 1);
}

#[test]
fn a_small_buffer_is_an_error_not_an_overrun() {
    let mut r = reporter();
    r.enable(true, 0);
    r.add(0, &heard("K1ABC", 14_074_000)).unwrap();
    let mut tiny = [0u8; 40];
    let mut res = Ok(0);
    for m in 0..1000 {
        res = r.poll(m, T0 + m, &mut tiny);
        if res != Ok(0) {
            break;
        }
    }
    assert_eq!(res, Err(pskreport::encode::Error::TooSmall));
    assert_eq!(r.stats().queued, 1);
}

#[test]
fn force_templates_sends_them_again() {
    let mut r = reporter();
    r.enable(true, 0);
    let mut mono = 0;
    let mut rd = Reader::default();
    for k in 0..5u32 {
        r.add(mono, &heard(&format!("K{k}ABC"), 14_074_000))
            .unwrap();
        let pk = rd.read(&run_until_sent(&mut r, &mut mono, 1000).unwrap());
        assert_eq!(pk.had_templates, k < 3);
    }
    r.force_templates();
    r.add(mono, &heard("K9ABC", 14_074_000)).unwrap();
    assert!(
        rd.read(&run_until_sent(&mut r, &mut mono, 1000).unwrap())
            .had_templates
    );
}

/// A reporter on lent parts sends the same datagrams as the one with its own
/// arrays, while the spots fit its shorter queue.
#[test]
fn lent_parts_send_what_the_whole_reporter_sends() {
    let mut whole = reporter();
    let mut core = Core::new(12345);
    let mut queue = [Spot::NONE; 24];
    let mut seen = [Seen::NONE; 48];
    let mut p = Parts::new(&mut core, &mut queue, &mut seen);
    p.core()
        .set_station("n0call", "fn42", "", "ShackBox 0.1.0")
        .unwrap();
    whole.enable(true, 0);
    p.enable(true, 0);
    for k in 0..20u32 {
        let call = format!("K{}B{:03}", k % 10, k);
        let h = heard(&call, 14_074_000 + k);
        assert_eq!(whole.add(5, &h), p.add(5, &h));
    }
    let (mut a, mut b) = ([0u8; 1400], [0u8; 1400]);
    for m in 0..1000 {
        let ra = whole.poll(m, T0 + m, &mut a).unwrap();
        let rb = p.poll(m, T0 + m, &mut b).unwrap();
        assert_eq!(ra, rb);
        assert_eq!(a[..ra], b[..rb]);
    }
    assert_eq!(whole.stats(), p.core().stats());
    assert!(p.core().stats().datagrams >= 1);
}

/// The caller's queue length is the limit: the spot after it is dropped as
/// full, and a queue longer than QUEUE is used only up to QUEUE.
#[test]
fn a_lent_queue_holds_as_many_as_it_was_given() {
    for (len, holds) in [(1usize, 1usize), (24, 24), (QUEUE + 40, QUEUE)] {
        let mut core = Core::new(3);
        let mut queue = vec![Spot::NONE; len];
        let mut seen = vec![Seen::NONE; 1000];
        let mut p = Parts::new(&mut core, &mut queue, &mut seen);
        p.core()
            .set_station("N0CALL", "FN42", "", "ShackBox")
            .unwrap();
        p.enable(true, 0);
        let mut took = 0;
        for k in 0..(holds as u32 + 5) {
            let call = format!("K{}C{:03}", k % 10, k);
            match p.add(0, &heard(&call, 14_074_000)) {
                Ok(()) => took += 1,
                Err(e) => assert_eq!(e, Refused::Full),
            }
        }
        assert_eq!(took, holds, "queue of {len}");
        assert_eq!(p.core().stats().dropped_full, 5);
    }
    // No queue or no call memory at all: refused as full, never a panic.
    let mut core = Core::new(3);
    let mut seen = [Seen::NONE; 4];
    let mut p = Parts::new(&mut core, &mut [], &mut seen);
    p.core()
        .set_station("N0CALL", "FN42", "", "ShackBox")
        .unwrap();
    p.enable(true, 0);
    assert_eq!(p.add(0, &heard("K1ABC", 14_074_000)), Err(Refused::Full));
    let mut core = Core::new(3);
    let mut queue = [Spot::NONE; 4];
    let mut p = Parts::new(&mut core, &mut queue, &mut []);
    p.core()
        .set_station("N0CALL", "FN42", "", "ShackBox")
        .unwrap();
    p.enable(true, 0);
    assert_eq!(p.add(0, &heard("K1ABC", 14_074_000)), Err(Refused::Full));
    let mut out = [0u8; 1400];
    assert_eq!(p.poll(400, T0, &mut out), Ok(0));
}
