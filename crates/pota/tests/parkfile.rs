//! Park file lookups over made-up park lists (no real park database here).

use pota::parkfile::{check, ParkError, ParkFile, ReadFailed, Source};
use pota::Ref;

struct Mem {
    data: Vec<u8>,
    reads: usize,
    fail_from: Option<u32>,
}

impl Mem {
    fn new(data: impl Into<Vec<u8>>) -> Self {
        Mem {
            data: data.into(),
            reads: 0,
            fail_from: None,
        }
    }
    fn len(&self) -> u32 {
        self.data.len() as u32
    }
}

impl Source for Mem {
    fn read_at(&mut self, off: u32, buf: &mut [u8]) -> Result<usize, ReadFailed> {
        self.reads += 1;
        if self.fail_from.is_some_and(|f| off >= f) {
            return Err(ReadFailed);
        }
        let off = off as usize;
        let n = buf.len().min(self.data.len().saturating_sub(off));
        buf[..n].copy_from_slice(&self.data[off..off + n]);
        Ok(n)
    }
}

fn chk(m: &mut Mem, buf: &mut [u8]) -> Result<u32, (ParkError, u32)> {
    let l = m.len();
    check(m, l, buf)
}

fn opn(m: &mut Mem, buf: &mut [u8]) -> Result<ParkFile, ParkError> {
    let l = m.len();
    ParkFile::open(m, l, buf)
}

fn r(s: &str) -> Ref {
    Ref::parse(s.as_bytes()).unwrap()
}

/// A made-up list: prefixes CA, K, US; numbers spread so 4- and 5-digit
/// numbers mix; every 7th name quoted with a comma inside.
fn made_up() -> (String, Vec<String>) {
    let mut refs = vec![];
    let mut text = String::from("reference,name,location,grid,latitude,longitude\n");
    for pre in ["CA", "K", "US"] {
        for i in 0..400u32 {
            let n = i * 37 + 1;
            let rf = if n < 10000 {
                format!("{pre}-{n:04}")
            } else {
                format!("{pre}-{n}")
            };
            let name = if i % 7 == 0 {
                format!("\"Made-up Park {i}, North\"")
            } else {
                format!("Made-up Park {i}")
            };
            let (grid, lat, lon) = if i % 5 == 0 {
                ("".into(), "".into(), "".into())
            } else {
                (
                    "FN41ab".to_string(),
                    format!("41.{i:03}"),
                    format!("-71.{i:03}"),
                )
            };
            text += &format!("{rf},{name},US-RI,{grid},{lat},{lon}\n");
            refs.push(rf);
        }
    }
    (text, refs)
}

fn find(m: &mut Mem, key: &str, buf: &mut [u8]) -> Result<Option<pota::parkfile::Park>, ParkError> {
    let pf = opn(m, buf)?;
    pf.find(m, &r(key), buf)
}

#[test]
fn every_park_in_a_made_up_list_is_found_and_others_are_not() {
    let (text, refs) = made_up();
    let mut m = Mem::new(text.clone());
    let mut buf = [0u8; 160];
    assert_eq!(chk(&mut m, &mut buf), Ok(refs.len() as u32));
    for (i, rf) in refs.iter().enumerate() {
        let p = find(&mut m, rf, &mut buf)
            .unwrap()
            .unwrap_or_else(|| panic!("{rf} not found"));
        assert_eq!(p.reference.as_str(), rf);
        let k = i % 400;
        if k % 7 == 0 {
            assert_eq!(p.name.as_str(), format!("Made-up Park {k}, North"));
        } else {
            assert_eq!(p.name.as_str(), format!("Made-up Park {k}"));
        }
        assert_eq!(p.location.as_str(), "US-RI");
        if k % 5 == 0 {
            assert!(!p.has_pos);
            assert!(p.grid.is_empty());
        } else {
            assert!(p.has_pos);
            assert_eq!(p.grid.as_str(), "FN41ab");
            assert_eq!(p.lat_e6, 41_000_000 + k as i32 * 1000);
            assert_eq!(p.lon_e6, -(71_000_000 + k as i32 * 1000));
        }
    }
    for absent in [
        "CA-0000",
        "CA-0002",
        "AA-0001",
        "ZZ-0001",
        "US-99999",
        "K-0001@US-RI",
        "US-14765",
    ] {
        assert_eq!(find(&mut m, absent, &mut buf).unwrap(), None, "{absent}");
    }
}

