//! A small random-input harness for ShackBox's parsers, used only by tests.
//!
//! No dependencies and no `unsafe`. Every case gets its own random number
//! generator, derived from the run's seed and the case number, so any case
//! can be replayed on its own. A case that panics or runs too long fails
//! the test with the seed, the case number and (for byte and text inputs)
//! the input itself.
//!
//! Bounds, per test, from the environment (defaults in brackets):
//!
//! - `FUZZ_SEED`: the run's seed, decimal or 0x hex (a hash of the test's
//!   name, so a plain `cargo test` always runs the same cases);
//! - `FUZZ_CASES`: at most this many cases (the test's own number);
//! - `FUZZ_SECS`: stop after this many seconds (1.0);
//! - `FUZZ_HANG`: a single case taking longer than this many seconds is a
//!   hang (20);
//! - `FUZZ_ONLY`: run only this case number (to replay a failure).
//!
//! A long run: `FUZZ_CASES=10000000 FUZZ_SECS=600 cargo test -p fuzzkit
//! --release --test aprs`.

use std::panic::{catch_unwind, AssertUnwindSafe};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::mpsc;
use std::sync::Arc;
use std::time::{Duration, Instant};

/// xorshift64*: small, fast, good enough to pick mutations.
#[derive(Clone, Debug)]
pub struct Rng(u64);

impl Rng {
    pub fn new(seed: u64) -> Rng {
        // splitmix64 once so nearby seeds give unrelated streams
        let mut z = seed.wrapping_add(0x9E37_79B9_7F4A_7C15);
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        z ^= z >> 31;
        Rng(if z == 0 { 1 } else { z })
    }

    pub fn next_u64(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        self.0 = x;
        x.wrapping_mul(0x2545_F491_4F6C_DD1D)
    }

    pub fn u32(&mut self) -> u32 {
        (self.next_u64() >> 32) as u32
    }

    pub fn u8(&mut self) -> u8 {
        (self.next_u64() >> 56) as u8
    }

    /// 0..n (0 when n is 0).
    pub fn below(&mut self, n: usize) -> usize {
        if n == 0 {
            0
        } else {
            (self.next_u64() % n as u64) as usize
        }
    }

    /// lo..=hi
    pub fn range(&mut self, lo: usize, hi: usize) -> usize {
        lo + self.below(hi.saturating_sub(lo) + 1)
    }

    /// true one time in n
    pub fn one_in(&mut self, n: usize) -> bool {
        self.below(n) == 0
    }

    /// 0.0..1.0
    pub fn unit(&mut self) -> f32 {
        (self.next_u64() >> 40) as f32 / (1u64 << 24) as f32
    }

    pub fn pick<'a, T>(&mut self, xs: &'a [T]) -> Option<&'a T> {
        xs.get(self.below(xs.len()))
    }

    pub fn fill(&mut self, out: &mut [u8]) {
        for b in out {
            *b = self.u8();
        }
    }

    /// Cut `len` into random chunk lengths (for streaming decoders: feed
    /// the same input in odd pieces, including empty ones).
    pub fn chunks(&mut self, len: usize) -> Vec<usize> {
        let mut out = Vec::new();
        let mut left = len;
        while left > 0 {
            let n = match self.below(4) {
                0 => 0,
                1 => self.range(1, 3),
                2 => self.range(1, 200),
                _ => self.range(1, 5000),
            }
            .min(left);
            out.push(n);
            left -= n;
        }
        out
    }
}

/// The settings of one fuzz test.
#[derive(Clone, Debug)]
pub struct Config {
    pub name: String,
    pub seed: u64,
    pub cases: u64,
    pub secs: f64,
    pub hang_secs: f64,
    pub only: Option<u64>,
}

fn env_u64(key: &str) -> Option<u64> {
    let v = std::env::var(key).ok()?;
    let v = v.trim();
    match v.strip_prefix("0x") {
        Some(h) => u64::from_str_radix(h, 16).ok(),
        None => v.parse().ok(),
    }
}

