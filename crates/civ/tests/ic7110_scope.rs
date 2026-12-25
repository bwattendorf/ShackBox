#![allow(clippy::unwrap_used, clippy::expect_used, clippy::indexing_slicing)]
//! Scope lines over USB, put together from made-up pieces. How Icom shares
//! 475 points between the ten data pieces is not printed, so several ways
//! are tried.

use civ::ic7110::scope::{Line, Scope, View, POINTS, TOP};
use civ::ic7110::{Band, ADDR};
use civ::{Event, Frame, Parser, CONTROLLER_ADDR as PC};

fn bcd(n: u8) -> u8 {
    ((n / 10) << 4) | (n % 10)
}
fn hz5(v: i64) -> [u8; 5] {
    let mut b = civ::bcd::freq_to_bcd(v.unsigned_abs()).unwrap();
    if v < 0 {
        b[4] |= 0xF0;
    }
    b
}
fn first(band: u8, mode: u8, a: i64, b: i64, out: u8) -> Frame {
    let mut p = vec![0, band, 0x01, 0x11, mode];
    p.extend(hz5(a));
    p.extend(hz5(b));
    p.push(out);
    Frame::new(PC, ADDR, 0x27, &p).unwrap()
}
fn piece(band: u8, order: u8, pts: &[u8]) -> Frame {
    let mut p = vec![0, band, bcd(order), 0x11];
    p.extend(pts);
    Frame::new(PC, ADDR, 0x27, &p).unwrap()
}
fn wave() -> Vec<u8> {
    (0..POINTS)
        .map(|i| (i * 7 % (usize::from(TOP) + 1)) as u8)
        .collect()
}
/// A whole line; `each` points in a piece, the rest in the last.
fn line(band: u8, each: usize) -> Vec<Frame> {
    let w = wave();
    let mut v = vec![first(band, 0, 14_100_000, 50_000, 0)];
    for i in 0..10usize {
        let to = if i == 9 { POINTS } else { (i + 1) * each };
        v.push(piece(band, i as u8 + 2, &w[i * each..to]));
    }
    v
}

#[test]
fn a_whole_line() {
    for each in [47, 48, 50] {
        for (byte, band) in [(0, Band::Main), (1, Band::Sub)] {
            let mut s = Scope::new();
            let f = line(byte, each);
            for x in &f[..10] {
                assert_eq!(s.push(x), None);
                assert!(s.points().is_empty(), "half a line is not shown");
            }
            let view = View::Center {
                hz: 14_100_000,
                span: 50_000,
            };
            assert_eq!(s.push(&f[10]), Some(Line::Ready { band, view }));
            assert_eq!(s.points(), wave());
        }
    }
}

#[test]
fn it_goes_through_the_byte_parser() {
    let (mut p, mut s, mut last) = (Parser::new(), Scope::new(), None);
    for f in line(0, 50) {
        let mut out = [0u8; civ::frame::MAX_FRAME];
        let n = f.encode(&mut out).unwrap();
        for &b in &out[..n] {
            if let Some(Event::Frame(f)) = p.push(b) {
                last = s.push(&f);
            }
        }
    }
    assert!(matches!(last, Some(Line::Ready { .. })));
}

#[test]
fn edges_can_start_below_zero() {
    for mode in 1..=3 {
        let mut s = Scope::new();
        s.push(&first(0, mode, -20_000, 80_000, 0));
        let mut got = None;
        for f in &line(0, 50)[1..] {
            got = s.push(f);
        }
        let view = View::Edges {
            lo: -20_000,
            hi: 80_000,
        };
        assert_eq!(
            got,
            Some(Line::Ready {
                band: Band::Main,
                view
            })
        );
    }
}

