//! Icom's memory-channel CSV (CS-705, and the IC-705's own SD-card export:
//! `IC-705\Csv\MemoryCh\*.csv`) into a book.
//!
//! This is the *memory channel* file, not the D-STAR repeater list that
//! [`crate::icom`] reads. Its columns are those a real IC-705 memory export
//! writes, learned from a public sample file and the IC-705 Advanced Manual
//! (docs/PROVENANCE.md): Group No, Group Name, CH No, Name, SEL, Frequency,
//! Dup, Offset, Mode, DATA, Filter, TONE (the tone-squelch type), Repeater
//! Tone, TSQL Frequency, DTCS Code, DTCS Polarity, DV SQL, DV CSQL Code,
//! Your Call Sign, RPT1 Call Sign, RPT2 Call Sign, Split, and the same set
//! again with a `(2)` suffix for a split channel's second frequency. The
//! file some installs write uses `;` with a decimal comma and `88,5Hz`
//! style tones; both are handled.
//!
//! Each row becomes one channel, numbered from the first free number in
//! file order (the Icom CH No is group-relative, so it is not used). FM
//! channels keep their CTCSS/DTCS squelch; DV channels keep UR / RPT1 /
//! RPT2. A split channel (`Split` = ON) transmits on `Frequency(2)`; its
//! own `(2)` tone settings are not kept (noted). Each channel joins a zone
//! named after its group. The SEL, DATA, Filter and DV SQL fields are not
//! kept.

use crate::csv::Record;
use crate::directory::{add_imported, name16, num_fix, rows, unset, Notes};
use crate::{
    text_of, trim, Book, ChanCol, ChanRow, Channel, File, Mode, Options, Out, Sink, Sq, Why,
    NAME_LEN,
};

const GN: usize = 0;
const GNAME: usize = 1;
const NAME: usize = 2;
const FREQ: usize = 3;
const DUP: usize = 4;
const OFF: usize = 5;
const MODE: usize = 6;
const TMODE: usize = 7;
const RTONE: usize = 8;
const TSQL: usize = 9;
const DCODE: usize = 10;
const DPOL: usize = 11;
const UR: usize = 12;
const R1: usize = 13;
const R2: usize = 14;
const SPLIT: usize = 15;
const FREQ2: usize = 16;
const N: usize = 17;

const COLS: [&[&str]; N] = [
    &["Group No", "Group Number", "Group"],
    &["Group Name"],
    &["Name"],
    &["Frequency"],
    &["Dup", "Duplex"],
    &["Offset", "Offset Freq", "Offset Frequency"],
    &["Mode"],
    &["TONE"],
    &["Repeater Tone"],
    &["TSQL Frequency", "TSQL"],
    &["DTCS Code"],
    &["DTCS Polarity"],
    &["Your Call Sign", "UR Call Sign", "URCALL"],
    &["RPT1 Call Sign", "RPT1CALL"],
    &["RPT2 Call Sign", "RPT2CALL"],
    &["Split"],
    &["Frequency(2)"],
];

/// MODE token as our MODE text, written into `buf`: Icom's narrow
/// "FM-N"/"FMN" become "NFM", an empty token becomes "FM" (CHIRP's and the
/// manual's default), and anything else is copied through for
/// [`crate::parse_mode`] to judge.
fn mode_text<'b>(s: &[u8], buf: &'b mut [u8; 8]) -> &'b [u8] {
    let s = trim(s);
    let write = |buf: &'b mut [u8; 8], src: &[u8]| -> &'b [u8] {
        let mut n = 0;
        for &c in src {
            if let Some(slot) = buf.get_mut(n) {
                *slot = c;
                n += 1;
            }
        }
        buf.get(..n).unwrap_or(&[])
    };
    if s.is_empty() {
        return write(buf, b"FM");
    }
    let narrow = {
        let mut up = [0u8; 8];
        let mut n = 0;
        for &c in s {
            if let Some(slot) = up.get_mut(n) {
                *slot = c.to_ascii_uppercase();
                n += 1;
            }
        }
        let u = up.get(..n).unwrap_or(&[]);
        u == b"FM-N" || u == b"FMN"
    };
    if narrow {
        write(buf, b"NFM")
    } else {
        write(buf, s)
    }
}