#[test]
fn a_lookup_reads_the_file_only_a_few_times() {
    let (text, _) = made_up();
    let mut m = Mem::new(text);
    let mut buf = [0u8; 160];
    let pf = opn(&mut m, &mut buf).unwrap();
    for key in ["CA-0001", "K-7400", "US-14764", "ZZ-0001"] {
        m.reads = 0;
        pf.find(&mut m, &r(key), &mut buf).unwrap();
        // About 2 log2(size) for the bisection; the file is ~60 kB.
        assert!(m.reads <= 50, "{key}: {} reads", m.reads);
    }
}

#[test]
fn lower_bound_and_next_walk_the_list_in_order() {
    let (text, refs) = made_up();
    let mut m = Mem::new(text);
    let mut buf = [0u8; 160];
    let pf = opn(&mut m, &mut buf).unwrap();
    // From K-0000: the first K park, then on.
    let mut off = pf.lower_bound(&mut m, &r("K-0000"), &mut buf).unwrap();
    let first_k = refs.iter().position(|x| x.starts_with("K-")).unwrap();
    for want in &refs[first_k..first_k + 30] {
        let (p, next) = pf.next(&mut m, off, &mut buf).unwrap().unwrap();
        assert_eq!(&p.reference.as_str(), want);
        off = next;
    }
    // Past the last park: nothing.
    let end = pf.lower_bound(&mut m, &r("ZZ-0001"), &mut buf).unwrap();
    assert_eq!(pf.next(&mut m, end, &mut buf).unwrap(), None);
}

#[test]
fn no_header_crlf_blank_lines_comments_and_header_columns_in_any_order() {
    let plain = "# made-up parks\n\nUS-0001,Alpha,US-RI,FN41,41.5,-71.5\r\nUS-0002,Beta,US-MA,,,\r\n\nUS-0010,Gamma,US-CT,FN31pr,41.25,-72.75\n";
    let mut m = Mem::new(plain);
    let mut buf = [0u8; 64];
    assert_eq!(chk(&mut m, &mut buf), Ok(3));
    let p = find(&mut m, "US-0010", &mut buf).unwrap().unwrap();
    assert_eq!((p.name.as_str(), p.grid.as_str()), ("Gamma", "FN31pr"));
    assert_eq!(
        find(&mut m, "US-0002", &mut buf)
            .unwrap()
            .unwrap()
            .location
            .as_str(),
        "US-MA"
    );
    // A header naming other columns, another order, extras ignored.
    let other = "active,longitude,reference,locationDesc,name,grid6,latitude\n1,-71.25,us-0007,US-RI,Delta,fn41AB,41.75\n";
    let mut m = Mem::new(other);
    let p = find(&mut m, "US-0007", &mut buf).unwrap().unwrap();
    assert_eq!(p.name.as_str(), "Delta");
    assert_eq!(p.grid.as_str(), "FN41ab");
    assert_eq!((p.lat_e6, p.lon_e6), (41_750_000, -71_250_000));
    // A file with no final newline, and an empty file.
    let mut m = Mem::new("US-0001,A\nUS-0002,B");
    assert!(find(&mut m, "US-0002", &mut buf).unwrap().is_some());
    let mut m = Mem::new("");
    assert_eq!(find(&mut m, "US-0002", &mut buf).unwrap(), None);
    assert_eq!(check(&mut m, 0, &mut buf), Ok(0));
}

#[test]
fn faults_are_reported_with_their_line() {
    let mut buf = [0u8; 64];
    let cases: [(&str, ParkError, u32); 7] = [
        ("US-0002,B\nUS-0001,A\n", ParkError::Unsorted, 2),
        ("US-0001,A\nUS-0001,A\n", ParkError::Duplicate, 2),
        ("US-0001,A,US-RI,FN41,91.0,0\n", ParkError::Malformed, 1),
        ("US-0001,A,US-RI,FN41,41.0,\n", ParkError::Malformed, 1),
        ("US-0001,A,US-RI,ZZ99,,\n", ParkError::Malformed, 1),
        ("US-0001,\"A\n", ParkError::Malformed, 1),
        ("US-0001,A\nUS-00x2,B\n", ParkError::Malformed, 2),
    ];
    for (text, e, line) in cases {
        let mut m = Mem::new(text);
        assert_eq!(chk(&mut m, &mut buf), Err((e, line)), "{text:?}");
    }
    // A malformed park is an error when looked up, not a wrong answer.
    let mut m = Mem::new("US-0001,A,US-RI,FN41,91.0,0\n");
    assert_eq!(find(&mut m, "US-0001", &mut buf), Err(ParkError::Malformed));
    // A line longer than the buffer.
    let long = format!("US-0001,{}\nUS-0002,B\n", "x".repeat(100));
    let mut m = Mem::new(long);
    assert_eq!(chk(&mut m, &mut buf), Err((ParkError::LineTooLong, 1)));
    assert_eq!(
        find(&mut m, "US-0002", &mut buf),
        Err(ParkError::LineTooLong)
    );
    // A card read error, and a buffer too small to work with.
    let (text, _) = made_up();
    let mut m = Mem::new(text);
    m.fail_from = Some(1000);
    assert_eq!(
        find(&mut m, "US-0001", &mut [0u8; 160]),
        Err(ParkError::Read)
    );
    assert_eq!(
        ParkFile::open(&mut m, 10, &mut [0u8; 8]),
        Err(ParkError::BufTooSmall)
    );
}