fn env_f64(key: &str) -> Option<f64> {
    std::env::var(key)
        .ok()?
        .trim()
        .parse()
        .ok()
        .filter(|x: &f64| x.is_finite() && *x > 0.0)
}

fn fnv(s: &str) -> u64 {
    let mut h = 0xcbf2_9ce4_8422_2325u64;
    for b in s.bytes() {
        h ^= u64::from(b);
        h = h.wrapping_mul(0x0000_0100_0000_01b3);
    }
    h
}

impl Config {
    /// A test called `name` running at most `cases` cases (unless
    /// `FUZZ_CASES` says otherwise).
    pub fn new(name: &str, cases: u64) -> Config {
        Config {
            name: name.to_string(),
            seed: env_u64("FUZZ_SEED").unwrap_or_else(|| fnv(name)),
            cases: env_u64("FUZZ_CASES").unwrap_or(cases),
            secs: env_f64("FUZZ_SECS").unwrap_or(1.0),
            hang_secs: env_f64("FUZZ_HANG").unwrap_or(20.0),
            only: env_u64("FUZZ_ONLY"),
        }
    }

    fn case_rng(&self, case: u64) -> Rng {
        Rng::new(self.seed ^ case.wrapping_mul(0xD6E8_FEB8_6659_FD93))
    }
}

/// What a run did.
#[derive(Clone, Copy, Debug)]
pub struct Stats {
    pub cases: u64,
    pub elapsed: Duration,
}

enum Msg {
    Done(u64),
    Panic(u64, String),
}

fn panic_text(e: &(dyn std::any::Any + Send)) -> String {
    if let Some(s) = e.downcast_ref::<&str>() {
        (*s).to_string()
    } else if let Some(s) = e.downcast_ref::<String>() {
        s.clone()
    } else {
        "(non-string panic)".to_string()
    }
}

