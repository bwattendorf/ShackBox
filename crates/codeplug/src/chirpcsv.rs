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

// ---------------------------------------------------------------- export

use crate::{Channel, Out, Target};

/// The CHIRP Mode name for a channel, or `None` for a mode CHIRP's generic
/// CSV cannot hold (the digital-voice network modes DMR, YSF, P25, NXDN,
/// M17): those channels are left out of a CHIRP export.
fn chirp_mode(c: &Channel) -> Option<&'static str> {
    Some(match c.mode {
        Mode::Fm if c.narrow => "NFM",
        Mode::Fm => "FM",
        Mode::Wfm => "WFM",
        Mode::Am => "AM",
        Mode::Usb => "USB",
        Mode::Lsb => "LSB",
        Mode::Cw => "CW",
        Mode::Rtty => "RTTY",
        Mode::Dv => "DV",
        _ => return None,
    })
}

fn tone_val(o: &mut Out, t: u16) {
    o.num(u32::from(t / 10));
    o.put(b".");
    o.num(u32::from(t % 10));
}

fn dcs_val(o: &mut Out, code: u16) {
    o.put(&[
        b'0' + ((code >> 6) & 7) as u8,
        b'0' + ((code >> 3) & 7) as u8,
        b'0' + (code & 7) as u8,
    ]);
}

fn sq_kind(s: Sq) -> u8 {
    match s {
        Sq::None => 0,
        Sq::Tone(_) => 1,
        Sq::Dcs { .. } => 2,
    }
}

fn pol(o: &mut Out, tx: Sq, rx: Sq) {
    let inv = |s: Sq| matches!(s, Sq::Dcs { inverted: true, .. });
    o.put(if inv(tx) { b"R" } else { b"N" });
    o.put(if inv(rx) { b"R" } else { b"N" });
}

/// The seven squelch columns for a channel's (tx, rx) squelch, in CHIRP's
/// order (Tone, rToneFreq, cToneFreq, DtcsCode, DtcsPolarity, RxDtcsCode,
/// CrossMode), each preceded by a comma. The mapping is the reverse of
/// [`squelch`], so a CHIRP export read back by [`import`] gives the same
/// squelch.
fn chirp_squelch(o: &mut Out, tx: Sq, rx: Sq) {
    // Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode
    let mut tone: &[u8] = b"";
    let mut rtone: Option<u16> = None;
    let mut ctone: Option<u16> = None;
    let mut dcode: Option<u16> = None;
    let mut dpol = false;
    let mut rxd: Option<u16> = None;
    let mut cross: &[u8] = b"";
    let dcode_of = |s: Sq| match s {
        Sq::Dcs { code, .. } => Some(code),
        _ => None,
    };
    let tone_of = |s: Sq| match s {
        Sq::Tone(t) => Some(t),
        _ => None,
    };
    match (sq_kind(tx), sq_kind(rx)) {
        (0, 0) => {}
        (1, 0) => {
            tone = b"Tone";
            rtone = tone_of(tx);
        }
        (1, 1) if tone_of(tx) == tone_of(rx) => {
            tone = b"TSQL";
            ctone = tone_of(tx);
        }
        (2, 2) if dcode_of(tx) == dcode_of(rx) => {
            tone = b"DTCS";
            dcode = dcode_of(tx);
            dpol = true;
        }
        (t, r) => {
            tone = b"Cross";
            let name: &[u8] = match (t, r) {
                (1, 1) => b"Tone->Tone",
                (1, 2) => b"Tone->DTCS",
                (2, 1) => b"DTCS->Tone",
                (2, 2) => b"DTCS->DTCS",
                (0, 1) => b"->Tone",
                (0, 2) => b"->DTCS",
                (2, 0) => b"DTCS->",
                _ => b"",
            };
            cross = name;
            if t == 1 {
                rtone = tone_of(tx);
            }
            if r == 1 {
                ctone = tone_of(rx);
            }
            if t == 2 {
                dcode = dcode_of(tx);
            }
            if r == 2 {
                rxd = dcode_of(rx);
            }
        }
    }
    let want_pol = matches!(tx, Sq::Dcs { .. }) || matches!(rx, Sq::Dcs { .. });
    o.put(b",");
    o.put(tone);
    o.put(b",");
    if let Some(t) = rtone {
        tone_val(o, t);
    }
    o.put(b",");
    if let Some(t) = ctone {
        tone_val(o, t);
    }
    o.put(b",");
    if let Some(c) = dcode {
        dcs_val(o, c);
    }
    o.put(b",");
    if want_pol || dpol {
        pol(o, tx, rx);
    }
    o.put(b",");
    if let Some(c) = rxd {
        dcs_val(o, c);
    }
    o.put(b",");
    o.put(cross);
}

/// CHIRP generic CSV header, the columns [`import`] reads.
pub const CHIRP_HEADS: [&str; 18] = [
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

/// Write the book's analog and D-STAR channels as a CHIRP generic CSV
/// (bytes written, or `None` if `out` is too small). The digital-voice
/// network channels (DMR, YSF, P25, NXDN, M17) have no CHIRP
/// representation and are left out; the columns are the ones [`import`]
/// reads, so a round trip through this crate keeps every analog/DV field.
pub fn write(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    for (i, h) in CHIRP_HEADS.iter().enumerate() {
        if i > 0 {
            o.put(b",");
        }
        o.put(h.as_bytes());
    }
    o.put(b"\r\n");
    for c in book.channels() {
        let Some(mode) = chirp_mode(c) else { continue };
        o.num(u32::from(c.ch));
        o.put(b",");
        o.field(c.name.as_bytes());
        o.put(b",");
        o.mhz(c.rx_hz);
        o.put(b",");
        // Duplex and Offset
        if c.tx_hz == 0 {
            o.put(b"off,");
        } else if c.tx_hz == c.rx_hz {
            o.put(b",");
        } else if c.tx_hz > c.rx_hz {
            o.put(b"+,");
            o.mhz(c.tx_hz - c.rx_hz);
        } else {
            o.put(b"-,");
            o.mhz(c.rx_hz - c.tx_hz);
        }
        // the seven squelch columns (each preceded by a comma)
        chirp_squelch(&mut o, c.tx_sq, c.rx_sq);
        o.put(b",");
        o.put(mode.as_bytes());
        o.put(b",");
        if c.skip {
            o.put(b"S");
        }
        o.put(b",");
        o.field(c.comment.as_bytes());
        o.put(b",");
        // URCALL / RPT1CALL / RPT2CALL (D-STAR only)
        if c.mode == Mode::Dv {
            match c.dest {
                Target::Call(t) => o.field(t.as_bytes()),
                Target::Dest(idx) => {
                    let n = book
                        .dests()
                        .get(idx as usize)
                        .map_or(&[][..], |d| d.name.as_bytes());
                    o.field(n);
                }
                _ => {}
            }
            o.put(b",");
            o.field(c.rpt1.as_bytes());
            o.put(b",");
            o.field(c.rpt2.as_bytes());
        } else {
            o.put(b",,");
        }
        o.put(b"\r\n");
    }
    o.done()
}

/// The longest CHIRP export line (CRLF included), for sizing buffers.
pub const CHIRP_LINE_MAX: usize = 160;
