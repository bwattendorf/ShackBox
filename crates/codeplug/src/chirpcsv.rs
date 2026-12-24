//! CHIRP's generic CSV into a book, with CHIRP's rules for its columns (the
//! same rules as `crates/chirp`, which imports into the 100 memory
//! channels): Location, Frequency, Duplex (blank, `+`, `-`, `split`,
//! `off`), Offset, Tone (blank, Tone, TSQL, DTCS, Cross with CrossMode),
//! rToneFreq, cToneFreq, DtcsCode, DtcsPolarity, RxDtcsCode, Mode, Skip
//! (blank, S, P), Name, Comment, plus the D-STAR columns URCALL, RPT1CALL
//! and RPT2CALL. Location becomes CH (1..=10000); 0, or a number the book
//! already uses, takes the lowest free number. Power is never imported. A
//! tone on a channel that is not FM, and a P (priority) skip, are noted as
//! dropped. The header must start with Location and have Frequency.

use crate::csv::{find_col, Record, Records};
use crate::directory::{add_imported, Notes};
use crate::{text_of, trim, Book, ChanCol, ChanRow, File, Options, Sink, Why, COMMENT_LEN};
use crate::{Sq, NAME_LEN};
use chirp::{parse_dcs, parse_mhz, parse_tone, Mode};

const HEADS: [&str; 18] = [
    "Location",
    "Name",
    "Frequency",
    "Duplex",
    "Offset",
    "Tone",
    "rToneFreq",
    "cToneFreq",
    "DtcsCode",
    "DtcsPolarity",
    "RxDtcsCode",
    "CrossMode",
    "Mode",
    "Skip",
    "Comment",
    "URCALL",
    "RPT1CALL",
    "RPT2CALL",
];

const LOC: usize = 0;
const NAME: usize = 1;
const FREQ: usize = 2;
const DUP: usize = 3;
const OFF: usize = 4;
const TONE: usize = 5;
const RT: usize = 6;
const CT: usize = 7;
const DTCS: usize = 8;
const POL: usize = 9;
const RXDTCS: usize = 10;
const CROSS: usize = 11;
const MODE: usize = 12;
const SKIP: usize = 13;
const COMMENT: usize = 14;
const UR: usize = 15;
const R1: usize = 16;
const R2: usize = 17;

fn tone(f: &[&[u8]; 18], k: usize, fallback: usize) -> Result<Sq, Why> {
    let s = if f[k].is_empty() { f[fallback] } else { f[k] };
    parse_tone(s).map(Sq::Tone).ok_or(Why::Tone)
}

fn dcs(f: &[&[u8]; 18], k: usize, fallback: usize, inverted: bool) -> Result<Sq, Why> {
    let s = if f[k].is_empty() { f[fallback] } else { f[k] };
    parse_dcs(s)
        .map(|code| Sq::Dcs { code, inverted })
        .ok_or(Why::Tone)
}

fn polarity(s: &[u8]) -> Result<(bool, bool), Why> {
    let inv = |c: u8| match c {
        b'N' | b'n' => Ok(false),
        b'R' | b'r' => Ok(true),
        _ => Err(Why::Tone),
    };
    match s {
        [] => Ok((false, false)),
        [t, r] => Ok((inv(*t)?, inv(*r)?)),
        _ => Err(Why::Tone),
    }
}

#[derive(PartialEq, Clone, Copy)]
enum K {
    None,
    Tone,
    Dtcs,
}

fn kind(s: &[u8]) -> Option<K> {
    if s.is_empty() {
        Some(K::None)
    } else if s.eq_ignore_ascii_case(b"Tone") {
        Some(K::Tone)
    } else if s.eq_ignore_ascii_case(b"DTCS") {
        Some(K::Dtcs)
    } else {
        None
    }
}

/// (tx, rx) squelch from Tone, CrossMode and the tone columns.
fn squelch(f: &[&[u8]; 18]) -> Result<(Sq, Sq), Why> {
    let mode = f[TONE];
    if mode.is_empty() {
        return Ok((Sq::None, Sq::None));
    }
    if mode.eq_ignore_ascii_case(b"Tone") {
        return Ok((tone(f, RT, RT)?, Sq::None));
    }
    if mode.eq_ignore_ascii_case(b"TSQL") {
        let t = tone(f, CT, RT)?;
        return Ok((t, t));
    }
    if mode.eq_ignore_ascii_case(b"DTCS") {
        let (ti, ri) = polarity(f[POL])?;
        return Ok((dcs(f, DTCS, DTCS, ti)?, dcs(f, DTCS, DTCS, ri)?));
    }
    if !mode.eq_ignore_ascii_case(b"Cross") {
        return Err(Why::Tone);
    }
    let cross = f[CROSS];
    let arrow = cross.windows(2).position(|w| w == b"->").ok_or(Why::Tone)?;
    let tk = kind(cross.get(..arrow).unwrap_or(&[])).ok_or(Why::Tone)?;
    let rk = kind(cross.get(arrow + 2..).unwrap_or(&[])).ok_or(Why::Tone)?;
    if tk == K::None && rk == K::None || tk == K::Tone && rk == K::None {
        return Err(Why::Tone);
    }
    let pol = if tk == K::Dtcs || rk == K::Dtcs {
        polarity(f[POL])?
    } else {
        (false, false)
    };
    let tx = match tk {
        K::None => Sq::None,
        K::Tone => tone(f, RT, RT)?,
        K::Dtcs => dcs(f, DTCS, DTCS, pol.0)?,
    };
    let rx = match rk {
        K::None => Sq::None,
        K::Tone => tone(f, CT, RT)?,
        K::Dtcs => dcs(f, RXDTCS, DTCS, pol.1)?,
    };
    Ok((tx, rx))
}