/// The core loop. `gen` makes a case's input from its generator, `f` runs
/// the code under test on it (with the same generator, for chunking and
/// the like), `show` describes an input in a failure report.
///
/// The cases run on a worker thread. A panic stops the run and fails the
/// test with the case; a case running longer than the hang limit fails the
/// test with the case while the worker is left behind (it ends with the
/// test process).
pub fn run<T, G, F, S>(cfg: Config, gen: G, f: F, show: S) -> Stats
where
    T: 'static,
    G: Fn(&mut Rng) -> T + Clone + Send + 'static,
    F: Fn(&T, &mut Rng) + Send + 'static,
    S: Fn(&T) -> String,
{
    let current = Arc::new(AtomicU64::new(u64::MAX));
    let ticks = Arc::new(AtomicU64::new(0));
    let stop = Arc::new(AtomicBool::new(false));
    let (tx, rx) = mpsc::channel();
    let start = Instant::now();
    {
        let cfg = cfg.clone();
        let gen = gen.clone();
        let current = Arc::clone(&current);
        let ticks = Arc::clone(&ticks);
        let stop = Arc::clone(&stop);
        std::thread::Builder::new()
            .name(format!("fuzz {}", cfg.name))
            .stack_size(64 << 20)
            .spawn(move || {
                let budget = Duration::from_secs_f64(cfg.secs);
                let (first, last) = match cfg.only {
                    Some(c) => (c, c + 1),
                    None => (0, cfg.cases),
                };
                let mut done = 0;
                for case in first..last {
                    if stop.load(Ordering::Relaxed)
                        || (cfg.only.is_none() && start.elapsed() > budget && done > 0)
                    {
                        break;
                    }
                    current.store(case, Ordering::SeqCst);
                    ticks.fetch_add(1, Ordering::SeqCst);
                    let mut rng = cfg.case_rng(case);
                    let r = catch_unwind(AssertUnwindSafe(|| {
                        let input = gen(&mut rng);
                        f(&input, &mut rng);
                    }));
                    if let Err(e) = r {
                        let _ = tx.send(Msg::Panic(case, panic_text(e.as_ref())));
                        return;
                    }
                    done += 1;
                }
                let _ = tx.send(Msg::Done(done));
            })
            .expect("fuzz worker thread");
    }
    let replay = |case: u64| {
        format!(
            "fuzz test `{}`: seed {:#x}, case {}\n  replay: FUZZ_SEED={:#x} FUZZ_ONLY={} cargo test -p fuzzkit --release <test> {}",
            cfg.name, cfg.seed, case, cfg.seed, case, cfg.name
        )
    };
    let describe = |case: u64| {
        let mut rng = cfg.case_rng(case);
        let input = gen(&mut rng);
        let mut s = show(&input);
        if s.len() > 20_000 {
            s.truncate(20_000);
            s.push_str("...");
        }
        s
    };
    let mut seen = 0u64;
    let mut since = Instant::now();
    loop {
        match rx.recv_timeout(Duration::from_millis(50)) {
            Ok(Msg::Done(n)) => {
                let st = Stats {
                    cases: n,
                    elapsed: start.elapsed(),
                };
                eprintln!(
                    "fuzz `{}`: {} cases in {:.2} s (seed {:#x})",
                    cfg.name,
                    st.cases,
                    st.elapsed.as_secs_f64(),
                    cfg.seed
                );
                return st;
            }
            Ok(Msg::Panic(case, msg)) => {
                panic!(
                    "{}\n  panic: {}\n  input: {}",
                    replay(case),
                    msg,
                    describe(case)
                );
            }
            Err(mpsc::RecvTimeoutError::Disconnected) => {
                panic!(
                    "fuzz test `{}`: the worker ended without a report",
                    cfg.name
                );
            }
            Err(mpsc::RecvTimeoutError::Timeout) => {
                let t = ticks.load(Ordering::SeqCst);
                if t != seen {
                    seen = t;
                    since = Instant::now();
                } else if since.elapsed().as_secs_f64() > cfg.hang_secs {
                    stop.store(true, Ordering::SeqCst);
                    let case = current.load(Ordering::SeqCst);
                    panic!(
                        "{}\n  HANG: one case ran over {} s\n  input: {}",
                        replay(case),
                        cfg.hang_secs,
                        describe(case)
                    );
                }
            }
        }
    }
}

/// Bytes that often break parsers.
pub const INTERESTING: &[u8] = &[
    0, 1, 2, 7, 8, 9, 0x0A, 0x0D, 0x10, 0x1F, 0x20, 0x22, 0x27, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x39,
    0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x40, 0x5B, 0x5C, 0x5D, 0x7B, 0x7D, 0x7E, 0x7F, 0x80, 0x81, 0xC0,
    0xC3, 0xDB, 0xDC, 0xDD, 0xFD, 0xFE, 0xFF,
];

const NUMBERS: &[&[u8]] = &[
    b"0",
    b"-1",
    b"-0",
    b"99999999999999999999999",
    b"4294967295",
    b"4294967296",
    b"2147483648",
    b"-2147483649",
    b"65535",
    b"65536",
    b"1e309",
    b"NaN",
    b"inf",
    b"-",
    b".",
    b"1.",
    b".5",
    b"0x",
    b"+",
    b"",
];

