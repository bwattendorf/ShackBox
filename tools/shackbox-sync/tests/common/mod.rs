use awards::AwardQso;
use shackbox_sync::{hex, random};
use std::path::{Path, PathBuf};

/// A folder for one test, removed afterwards.
pub struct Tmp(pub PathBuf);

impl Tmp {
    pub fn new() -> Tmp {
        let mut r = [0u8; 8];
        random(&mut r).unwrap();
        let p = std::env::temp_dir().join(format!("sbx-sync-test-{}", hex(&r)));
        std::fs::create_dir_all(&p).unwrap();
        Tmp(p)
    }
    pub fn path(&self) -> &Path {
        &self.0
    }
}

impl Drop for Tmp {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

/// `n` made-up contacts numbered 1..=n (fixture call K1ABC only).
pub fn contacts(n: u32) -> Vec<AwardQso> {
    (1..=n).map(contact).collect()
}

pub fn contact(i: u32) -> AwardQso {
    let mut q = AwardQso::new();
    q.id = i;
    q.base.call.set_upper(b"K1ABC");
    q.base.date = 20261201 + (i / 100) % 28;
    q.base.time = 100000 + (i % 100) * 100;
    q.base
        .band
        .set_upper(if i.is_multiple_of(2) { b"20M" } else { b"40M" });
    q.base
        .mode
        .set_upper(if i.is_multiple_of(3) { b"CW" } else { b"FT8" });
    q.base.rst_sent.set(b"-10");
    q.base.grid.set_upper(b"FN42");
    q
}
