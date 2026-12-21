//! Test helpers: a memory mail store and message making. Made-up calls
//! (N0CALL, N0GATE) and a made-up test password only.
#![allow(dead_code)]

use std::collections::BTreeMap;
use winlink::lzhuf::{self, Lzhuf};
use winlink::message::{Date, Head, Writer};
use winlink::session::{Event, Session};
use winlink::store::{Answer, Delivery, OutInfo, Store};

pub const PASSWORD: &[u8] = b"test-not-a-password";

/// (mid, uncompressed size, compressed bytes, title)
pub type OutEntry = (Vec<u8>, u32, Vec<u8>, Vec<u8>);

#[derive(Default)]
pub struct MemStore {
    pub outbox: Vec<OutEntry>,
    pub results: Vec<(Vec<u8>, Delivery)>,
    /// Kept partial or whole compressed messages.
    pub partial: BTreeMap<Vec<u8>, Vec<u8>>,
    pub inbox: Vec<(Vec<u8>, Vec<u8>)>,
    pub failed: Vec<Vec<u8>>,
    /// MIDs we already have (answered with Reject).
    pub have: Vec<Vec<u8>>,
    /// MIDs to defer.
    pub later: Vec<Vec<u8>>,
    pub password: Option<Vec<u8>>,
    pub password_asked_for: Vec<Vec<u8>>,
    pub fail_writes: bool,
}

impl MemStore {
    pub fn add(&mut self, mid: &[u8], subject: &[u8], body: &[u8]) -> Vec<u8> {
        let raw = make_message(mid, subject, body, &[]);
        let c = compress(&raw);
        self.outbox
            .push((mid.to_vec(), raw.len() as u32, c, subject.to_vec()));
        raw
    }

    pub fn received(&self, mid: &[u8]) -> Option<Vec<u8>> {
        self.inbox
            .iter()
            .find(|(m, _)| m == mid)
            .map(|(_, d)| decompress(d))
    }
}

impl Store for MemStore {
    fn outbox_len(&mut self) -> usize {
        self.outbox.len()
    }
    fn outbox_info(&mut self, i: usize) -> Option<OutInfo> {
        let (mid, size, c, title) = self.outbox.get(i)?;
        Some(OutInfo::new(mid, *size, c.len() as u32, title))
    }
    fn outbox_read(&mut self, mid: &[u8], offset: u32, buf: &mut [u8]) -> usize {
        let Some((_, _, c, _)) = self.outbox.iter().find(|o| o.0 == mid) else {
            return 0;
        };
        let rest = c.get(offset as usize..).unwrap_or(&[]);
        let n = rest.len().min(buf.len());
        buf[..n].copy_from_slice(&rest[..n]);
        n
    }
    fn outbox_result(&mut self, mid: &[u8], result: Delivery) {
        self.results.push((mid.to_vec(), result));
        if result != Delivery::Deferred {
            self.outbox.retain(|o| o.0 != mid);
        }
    }
    fn inbox_offer(&mut self, mid: &[u8], _size: u32, _csize: u32) -> Answer {
        if self.have.iter().any(|m| m == mid) || self.inbox.iter().any(|(m, _)| m == mid) {
            return Answer::Reject;
        }
        if self.later.iter().any(|m| m == mid) {
            return Answer::Defer;
        }
        match self.partial.get(mid) {
            Some(p) if !p.is_empty() => Answer::Resume(p.len() as u32),
            _ => Answer::Accept,
        }
    }
    fn inbox_write(&mut self, mid: &[u8], offset: u32, data: &[u8]) -> bool {
        if self.fail_writes {
            return false;
        }
        let p = self.partial.entry(mid.to_vec()).or_default();
        if p.len() != offset as usize {
            p.truncate(offset as usize);
            if p.len() != offset as usize {
                return false;
            }
        }
        p.extend_from_slice(data);
        true
    }
    fn inbox_read(&mut self, mid: &[u8], offset: u32, buf: &mut [u8]) -> usize {
        let Some(p) = self.partial.get(mid) else {
            return 0;
        };
        let rest = p.get(offset as usize..).unwrap_or(&[]);
        let n = rest.len().min(buf.len());
        buf[..n].copy_from_slice(&rest[..n]);
        n
    }
    fn inbox_done(&mut self, mid: &[u8], ok: bool) {
        let data = self.partial.remove(mid).unwrap_or_default();
        if ok {
            self.inbox.push((mid.to_vec(), data));
        } else {
            self.failed.push(mid.to_vec());
        }
    }
    fn password(&mut self, call: &[u8], out: &mut [u8]) -> usize {
        self.password_asked_for.push(call.to_vec());
        match &self.password {
            Some(p) => {
                out[..p.len()].copy_from_slice(p);
                p.len()
            }
            None => 0,
        }
    }
}

pub fn make_message(mid: &[u8], subject: &[u8], body: &[u8], files: &[(&[u8], &[u8])]) -> Vec<u8> {
    let mut out = vec![0u8; body.len() + 4096 + files.iter().map(|f| f.1.len()).sum::<usize>()];
    let head = Head {
        mid,
        date: Date {
            year: 2026,
            month: 12,
            day: 18,
            hour: 15,
            minute: 4,
        },
        from: b"N0CALL",
        subject,
        mbo: b"N0CALL",
    };
    let mut w = Writer::begin(&mut out, &head).unwrap();
    w.to(&mut out, b"N0GATE").unwrap();
    for (name, data) in files {
        w.file(&mut out, name, data.len() as u32).unwrap();
    }
    w.body(&mut out, body).unwrap();
    for (_, data) in files {
        w.file_data(&mut out, data).unwrap();
    }
    let n = w.finish().unwrap();
    out.truncate(n);
    out
}

pub fn compress(raw: &[u8]) -> Vec<u8> {
    let mut z = Box::new(Lzhuf::new());
    let mut out = vec![0u8; raw.len() * 2 + 64];
    let n = lzhuf::compress(&mut z, raw, &mut out).unwrap();
    out.truncate(n);
    out
}

pub fn decompress(c: &[u8]) -> Vec<u8> {
    let mut z = Box::new(Lzhuf::new());
    let (_, size) = lzhuf::header(c).unwrap();
    let mut out = vec![0u8; size as usize];
    lzhuf::decompress(&mut z, c, &mut out).unwrap();
    out
}

pub fn events(s: &mut Session) -> Vec<Event> {
    let mut v = vec![];
    while let Some(e) = s.next_event() {
        v.push(e);
    }
    v
}

pub fn text(e: &[u8]) -> String {
    String::from_utf8_lossy(e).replace('\r', "\n")
}

pub struct Rng(pub u64);
impl Rng {
    pub fn next(&mut self) -> u64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        self.0 >> 33
    }
    pub fn text(&mut self, n: usize) -> Vec<u8> {
        const W: &[&str] = &[
            "net", "check", "in", "weather", "fuel", "camp", "radio", "73", "battery", "road",
            "QSL",
        ];
        let mut v = vec![];
        while v.len() < n {
            v.extend_from_slice(W[(self.next() % W.len() as u64) as usize].as_bytes());
            v.push(if self.next().is_multiple_of(9) {
                b'\n'
            } else {
                b' '
            });
        }
        v.truncate(n);
        v
    }
}