/// One structured change to `v`.
pub fn mutate_once(v: &mut Vec<u8>, rng: &mut Rng, others: &[Vec<u8>], max: usize) {
    let len = v.len();
    match rng.below(16) {
        0 if len > 0 => {
            let i = rng.below(len);
            v[i] ^= 1 << rng.below(8);
        }
        1 if len > 0 => {
            let i = rng.below(len);
            v[i] = rng.u8();
        }
        2 if len > 0 => {
            let i = rng.below(len);
            v[i] = *rng.pick(INTERESTING).unwrap_or(&0);
        }
        3 => {
            let i = rng.below(len + 1);
            let b = if rng.one_in(2) {
                rng.u8()
            } else {
                *rng.pick(INTERESTING).unwrap_or(&0)
            };
            v.insert(i, b);
        }
        4 if len > 0 => {
            let i = rng.below(len);
            let n = rng.range(1, (len - i).min(64));
            v.drain(i..i + n);
        }
        5 => {
            let n = rng.below(len + 1);
            v.truncate(n);
        }
        6 if len > 0 => {
            // duplicate a chunk somewhere
            let i = rng.below(len);
            let n = rng.range(1, (len - i).min(256));
            let chunk: Vec<u8> = v[i..i + n].to_vec();
            let at = rng.below(len + 1);
            let times = if rng.one_in(8) { rng.range(2, 64) } else { 1 };
            for _ in 0..times {
                v.splice(at..at, chunk.iter().copied());
            }
        }
        7 if !others.is_empty() => {
            // splice: a prefix of v with a suffix of another sample
            let o = &others[rng.below(others.len())];
            let a = rng.below(len + 1);
            let b = rng.below(o.len() + 1);
            v.truncate(a);
            v.extend_from_slice(&o[b..]);
        }
        8 if len > 0 => {
            // lie in a 16-bit or 32-bit field, either byte order
            let w = if rng.one_in(2) { 2 } else { 4 };
            let i = rng.below(len);
            let val: u32 = match rng.below(6) {
                0 => 0,
                1 => u32::MAX,
                2 => 0x7FFF_FFFF,
                3 => 0x8000_0000,
                4 => rng.below(300) as u32,
                _ => rng.u32(),
            };
            let le = val.to_le_bytes();
            let big = rng.one_in(2);
            for k in 0..w {
                let b = if big { le[w - 1 - k] } else { le[k] };
                if let Some(x) = v.get_mut(i + k) {
                    *x = b;
                }
            }
        }
        9 => {
            // a strange number in the text
            let i = rng.below(len + 1);
            let n = rng.pick(NUMBERS).copied().unwrap_or(b"0");
            v.splice(i..i, n.iter().copied());
        }
        10 if len > 0 => {
            // overwrite a run with one byte
            let i = rng.below(len);
            let n = rng.range(1, (len - i).min(128));
            let b = if rng.one_in(2) {
                rng.u8()
            } else {
                *rng.pick(INTERESTING).unwrap_or(&0)
            };
            for x in &mut v[i..i + n] {
                *x = b;
            }
        }
        11 => {
            // random bytes appended or inserted
            let i = rng.below(len + 1);
            let n = rng.range(1, 64);
            let mut r = vec![0u8; n];
            rng.fill(&mut r);
            v.splice(i..i, r);
        }
        12 if len > 1 => {
            // swap two bytes
            let i = rng.below(len);
            let j = rng.below(len);
            v.swap(i, j);
        }
        13 => {
            // a long run (fields longer than any buffer)
            let i = rng.below(len + 1);
            let n = rng.range(100, 4000);
            let b = if rng.one_in(2) { b'A' } else { rng.u8() };
            v.splice(i..i, std::iter::repeat_n(b, n));
        }
        14 if len > 0 => {
            // a byte +- 1 (off-by-one lengths and counts)
            let i = rng.below(len);
            v[i] = if rng.one_in(2) {
                v[i].wrapping_add(1)
            } else {
                v[i].wrapping_sub(1)
            };
        }
        _ => {
            if len > 0 {
                let i = rng.below(len);
                v[i] = v[i].to_ascii_lowercase();
            }
        }
    }
    v.truncate(max);
}