/// The row for one CHIRP line, or why it is refused.
fn row_of(f: &[&[u8]; 18], book: &Book, notes: &mut Notes) -> Result<ChanRow, Why> {
    let loc = crate::parse_u32(f[LOC])
        .filter(|&v| v <= crate::MAX_CHANNELS as u32)
        .ok_or(Why::Ch)? as u16;
    let ch = if loc == 0 || book.channel(loc).is_some() {
        book.free_ch(1).ok_or(Why::Full)?
    } else {
        loc
    };
    let rx = parse_mhz(f[FREQ]).filter(|&hz| hz != 0).ok_or(Why::Rx)?;
    let (mode, narrow) = Mode::parse_chirp(f[MODE]).ok_or(Why::Mode)?;
    let dup = f[DUP];
    let off = || parse_mhz(f[OFF]).ok_or(Why::Tx);
    let tx = if dup.is_empty() {
        Some(rx)
    } else if dup == b"+" {
        Some(rx.checked_add(off()?).ok_or(Why::Tx)?)
    } else if dup == b"-" {
        Some(rx.checked_sub(off()?).filter(|&t| t != 0).ok_or(Why::Tx)?)
    } else if dup.eq_ignore_ascii_case(b"split") {
        Some(off()?).filter(|&t| t != 0).map(Some).ok_or(Why::Tx)?
    } else if dup.eq_ignore_ascii_case(b"off") {
        None
    } else {
        return Err(Why::Tx);
    };
    let (tx_sq, rx_sq) = squelch(f)?;
    let mut r = ChanRow::default();
    let mut nb = [0u8; 16];
    r.set(ChanCol::Ch, text_of(&mut nb, |o| o.num(ch.into())));
    if r.set_cut(ChanCol::Name, f[NAME], NAME_LEN) {
        notes.add(Why::NameCut);
    }
    if r.set_cut(ChanCol::Comment, f[COMMENT], COMMENT_LEN) {
        notes.add(Why::NameCut);
    }
    r.set(ChanCol::Mode, crate::mode_text(mode, narrow).as_bytes());
    r.set(ChanCol::Rx, text_of(&mut nb, |o| o.mhz(rx)));
    match tx {
        None => r.set(ChanCol::Tx, b"OFF"),
        Some(t) if t != rx => r.set(ChanCol::Tx, text_of(&mut nb, |o| o.mhz(t))),
        Some(_) => {}
    }
    if mode == Mode::Fm {
        r.set(ChanCol::TxTone, text_of(&mut nb, |o| o.sq(tx_sq)));
        r.set(ChanCol::RxTone, text_of(&mut nb, |o| o.sq(rx_sq)));
    } else if tx_sq != Sq::None || rx_sq != Sq::None {
        notes.add(Why::Dropped);
    }
    let skip = f[SKIP];
    if skip.eq_ignore_ascii_case(b"S") {
        r.set(ChanCol::Skip, b"Y");
    } else if skip.eq_ignore_ascii_case(b"P") {
        notes.add(Why::Dropped);
    } else if !skip.is_empty() {
        return Err(Why::Skip);
    }
    if mode == Mode::Dv {
        r.set(ChanCol::Dest, f[UR]);
        r.set(ChanCol::Rpt1, f[R1]);
        r.set(ChanCol::Rpt2, f[R2]);
    }
    Ok(r)
}

/// Add a CHIRP CSV to `book` (call [`Book::finish`] after the last
/// import).
pub fn import(text: &[u8], book: &mut Book, opts: &Options, rec: &mut Record, sink: &mut Sink) {
    let mut rs = Records::new(text, b',', false);
    let mut map: Option<[Option<usize>; 18]> = None;
    while let Some(r) = rs.next_into(rec) {
        let line = match r {
            Ok(l) => l,
            Err((l, why)) => {
                sink.put(File::Channels, l, why);
                if map.is_none() {
                    return;
                }
                continue;
            }
        };
        let Some(m) = &map else {
            let mut m = [None; 18];
            for (slot, h) in m.iter_mut().zip(HEADS.iter()) {
                *slot = find_col(rec, &[h], false);
            }
            if m[LOC] != Some(0) || m[FREQ].is_none() {
                sink.put(File::Channels, line, Why::Header);
                return;
            }
            map = Some(m);
            continue;
        };
        let mut f: [&[u8]; 18] = [&[]; 18];
        for (slot, col) in f.iter_mut().zip(m.iter()) {
            if let Some(c) = col {
                *slot = trim(rec.get(*c));
            }
        }
        let mut notes = Notes::default();
        match row_of(&f, book, &mut notes) {
            Ok(row) => {
                add_imported(book, &row, &notes, opts, File::Channels, line, sink);
            }
            Err(w) => sink.put(File::Channels, line, w),
        }
    }
}