/// DTCS polarity ("BOTH N", "BOTH R", "TN-RN", "TN-RR", ...) as
/// (tx inverted, rx inverted). An unknown value is both-normal.
fn dtcs_pol(s: &[u8]) -> (bool, bool) {
    let s = trim(s);
    if s.eq_ignore_ascii_case(b"BOTH R") {
        return (true, true);
    }
    if s.eq_ignore_ascii_case(b"BOTH N") || !s.contains(&b'-') {
        return (false, false);
    }
    let mut parts = s.split(|&c| c == b'-');
    let left = parts.next().unwrap_or(&[]);
    let right = parts.next().unwrap_or(&[]);
    let inv = |p: &[u8]| matches!(p.get(1), Some(b'R') | Some(b'r'));
    (inv(left), inv(right))
}

/// Write the squelch text for a DTCS code and polarity into a channel row
/// column (empty if the code is bad).
fn set_dtcs(row: &mut ChanRow, col: ChanCol, code: &[u8], inv: bool) {
    let mut cb = [0u8; 24];
    let c = num_fix(code, &mut cb);
    if c.is_empty() {
        return;
    }
    row.set(
        col,
        text_of(&mut [0u8; 8], |o| {
            o.put(b"D");
            o.put(c);
            o.put(if inv { b"I" } else { b"N" });
        }),
    );
}

/// Add an Icom memory-channel CSV to `book` (merging channels it already
/// holds); call [`Book::finish`] after the last import.
pub fn import(text: &[u8], book: &mut Book, opts: &Options, rec: &mut Record, sink: &mut Sink) {
    let mut next = 1u16;
    rows(
        text,
        File::Channels,
        &COLS,
        &[FREQ],
        rec,
        sink,
        |line, f, _, s| {
            let mut row = ChanRow::default();
            let mut notes = Notes::default();
            let Some(ch) = book.free_ch(next) else {
                s.put(File::Channels, line, Why::Full);
                return;
            };
            next = ch + 1;
            row.set(ChanCol::Ch, text_of(&mut [0u8; 10], |o| o.num(ch.into())));
            if row.set_cut(ChanCol::Name, f[NAME], NAME_LEN) {
                notes.add(Why::NameCut);
            }
            let mut mb = [0u8; 8];
            let mt = mode_text(f[MODE], &mut mb);
            row.set(ChanCol::Mode, mt);
            let dv = mt.eq_ignore_ascii_case(b"DV");
            let fm = mt.eq_ignore_ascii_case(b"FM") || mt.eq_ignore_ascii_case(b"NFM");

            // receive frequency
            let mut fb = [0u8; 24];
            let rx_t = num_fix(f[FREQ], &mut fb);
            let rx = chirp::parse_mhz(rx_t).unwrap_or(0);
            row.set(ChanCol::Rx, rx_t);

            // transmit frequency from Dup/Offset, or Split's second freq
            let split = unset(f[SPLIT]).eq_ignore_ascii_case(b"ON");
            let dup = trim(f[DUP]);
            let mut ob = [0u8; 24];
            let off = chirp::parse_mhz(num_fix(f[OFF], &mut ob)).unwrap_or(0);
            if split {
                let mut sb = [0u8; 24];
                let tx2 = num_fix(f[FREQ2], &mut sb);
                let t = chirp::parse_mhz(tx2).unwrap_or(0);
                if t != 0 && t != rx {
                    row.set(ChanCol::Tx, tx2);
                } else if t == 0 {
                    row.set(ChanCol::Tx, b"?");
                }
            } else {
                let tx = if dup.eq_ignore_ascii_case(b"DUP+") || dup == b"+" {
                    rx.checked_add(off)
                } else if dup.eq_ignore_ascii_case(b"DUP-") || dup == b"-" {
                    rx.checked_sub(off).filter(|&t| t != 0)
                } else {
                    Some(rx)
                };
                match tx {
                    Some(t) if t != rx => {
                        row.set(ChanCol::Tx, text_of(&mut [0u8; 16], |o| o.mhz(t)));
                    }
                    Some(_) => {}
                    None => row.set(ChanCol::Tx, b"?"),
                }
            }

            if fm {
                let tmode = trim(f[TMODE]);
                let mut tb = [0u8; 24];
                if tmode.eq_ignore_ascii_case(b"TONE") {
                    row.set(ChanCol::TxTone, num_fix(f[RTONE], &mut tb));
                } else if tmode.eq_ignore_ascii_case(b"TSQL") {
                    let mut rb = [0u8; 24];
                    let t = num_fix(f[TSQL], &mut tb);
                    let r = num_fix(f[TSQL], &mut rb);
                    row.set(ChanCol::TxTone, t);
                    row.set(ChanCol::RxTone, r);
                } else if tmode.eq_ignore_ascii_case(b"DTCS") {
                    let (ti, ri) = dtcs_pol(f[DPOL]);
                    set_dtcs(&mut row, ChanCol::TxTone, f[DCODE], ti);
                    set_dtcs(&mut row, ChanCol::RxTone, f[DCODE], ri);
                } else if !tmode.is_empty() && !tmode.eq_ignore_ascii_case(b"OFF") {
                    notes.add(Why::Dropped);
                }
            } else if dv {
                row.set(ChanCol::Dest, trim(f[UR]));
                row.set(ChanCol::Rpt1, trim(f[R1]));
                row.set(ChanCol::Rpt2, trim(f[R2]));
            }
            if split {
                notes.add(Why::Dropped);
            }

            if let Some(ch) = add_imported(book, &row, &notes, opts, File::Channels, line, s) {
                let mut zb = [0u8; 24];
                let gname = trim(f[GNAME]);
                let zn = if gname.is_empty() {
                    text_of(&mut zb, |o| {
                        o.put(b"GROUP ");
                        o.put(trim(f[GN]));
                    })
                } else {
                    gname
                };
                let (z, _) = name16(zn);
                if !z.is_empty() {
                    let mut b = [0u8; 10];
                    let t = text_of(&mut b, |o| o.num(ch.into()));
                    match book.add_zone_member(z.as_bytes(), t) {
                        Ok(_) => s.sum.zone_members += 1,
                        Err(w) => s.put(File::Zones, line, w),
                    }
                }
            }
        },
    );
}