/// A byte input: a mutated sample most of the time, otherwise random bytes
/// or random text.
pub fn gen_bytes(rng: &mut Rng, seeds: &[Vec<u8>], max: usize) -> Vec<u8> {
    let roll = rng.below(20);
    if seeds.is_empty() || roll == 0 {
        let n = rng.below(max.min(4096) + 1);
        let mut v = vec![0u8; n];
        rng.fill(&mut v);
        return v;
    }
    if roll == 1 {
        let n = rng.below(max.min(1024) + 1);
        return (0..n).map(|_| rng.range(0x20, 0x7E) as u8).collect();
    }
    let mut v = seeds[rng.below(seeds.len())].clone();
    if roll == 2 {
        // the plain sample now and then
        return v;
    }
    let n = if rng.one_in(4) {
        rng.range(1, 32)
    } else {
        rng.range(1, 6)
    };
    for _ in 0..n {
        mutate_once(&mut v, rng, seeds, max);
    }
    v
}

/// Show bytes as text where printable, hex otherwise.
pub fn show_bytes(b: &[u8]) -> String {
    let mut s = format!("{} bytes, hex: ", b.len());
    for x in b {
        s.push_str(&format!("{x:02x}"));
    }
    s.push_str("\n  as text: ");
    s.push_str(&String::from_utf8_lossy(b).escape_debug().to_string());
    s
}

/// Fuzz a byte parser: `seeds` are valid samples, `max` the longest input.
pub fn bytes<F>(name: &str, cases: u64, seeds: &[&[u8]], max: usize, f: F) -> Stats
where
    F: Fn(&[u8]) + Send + 'static,
{
    let seeds: Vec<Vec<u8>> = seeds.iter().map(|s| s.to_vec()).collect();
    run(
        Config::new(name, cases),
        move |rng: &mut Rng| gen_bytes(rng, &seeds, max),
        move |v: &Vec<u8>, _| f(v),
        |v: &Vec<u8>| show_bytes(v),
    )
}

/// Fuzz a parser of files that carry a check value (CRC, checksum): three
/// cases in four go through `fix`, which makes the check value right again,
/// so the mutations reach the parser behind the check.
pub fn bytes_fixed<F, X>(name: &str, cases: u64, seeds: &[&[u8]], max: usize, fix: X, f: F) -> Stats
where
    F: Fn(&[u8]) + Send + 'static,
    X: Fn(&mut Vec<u8>) + Clone + Send + 'static,
{
    let seeds: Vec<Vec<u8>> = seeds.iter().map(|s| s.to_vec()).collect();
    run(
        Config::new(name, cases),
        move |rng: &mut Rng| {
            let mut v = gen_bytes(rng, &seeds, max);
            if !rng.one_in(4) {
                fix(&mut v);
            }
            v
        },
        move |v: &Vec<u8>, _| f(v),
        |v: &Vec<u8>| show_bytes(v),
    )
}

/// CRC-32 (the zip one: reflected 0xEDB88320, start and end inverted).
pub fn crc32(data: &[u8]) -> u32 {
    let mut c = !0u32;
    for &b in data {
        c ^= u32::from(b);
        for _ in 0..8 {
            c = if c & 1 != 0 {
                (c >> 1) ^ 0xEDB8_8320
            } else {
                c >> 1
            };
        }
    }
    !c
}

/// A file source that may return fewer bytes than asked (a flaky card):
/// `cut` is the byte offset after which reads come up short.
#[derive(Clone, Debug)]
pub struct Flaky<'a> {
    pub data: &'a [u8],
    pub cut: usize,
}

impl Flaky<'_> {
    pub fn read(&self, offset: u32, buf: &mut [u8]) -> usize {
        let o = offset as usize;
        let Some(src) = self.data.get(o..) else {
            return 0;
        };
        let mut n = src.len().min(buf.len());
        if o + n > self.cut {
            n = self.cut.saturating_sub(o);
        }
        buf[..n].copy_from_slice(&src[..n]);
        n
    }
}