#[test]
fn out_of_range_has_no_line() {
    let mut s = Scope::new();
    let got = s.push(&first(1, 1, 144_000_000, 146_000_000, 1));
    assert!(matches!(
        got,
        Some(Line::OutOfRange {
            band: Band::Sub,
            ..
        })
    ));
    assert!(s.points().is_empty());
    assert_eq!(s.push(&piece(1, 2, &[1; 50])), None, "nothing was begun");
}

/// One piece missing, twice, or in the wrong place: that line is never
/// shown, and the next whole one is.
#[test]
fn a_damaged_line_is_never_shown() {
    let good = line(0, 50);
    for i in 0..11usize {
        for kind in 0..3 {
            let mut f = good.clone();
            match kind {
                0 => {
                    f.remove(i);
                }
                // (the last piece twice is a whole line and one to ignore)
                1 if i > 0 && i < 10 => f.insert(i, good[i]),
                2 if i > 0 && i < 10 => f.swap(i, i + 1),
                _ => continue,
            }
            let mut s = Scope::new();
            for x in &f {
                assert!(!matches!(s.push(x), Some(Line::Ready { .. })), "{kind} {i}");
                assert!(s.points().is_empty());
            }
            let got = good.iter().map(|x| s.push(x)).last().unwrap();
            assert!(matches!(got, Some(Line::Ready { .. })), "after {kind} {i}");
        }
    }
}

#[test]
fn wrong_contents_lose_the_line() {
    let good = line(0, 50);
    let bad = [
        piece(1, 5, &[1; 50]),
        piece(0, 5, &[TOP + 1; 50]),
        piece(0, 5, &[]),
        Frame::new(PC, ADDR, 0x27, &[0, 0, 0x05, 0x01, 9]).unwrap(),
        Frame::new(PC, ADDR, 0x27, &[0, 2, 0x05, 0x11, 9]).unwrap(),
    ];
    for b in bad {
        let mut s = Scope::new();
        for x in &good[..4] {
            s.push(x);
        }
        assert_eq!(s.push(&b), Some(Line::Lost));
        for x in &good[4..] {
            assert_eq!(s.push(x), None);
        }
    }
    // one point too few, or too many, at the end
    for n in [24, 26] {
        let mut s = Scope::new();
        for x in &good[..10] {
            s.push(x);
        }
        assert_eq!(s.push(&piece(0, 11, &vec![1; n])), Some(Line::Lost), "{n}");
    }
}

#[test]
fn a_first_piece_that_makes_no_sense() {
    for f in [
        first(0, 4, 1, 2, 0),
        first(0, 0, 14_000_000, 0, 0),
        first(0, 1, 146_000_000, 144_000_000, 0),
        first(0, 0, 14_000_000, 50_000, 2),
        piece(0, 1, &[0; 11]),
    ] {
        let mut s = Scope::new();
        assert_eq!(s.push(&f), Some(Line::Lost));
        assert_eq!(s.push(&piece(0, 2, &[1; 50])), None);
    }
}

#[test]
fn other_frames_do_not_disturb_a_line() {
    let mut s = Scope::new();
    let mut got = None;
    for f in line(0, 50) {
        got = s.push(&f);
        for other in [
            Frame::new(PC, ADDR, 0x03, &[0; 5]).unwrap(),
            Frame::new(PC, ADDR, 0x27, &[0x10, 0x01]).unwrap(),
            Frame::new(PC, 0xA4, 0x27, &[0, 0, 0x02, 0x11, 1]).unwrap(),
        ] {
            assert_eq!(s.push(&other), None);
        }
    }
    assert!(matches!(got, Some(Line::Ready { .. })));
    assert_eq!(s.points().len(), POINTS);
}

/// A piece is missing but the number of points comes out right: still lost.
#[test]
fn the_count_alone_does_not_make_a_line() {
    let mut s = Scope::new();
    let mut f = line(0, 50);
    f[10] = piece(0, 11, &[7; 75]);
    f.remove(4);
    for x in &f {
        assert!(!matches!(s.push(x), Some(Line::Ready { .. })));
    }
}