// ------------------------------------------------------------------ export

/// The first-block columns of the memory-channel CSV we write, in the
/// order and with the names a real IC-705 memory export uses (the second,
/// `(2)`, split block is not written: a split is kept as a repeater
/// `Dup`/`Offset` instead, see [`write`]). Matched by [`import`]'s aliases
/// (docs/PROVENANCE.md).
pub const MEM_HEADS: [&str; 23] = [
    "Group No",
    "Group Name",
    "CH No",
    "Name",
    "SEL",
    "Frequency",
    "Dup",
    "Offset",
    "Mode",
    "DATA",
    "Filter",
    "TONE",
    "Repeater Tone",
    "TSQL Frequency",
    "DTCS Code",
    "DTCS Polarity",
    "DV SQL",
    "DV CSQL Code",
    "Your Call Sign",
    "RPT1 Call Sign",
    "RPT2 Call Sign",
    "Split",
    "Frequency(2)",
];

/// Is a channel one an Icom memory file can hold (an analog voice/CW/RTTY
/// mode, FM broadcast, or D-STAR)? The digital-voice network modes (DMR,
/// YSF, P25, NXDN, M17) are left out, reported by [`crate::export::report`].
/// This is the same set CHIRP holds, so the two exports leave out the same
/// channels.
fn mem_channel(c: &Channel) -> bool {
    matches!(
        c.mode,
        Mode::Fm | Mode::Wfm | Mode::Am | Mode::Usb | Mode::Lsb | Mode::Cw | Mode::Rtty | Mode::Dv
    )
}

/// The MODE token for a channel: "FM"/"FM-N" for FM, else the plain mode
/// name ("AM", "USB", "WFM", "DV", ...).
fn mem_mode(c: &Channel) -> &'static [u8] {
    match c.mode {
        Mode::Fm => {
            if c.narrow {
                b"FM-N"
            } else {
                b"FM"
            }
        }
        m => m.name().as_bytes(),
    }
}

/// Write a DCS code as three octal-style digits ("023", "754"), the form
/// the DTCS Code column uses.
fn dcs_digits(o: &mut Out, code: u16) {
    o.put(&[
        b'0' + ((code >> 6) & 7) as u8,
        b'0' + ((code >> 3) & 7) as u8,
        b'0' + (code & 7) as u8,
    ]);
}