/// Fuzz a text parser (`&str`): byte mutations, then lossy UTF-8.
pub fn text<F>(name: &str, cases: u64, seeds: &[&str], max: usize, f: F) -> Stats
where
    F: Fn(&str) + Send + 'static,
{
    let seeds: Vec<Vec<u8>> = seeds.iter().map(|s| s.as_bytes().to_vec()).collect();
    run(
        Config::new(name, cases),
        move |rng: &mut Rng| {
            let mut v = gen_bytes(rng, &seeds, max);
            if rng.one_in(8) {
                // multi-byte characters where single bytes are expected
                let i = rng.below(v.len() + 1);
                let c = *rng
                    .pick(&["é", "€", "😀", "\u{0}", "\u{FEFF}", "ß"])
                    .unwrap_or(&"é");
                v.splice(i..i, c.bytes());
            }
            String::from_utf8_lossy(&v).into_owned()
        },
        move |s: &String, _| f(s),
        |s: &String| format!("{} bytes: {:?}", s.len(), s),
    )
}

/// Fuzz a bit-level decoder. `seeds` are valid bit streams, one bit (0 or
/// one) to a byte; the mutations work on those bytes and every byte is then
/// reduced to its low bit.
pub fn bits<F>(name: &str, cases: u64, seeds: &[Vec<u8>], max: usize, f: F) -> Stats
where
    F: Fn(&[u8]) + Send + 'static,
{
    let seeds: Vec<Vec<u8>> = seeds.to_vec();
    run(
        Config::new(name, cases),
        move |rng: &mut Rng| {
            let mut v = gen_bytes(rng, &seeds, max);
            for b in &mut v {
                *b &= 1;
            }
            v
        },
        move |v: &Vec<u8>, _| f(v),
        |v: &Vec<u8>| {
            let s: String = v.iter().map(|b| if *b == 0 { '0' } else { '1' }).collect();
            format!("{} bits: {s}", v.len())
        },
    )
}

/// Bytes to bits, most significant first, one bit a byte.
pub fn to_bits_msb(b: &[u8]) -> Vec<u8> {
    b.iter()
        .flat_map(|x| (0..8).rev().map(move |k| (x >> k) & 1))
        .collect()
}

/// Audio-like samples: noise, tones, sweeps, square waves, clipping, DC,
/// silence and bursts, mixed, at random levels.
pub fn gen_audio(rng: &mut Rng, max: usize) -> Vec<i16> {
    let n = if rng.one_in(10) {
        rng.below(64)
    } else {
        rng.below(max + 1)
    };
    let mut out = vec![0i16; n];
    let mut i = 0;
    while i < n {
        let len = rng.range(1, (n - i).max(1)).min(n - i);
        let amp = match rng.below(5) {
            0 => 0.0,
            1 => rng.unit() * 100.0,
            2 => rng.unit() * 8000.0,
            3 => 32767.0,
            _ => rng.unit() * 40000.0, // clipped
        };
        let kind = rng.below(8);
        let f0 = rng.unit() * 0.5;
        let f1 = rng.unit() * 0.5;
        let mut ph = 0.0f32;
        for k in 0..len {
            let t = k as f32 / len.max(1) as f32;
            let x = match kind {
                0 => rng.unit() * 2.0 - 1.0,
                1 => {
                    ph += core::f32::consts::TAU * f0;
                    ph.sin()
                }
                2 => {
                    ph += core::f32::consts::TAU * (f0 + (f1 - f0) * t);
                    ph.sin()
                }
                3 => {
                    if ((k as f32 * f0 * 2.0) as u64).is_multiple_of(2) {
                        1.0
                    } else {
                        -1.0
                    }
                }
                4 => 1.0,
                5 => {
                    if k % 2 == 0 {
                        1.0
                    } else {
                        -1.0
                    }
                }
                6 => {
                    // keyed tone (on/off, like CW or FSK bursts)
                    ph += core::f32::consts::TAU * f0;
                    if (k / (1 + (f1 * 2000.0) as usize)).is_multiple_of(2) {
                        ph.sin()
                    } else {
                        0.0
                    }
                }
                _ => {
                    // two-tone FSK at a random rate
                    let f = if (k / (1 + (f1 * 400.0) as usize)).is_multiple_of(3) {
                        f0
                    } else {
                        f1
                    };
                    ph += core::f32::consts::TAU * f;
                    ph.sin()
                }
            };
            let y = (x * amp).clamp(-32768.0, 32767.0);
            if let Some(o) = out.get_mut(i + k) {
                *o = y as i16;
            }
        }
        i += len;
    }
    if !out.is_empty() && rng.one_in(4) {
        // a few wild samples
        for _ in 0..rng.range(1, 16) {
            let j = rng.below(out.len());
            out[j] = *rng.pick(&[i16::MIN, i16::MAX, -1, 0, 1]).unwrap_or(&0);
        }
    }
    out
}

