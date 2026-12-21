//! Every parser fed random and mutated input: no panic, and what a
//! parser accepts is consistent. Plus compose/parse round trips with
//! random headers, bodies and attachments. Made-up calls only.

mod common;
use common::*;
use winlink::message::{self, crlf, Date, Head, MsgError, Writer};
use winlink::proto::{parse_answers, parse_proposal, MAX_PROPS};
use winlink::store::Answer;

fn rand_bytes(r: &mut Rng, n: usize) -> Vec<u8> {
    (0..n).map(|_| r.next() as u8).collect()
}

fn mutate(r: &mut Rng, v: &mut Vec<u8>) {
    for _ in 0..1 + r.next() % 4 {
        if v.is_empty() {
            v.push(r.next() as u8);
            continue;
        }
        let i = (r.next() as usize) % v.len();
        match r.next() % 4 {
            0 => v[i] = r.next() as u8,
            1 => {
                v.remove(i);
            }
            2 => v.insert(
                i,
                *b"\r\n: 0123456789".get((r.next() % 14) as usize).unwrap(),
            ),
            _ => v.truncate(i),
        }
    }
}

#[test]
fn message_round_trips() {
    let mut r = Rng(77);
    for k in 0..400 {
        let mid = format!("RT{:010}", k);
        let sl = 1 + (r.next() % 120) as usize;
        let subject = r.text(sl);
        // header values are read back without surrounding spaces
        let subject: Vec<u8> = subject
            .iter()
            .map(|&c| if c == b'\n' { b' ' } else { c })
            .collect();
        let subject = String::from_utf8(subject)
            .unwrap()
            .trim()
            .to_string()
            .into_bytes();
        if subject.is_empty() {
            continue;
        }
        let bl = 1 + (r.next() % 3000) as usize;
        let body_lf = r.text(bl);
        let mut body = vec![0u8; body_lf.len() * 2];
        let n = crlf(&body_lf, &mut body).unwrap();
        body.truncate(n);
        let nf = (r.next() % 4) as usize;
        let files: Vec<(Vec<u8>, Vec<u8>)> = (0..nf)
            .map(|i| {
                let len = (r.next() % 2000) as usize;
                (format!("file{i}.bin").into_bytes(), rand_bytes(&mut r, len))
            })
            .collect();
        let mut out = vec![0u8; 16_000];
        let head = Head {
            mid: mid.as_bytes(),
            date: Date {
                year: 2026,
                month: 1 + (k % 12) as u8,
                day: 1 + (k % 28) as u8,
                hour: (k % 24) as u8,
                minute: (k % 60) as u8,
            },
            from: b"W1BAW",
            subject: &subject,
            mbo: b"W1BAW",
        };
        let mut w = Writer::begin(&mut out, &head).unwrap();
        w.to(&mut out, b"N0CALL").unwrap();
        if k % 3 == 0 {
            w.cc(&mut out, b"SMTP:someone@example.invalid").unwrap();
        }
        for (name, data) in &files {
            w.file(&mut out, name, data.len() as u32).unwrap();
        }
        w.body(&mut out, &body).unwrap();
        for (_, data) in &files {
            w.file_data(&mut out, data).unwrap();
        }
        let len = w.finish().unwrap();
        let raw = &out[..len];
        let m = message::parse(raw).unwrap();
        assert_eq!(m.mid(), mid.as_bytes());
        assert_eq!(m.subject(), &subject[..]);
        assert_eq!(m.body(), &body[..]);
        assert_eq!(m.date(), Some(head.date));
        let got: Vec<_> = m.files().map(|(n, d)| (n.to_vec(), d.to_vec())).collect();
        assert_eq!(got, files);
        // and through the compression
        assert_eq!(decompress(&compress(raw)), raw);
    }
}

#[test]
fn writer_refuses_instead_of_overflowing() {
    let head = Head {
        mid: b"ABCDEFGHIJKL",
        date: Date {
            year: 2026,
            month: 12,
            day: 21,
            hour: 12,
            minute: 0,
        },
        from: b"W1BAW",
        subject: b"Test",
        mbo: b"W1BAW",
    };
    let mut full = vec![0u8; 1000];
    let mut w = Writer::begin(&mut full, &head).unwrap();
    w.to(&mut full, b"N0CALL").unwrap();
    w.body(&mut full, b"Hello").unwrap();
    let need = w.finish().unwrap();
    for cap in 0..need {
        let mut out = vec![0u8; cap];
        let r = Writer::begin(&mut out, &head).and_then(|mut w| {
            w.to(&mut out, b"N0CALL")?;
            w.body(&mut out, b"Hello")?;
            w.finish()
        });
        assert_eq!(r, Err(MsgError::OutputFull), "cap {cap}");
    }
    // fields too long or with bad bytes
    let mut out = vec![0u8; 1000];
    let long = [b'x'; 129];
    let bad = Head {
        subject: &long,
        ..head
    };
    assert!(Writer::begin(&mut out, &bad).is_err());
    let bad = Head {
        mid: b"TOOLONGMID0123",
        ..head
    };
    assert!(Writer::begin(&mut out, &bad).is_err());
    let bad = Head {
        subject: b"line\r\nInjected: yes",
        ..head
    };
    assert!(Writer::begin(&mut out, &bad).is_err());
}

#[test]
fn parsers_never_panic_on_junk() {
    let mut r = Rng(1234);
    let seed_msg = make_message(
        b"FUZZ00000001",
        b"Seed",
        b"Body text\r\nline 2",
        &[(b"a.txt", b"attach")],
    );
    let seeds: [&[u8]; 6] = [
        &seed_msg,
        b"FC EM TJKYEIMMHSRB 527 123 0",
        b"FA P W1BAW N0GATE N0CALL 24657_W1BAW 1345",
        b"YLA3350RH",
        b"2016/12/30 01:00",
        b"20161230010000",
    ];
    let mut answers = [Answer::Defer; MAX_PROPS];
    for i in 0..60_000 {
        let mut v = if i % 3 == 0 {
            let n = (r.next() % 300) as usize;
            rand_bytes(&mut r, n)
        } else {
            seeds[(r.next() % seeds.len() as u64) as usize].to_vec()
        };
        mutate(&mut r, &mut v);
        if let Ok(m) = message::parse(&v) {
            // whatever it accepts, it can walk without panicking
            let _ = (m.mid(), m.subject(), m.from(), m.date(), m.body().len());
            assert!(m.mid().len() <= 12 && !m.mid().is_empty());
            for (n, d) in m.files() {
                let _ = (n.len(), d.len());
            }
            for (n, val) in m.headers() {
                let _ = (n, val);
            }
        }
        if let Some(p) = parse_proposal(&v) {
            assert!(p.mid().len() <= 12);
        }
        if let Some(n) = parse_answers(&v, &mut answers) {
            assert!(n <= MAX_PROPS);
        }
        if let Some(d) = Date::parse(&v) {
            assert_eq!(Date::parse(&d.text()), Some(d));
        }
    }
}