/// Write an Icom memory-channel CSV (CS-705 / the IC-705's own
/// `Csv\MemoryCh` export). Each analog FM/NFM/AM/SSB/CW/RTTY/WFM and
/// D-STAR channel becomes one row, numbered in book order; its group is
/// the first zone that holds it.
///
/// What is kept and what is not:
/// - FM/NFM keeps a CTCSS tone (TONE / TSQL) or a DCS code (DTCS Code and
///   Polarity); a DCS channel whose transmit and receive codes differ
///   keeps the transmit code only (reported by [`crate::export::report`]).
/// - A repeater shift is written as `Dup` DUP+/DUP- with `Offset`; the
///   `Split` second block is not used.
/// - A receive-only channel (TX OFF) is written as simplex (the memory
///   format has no transmit-off mark), reported.
/// - D-STAR keeps Your Call Sign / RPT1 / RPT2; a reflector link is not a
///   memory field, so Your Call Sign is CQCQCQ and the link is reported.
///
/// This round-trips through this crate's own [`import`] with no refusals;
/// it is **not** verified against a real CS-705 or an IC-705. Bytes
/// written, or `None` if `out` is too small. The delimiter is a comma with
/// a `.` decimal; some installs use `;` with a decimal comma, which
/// [`import`] also reads.
pub fn write(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    for (i, h) in MEM_HEADS.iter().enumerate() {
        if i > 0 {
            o.put(b",");
        }
        o.put(h.as_bytes());
    }
    o.put(b"\r\n");
    for c in book.channels() {
        if !mem_channel(c) {
            continue;
        }
        let dv = c.mode == Mode::Dv;
        // Group No, Group Name (the first zone that holds the channel)
        match crate::icom::zone_of(book, c.ch) {
            Some((no, name)) => {
                o.num(no);
                o.put(b",");
                o.field(name);
            }
            None => o.put(b","),
        }
        o.put(b",");
        // CH No
        o.num(c.ch.into());
        o.put(b",");
        // Name
        o.field(c.name.as_bytes());
        // SEL, (empty), ...
        o.put(b",OFF,");
        // Frequency
        o.mhz(c.rx_hz);
        o.put(b",");
        // Dup, Offset (a repeater shift; a receive-only channel is simplex)
        if c.tx_hz != 0 && c.tx_hz > c.rx_hz {
            o.put(b"DUP+,");
            o.mhz(c.tx_hz - c.rx_hz);
        } else if c.tx_hz != 0 && c.tx_hz < c.rx_hz {
            o.put(b"DUP-,");
            o.mhz(c.rx_hz - c.tx_hz);
        } else {
            o.put(b"OFF,");
        }
        o.put(b",");
        // Mode, DATA, Filter
        o.put(mem_mode(c));
        o.put(b",OFF,1,");
        // TONE, Repeater Tone, TSQL Frequency, DTCS Code, DTCS Polarity
        if !dv {
            let tone = |s: Sq| matches!(s, Sq::Tone(_));
            let dcs = |s: Sq| matches!(s, Sq::Dcs { .. });
            if tone(c.tx_sq) && c.tx_sq == c.rx_sq {
                o.put(b"TSQL,");
                o.sq(c.tx_sq);
                o.put(b",");
                o.sq(c.tx_sq);
                o.put(b",,"); // no DTCS code / polarity
            } else if tone(c.tx_sq) {
                o.put(b"TONE,");
                o.sq(c.tx_sq);
                o.put(b",,,,"); // Repeater Tone only
            } else if dcs(c.tx_sq) || dcs(c.rx_sq) {
                // DTCS: one shared code (the transmit code when present);
                // polarity from the transmit/receive inversions.
                let (tcode, ti) = match c.tx_sq {
                    Sq::Dcs { code, inverted } => (Some(code), inverted),
                    _ => (None, false),
                };
                let (rcode, ri) = match c.rx_sq {
                    Sq::Dcs { code, inverted } => (Some(code), inverted),
                    _ => (None, false),
                };
                let code = tcode.or(rcode).unwrap_or(0);
                o.put(b"DTCS,,,"); // Repeater Tone / TSQL Frequency empty
                dcs_digits(&mut o, code);
                o.put(b",");
                if ti == ri {
                    o.put(if ti { b"BOTH R" } else { b"BOTH N" });
                } else {
                    o.put(b"T");
                    o.put(if ti { b"R" } else { b"N" });
                    o.put(b"-R");
                    o.put(if ri { b"R" } else { b"N" });
                }
                o.put(b",");
            } else {
                o.put(b"OFF,,,,,");
            }
        } else {
            o.put(b"OFF,,,,,");
        }
        // DV SQL, DV CSQL Code
        o.put(b",,");
        // Your Call Sign, RPT1 Call Sign, RPT2 Call Sign
        if dv {
            // A plain memory UR is CQCQCQ: a reflector link is not a memory
            // field (reported by export::report). RPT1/RPT2 are kept.
            o.put(b"CQCQCQ,");
            o.field(c.rpt1.as_bytes());
            o.put(b",");
            o.field(c.rpt2.as_bytes());
        } else {
            o.put(b",,");
        }
        // Split, Frequency(2)
        o.put(b",OFF,");
        o.put(b"\r\n");
    }
    o.done()
}