/// Fuzz a streaming audio decoder. `f` gets the samples and the case's
/// generator (use [`Rng::chunks`] to feed them in pieces).
pub fn audio<F>(name: &str, cases: u64, max: usize, f: F) -> Stats
where
    F: Fn(&[i16], &mut Rng) + Send + 'static,
{
    run(
        Config::new(name, cases),
        move |rng: &mut Rng| gen_audio(rng, max),
        move |x: &Vec<i16>, rng| f(x, rng),
        |x: &Vec<i16>| {
            format!(
                "{} audio samples (regenerate with the seed and case)",
                x.len()
            )
        },
    )
}

/// Audio from a valid signal, damaged: cuts, repeats, overlaid noise or
/// tones, gain, polarity, silence; or plain [`gen_audio`] now and then.
pub fn gen_audio_from(rng: &mut Rng, seeds: &[Vec<i16>], max: usize) -> Vec<i16> {
    if seeds.is_empty() || rng.one_in(4) {
        return gen_audio(rng, max);
    }
    let mut v = seeds[rng.below(seeds.len())].clone();
    for _ in 0..rng.range(1, 5) {
        let len = v.len();
        match rng.below(7) {
            0 if len > 0 => {
                let i = rng.below(len);
                let n = rng.range(1, len - i);
                v.drain(i..i + n);
            }
            1 if len > 0 => {
                let i = rng.below(len);
                let n = rng.range(1, (len - i).min(20_000));
                let chunk: Vec<i16> = v[i..i + n].to_vec();
                let at = rng.below(len + 1);
                v.splice(at..at, chunk);
            }
            2 => {
                let noise = gen_audio(rng, v.len().max(1));
                for (a, b) in v.iter_mut().zip(noise) {
                    *a = a.saturating_add(b);
                }
            }
            3 => {
                let g = rng.unit() * 4.0;
                for a in &mut v {
                    *a = (f32::from(*a) * g).clamp(-32768.0, 32767.0) as i16;
                }
            }
            4 => {
                for a in &mut v {
                    *a = a.saturating_neg();
                }
            }
            5 if len > 0 => {
                let i = rng.below(len);
                let n = rng.range(1, len - i);
                for a in &mut v[i..i + n] {
                    *a = 0;
                }
            }
            _ => {
                let extra = gen_audio(rng, 5000);
                let at = rng.below(len + 1);
                v.splice(at..at, extra);
            }
        }
    }
    v.truncate(max);
    v
}

/// Fuzz a streaming audio decoder starting from valid signals.
pub fn audio_from<F>(name: &str, cases: u64, seeds: Vec<Vec<i16>>, max: usize, f: F) -> Stats
where
    F: Fn(&[i16], &mut Rng) + Send + 'static,
{
    run(
        Config::new(name, cases),
        move |rng: &mut Rng| gen_audio_from(rng, &seeds, max),
        move |x: &Vec<i16>, rng| f(x, rng),
        |x: &Vec<i16>| {
            format!(
                "{} audio samples (regenerate with the seed and case)",
                x.len()
            )
        },
    )
}