fn rng(seed: &mut u64) -> u64 {
    *seed ^= *seed << 13;
    *seed ^= *seed >> 7;
    *seed ^= *seed << 17;
    *seed
}

#[test]
fn random_sorted_lists_answer_like_a_linear_scan() {
    let mut seed = 0x1234_5678_9ABC_DEF1u64;
    for _ in 0..300 {
        let n = (rng(&mut seed) % 60) as usize;
        let mut refs: Vec<Ref> = (0..n)
            .map(|_| {
                let pre = ["A", "K", "US", "VE"][(rng(&mut seed) % 4) as usize];
                let num = rng(&mut seed) % 12000;
                let s = if num < 10000 {
                    format!("{pre}-{num:04}")
                } else {
                    format!("{pre}-{num}")
                };
                r(&s)
            })
            .collect();
        refs.sort_by(|a, b| a.order(b));
        refs.dedup();
        let mut text = String::new();
        if rng(&mut seed).is_multiple_of(2) {
            text += "reference,name\n";
        }
        for x in &refs {
            if rng(&mut seed).is_multiple_of(5) {
                text += "\n";
            }
            text += &format!("{},P\n", x.as_str());
        }
        let mut m = Mem::new(text);
        let mut buf = [0u8; 40];
        assert_eq!(chk(&mut m, &mut buf), Ok(refs.len() as u32));
        let pf = opn(&mut m, &mut buf).unwrap();
        for _ in 0..20 {
            let num = rng(&mut seed) % 12000;
            let pre = ["A", "K", "US", "VE"][(rng(&mut seed) % 4) as usize];
            let key = r(&if num < 10000 {
                format!("{pre}-{num:04}")
            } else {
                format!("{pre}-{num}")
            });
            let want = refs
                .iter()
                .find(|x| x.order(&key) != core::cmp::Ordering::Less);
            let off = pf.lower_bound(&mut m, &key, &mut buf).unwrap();
            let got = pf
                .next(&mut m, off, &mut buf)
                .unwrap()
                .map(|(p, _)| p.reference);
            assert_eq!(got.as_ref(), want, "key {}", key.as_str());
        }
        for x in &refs {
            assert!(pf.find(&mut m, x, &mut buf).unwrap().is_some());
        }
    }
}

#[test]
fn fuzz_random_and_damaged_files_never_panic() {
    let (text, _) = made_up();
    let good = text.into_bytes();
    let mut seed = 0xDEAD_BEEF_CAFE_F00Du64;
    for _ in 0..3000 {
        let data: Vec<u8> = match rng(&mut seed) % 3 {
            0 => (0..rng(&mut seed) % 500)
                .map(|_| b"US-0123456789,\"\n\r@.#-K"[(rng(&mut seed) % 22) as usize])
                .collect(),
            1 => {
                let mut d = good[..2000].to_vec();
                for _ in 0..1 + rng(&mut seed) % 10 {
                    let i = (rng(&mut seed) as usize) % d.len();
                    d[i] = rng(&mut seed) as u8;
                }
                d
            }
            _ => (0..rng(&mut seed) % 300)
                .map(|_| rng(&mut seed) as u8)
                .collect(),
        };
        let mut m = Mem::new(data);
        let cap = 32 + (rng(&mut seed) % 100) as usize;
        let mut buf = vec![0u8; cap];
        let _ = chk(&mut m, &mut buf);
        if let Ok(pf) = opn(&mut m, &mut buf) {
            for key in ["US-0001", "K-0038", "ZZ-9999", "A-0001"] {
                let _ = pf.find(&mut m, &r(key), &mut buf);
            }
        }
    }
}
