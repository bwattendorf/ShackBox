//! Test helpers: temporary folders, made-up release files, a fresh TEST
//! key pair per test (made by the tool's own keygen; never a fixed key,
//! never committed), and running the program.
#![allow(dead_code)] // each test file uses some of these

use std::path::{Path, PathBuf};
use std::process::{Command, Output};
use std::sync::atomic::{AtomicU32, Ordering};

static N: AtomicU32 = AtomicU32::new(0);

/// A fresh, empty folder, removed when dropped.
pub struct Tmp(pub PathBuf);

impl Tmp {
    pub fn new(tag: &str) -> Tmp {
        let t = std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .unwrap()
            .as_nanos();
        let p = std::env::temp_dir().join(format!(
            "shackbox-sign-test-{tag}-{}-{}-{t}",
            std::process::id(),
            N.fetch_add(1, Ordering::SeqCst)
        ));
        std::fs::create_dir_all(&p).unwrap();
        Tmp(p)
    }

    pub fn path(&self, rel: &str) -> PathBuf {
        self.0.join(rel)
    }
}

impl Drop for Tmp {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

/// Made-up file contents (not random, so failures repeat).
pub fn content(seed: u32, len: usize) -> Vec<u8> {
    let mut x = seed.wrapping_mul(2_654_435_761).wrapping_add(1);
    (0..len)
        .map(|_| {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            (x >> 8) as u8
        })
        .collect()
}

pub fn put(dir: &Path, card_path: &str, data: &[u8]) {
    let p = card_path
        .split('/')
        .fold(dir.to_path_buf(), |p, s| p.join(s));
    std::fs::create_dir_all(p.parent().unwrap()).unwrap();
    std::fs::write(p, data).unwrap();
}

/// A made-up release folder: APP.BIN, DSPPROG.BIN, an app and a map.
pub fn release_dir(dir: &Path) {
    put(dir, "IC-705/APP.BIN", &content(1, 70_001));
    put(dir, "IC-705/DSPPROG.BIN", &content(2, 5_000));
    put(dir, "IC-705/APPS/XARA.BIN", &content(3, 1_234));
    put(dir, "SHACKBOX/MAPS/RI.MAP", &content(4, 99));
}

pub fn bin() -> &'static str {
    env!("CARGO_BIN_EXE_shackbox-sign")
}

pub fn run(args: &[&str]) -> Output {
    Command::new(bin()).args(args).output().unwrap()
}

pub fn text(o: &Output) -> String {
    format!(
        "{}{}",
        String::from_utf8_lossy(&o.stdout),
        String::from_utf8_lossy(&o.stderr)
    )
}

/// A release folder, a fresh TEST key pair and a signed manifest, all
/// made through the program: (tmp, release dir, secret file, public
/// file, manifest file).
pub struct Setup {
    pub tmp: Tmp,
    pub rel: PathBuf,
    pub secret: PathBuf,
    pub public: PathBuf,
    pub man: PathBuf,
}

pub fn s(p: &Path) -> &str {
    p.to_str().unwrap()
}

pub fn setup(tag: &str) -> Setup {
    let tmp = Tmp::new(tag);
    let rel = tmp.path("release");
    release_dir(&rel);
    let (secret, public, man) = (
        tmp.path("test.secret"),
        tmp.path("test.pub"),
        tmp.path("MANIFEST.TXT"),
    );
    let o = run(&["keygen", "--out", s(&secret), "--pub", s(&public)]);
    assert!(o.status.success(), "{}", text(&o));
    let o = run(&[
        "manifest",
        "--dir",
        s(&rel),
        "--seq",
        "17",
        "--version",
        "0.6.0-beta3",
        "--channel",
        "beta",
        "--model",
        "IC-705",
        "--min-seq",
        "12",
        "--out",
        s(&man),
    ]);
    assert!(o.status.success(), "{}", text(&o));
    let o = run(&["sign", "--key", s(&secret), s(&man)]);
    assert!(o.status.success(), "{}", text(&o));
    Setup {
        tmp,
        rel,
        secret,
        public,
        man,
    }
}

/// The secret key's hex digits, from the test's own secret file.
pub fn secret_hex(secret: &Path) -> String {
    std::fs::read_to_string(secret)
        .unwrap()
        .lines()
        .nth(1)
        .unwrap()
        .to_string()
}