/// Feed `x` to `push` in the chunk sizes the generator picks.
pub fn feed<T: Copy>(x: &[T], rng: &mut Rng, mut push: impl FnMut(&[T])) {
    let mut at = 0;
    for n in rng.chunks(x.len()) {
        if let Some(c) = x.get(at..at + n) {
            push(c);
        }
        at += n;
    }
}

/// Soft values for decoders that take them: normal, huge, zero, and
/// non-finite values.
pub fn gen_soft(rng: &mut Rng, n: usize) -> Vec<f32> {
    let style = rng.below(6);
    (0..n)
        .map(|_| match style {
            0 => rng.unit() * 2.0 - 1.0,
            1 => (rng.unit() * 2.0 - 1.0) * 1e30,
            2 => 0.0,
            3 => *rng
                .pick(&[
                    f32::NAN,
                    f32::INFINITY,
                    f32::NEG_INFINITY,
                    f32::MAX,
                    f32::MIN,
                    -0.0,
                ])
                .unwrap_or(&0.0),
            4 => f32::from_bits(rng.u32()),
            _ => {
                if rng.one_in(10) {
                    f32::NAN
                } else {
                    (rng.unit() * 2.0 - 1.0) * 10.0
                }
            }
        })
        .collect()
}

/// Fuzz a soft-decision decoder taking `n` values.
pub fn soft<F>(name: &str, cases: u64, n: usize, f: F) -> Stats
where
    F: Fn(&[f32]) + Send + 'static,
{
    run(
        Config::new(name, cases),
        move |rng: &mut Rng| gen_soft(rng, n),
        move |x: &Vec<f32>, _| f(x),
        |x: &Vec<f32>| format!("{x:?}"),
    )
}

/// Copy the front of `src` into a fixed array, zero-padded.
pub fn arr<const N: usize>(src: &[u8]) -> [u8; N] {
    let mut a = [0u8; N];
    for (d, s) in a.iter_mut().zip(src) {
        *d = *s;
    }
    a
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rng_is_repeatable() {
        let mut a = Rng::new(5);
        let mut b = Rng::new(5);
        for _ in 0..100 {
            assert_eq!(a.next_u64(), b.next_u64());
        }
        assert_ne!(Rng::new(5).next_u64(), Rng::new(6).next_u64());
    }

    #[test]
    fn chunks_cover_the_input() {
        let mut r = Rng::new(1);
        for n in [0usize, 1, 7, 10_000] {
            assert_eq!(r.chunks(n).iter().sum::<usize>(), n);
        }
    }

    #[test]
    fn a_panic_is_reported_with_its_case() {
        let r = std::panic::catch_unwind(|| {
            bytes("selftest_panic", 10_000, &[b"abc"], 16, |b| {
                if b.first() == Some(&0x42) {
                    panic!("found it");
                }
            })
        });
        let e = r.expect_err("the harness must fail the test");
        let msg = panic_text(e.as_ref());
        assert!(
            msg.contains("found it") && msg.contains("FUZZ_ONLY="),
            "{msg}"
        );
    }

    #[test]
    fn a_hang_is_reported() {
        std::env::remove_var("FUZZ_HANG");
        let cfg = Config {
            hang_secs: 0.3,
            ..Config::new("selftest_hang", 100)
        };
        let r = std::panic::catch_unwind(|| {
            run(
                cfg,
                |rng: &mut Rng| rng.u8(),
                |b: &u8, _| {
                    if *b < 200 {
                        std::thread::sleep(Duration::from_secs(5));
                    }
                },
                |b: &u8| b.to_string(),
            )
        });
        let e = r.expect_err("the harness must fail the test");
        assert!(panic_text(e.as_ref()).contains("HANG"));
    }

    #[test]
    fn inputs_stay_within_max() {
        let seeds = vec![b"hello, world".to_vec(), vec![0xFF; 40]];
        let mut r = Rng::new(9);
        for _ in 0..5000 {
            assert!(gen_bytes(&mut r, &seeds, 50).len() <= 50);
        }
    }
}
