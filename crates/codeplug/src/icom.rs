//! Icom's D-STAR repeater list CSV (CS-705, CS-9700, CS-52 and the like;
//! RepeaterBook's "Repeater Group List" export) into a book.
//!
//! The fields are those the IC-705 Advanced Manual lists for a repeater
//! list entry (type, name, sub name, call sign, gateway call sign, group,
//! USE (FROM), frequency, duplex, offset, tone, repeater tone, position,
//! latitude, longitude, UTC offset); the exact header spelling is not
//! published, so each column is matched by those names and the usual
//! variants (docs/PROVENANCE.md). Each row becomes a channel (numbered from
//! the first free number, in file order) at the site named by the
//! repeater's call: DV (D-STAR, RPT1 the repeater, RPT2 the gateway, UR
//! CQCQCQ) or FM (with its tone); it joins a zone named after its group.
//! The UTC offset is not kept.

use crate::csv::Record;
use crate::directory::{add_imported, name16, num_fix, rows, unset, Notes};
use crate::{
    text_of, trim, Book, ChanCol, ChanRow, File, Options, Sink, Why, COMMENT_LEN, NAME_LEN,
};

const COLS: [&[&str]; 15] = [
    &["Group No", "Group Number", "Group"],
    &["Group Name"],
    &["Name"],
    &["Sub Name"],
    &[
        "Repeater Call Sign",
        "Call Sign",
        "Callsign",
        "Repeater Callsign",
    ],
    &["Gateway Call Sign", "GW Call Sign", "Gateway Callsign"],
    &["Frequency"],
    &["Dup", "Duplex"],
    &["Offset", "Offset Freq", "Offset Frequency"],
    &["Mode", "Type"],
    &["TONE"],
    &["Repeater Tone"],
    &["USE (FROM)", "RPT1USE", "USE"],
    &["Latitude", "Lat"],
    &["Longitude", "Lon", "Long"],
];

/// A D-STAR call as an 8-character field: "Q1ABC B" or "Q1ABC  B" both
/// become "Q1ABC  B" (the call padded to 7, the port letter last). The
/// length, or 9 for one that cannot be a call field.
fn norm_call(s: &[u8], out: &mut [u8; 8]) -> usize {
    let s = trim(s);
    match s.iter().rposition(|&c| c == b' ') {
        Some(sp) if s.len() - sp == 2 => {
            let base = trim(s.get(..sp).unwrap_or(&[]));
            if base.len() > 7 {
                return 9;
            }
            *out = [b' '; 8];
            if let Some(d) = out.get_mut(..base.len()) {
                d.copy_from_slice(base);
            }
            out[7] = s.get(sp + 1).copied().unwrap_or(b' ');
            8
        }
        _ => {
            if s.len() > 8 {
                return 9;
            }
            if let (Some(d), Some(src)) = (out.get_mut(..s.len()), s.get(..s.len())) {
                d.copy_from_slice(src);
            }
            s.len()
        }
    }
}

/// Import an Icom repeater list, adding to `book` (merging channels it
/// already holds); call [`Book::finish`] after the last import.
pub fn import(text: &[u8], book: &mut Book, opts: &Options, rec: &mut Record, sink: &mut Sink) {
    let mut next = 1u16;
    rows(
        text,
        File::Channels,
        &COLS,
        &[2, 6],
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
            if row.set_cut(ChanCol::Name, f[2], NAME_LEN) {
                notes.add(Why::NameCut);
            }
            if row.set_cut(ChanCol::Comment, f[3], COMMENT_LEN) {
                notes.add(Why::NameCut);
            }
            let mut fb = [0u8; 24];
            let rx_t = num_fix(f[6], &mut fb);
            let rx = chirp::parse_mhz(rx_t).unwrap_or(0);
            row.set(ChanCol::Rx, rx_t);
            let dup = trim(f[7]);
            let mut ob = [0u8; 24];
            let off = chirp::parse_mhz(num_fix(f[8], &mut ob)).unwrap_or(0);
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
            let ty = trim(f[9]);
            let has = |w: &[u8]| ty.windows(w.len()).any(|x| x.eq_ignore_ascii_case(w));
            let fm = has(b"FM") && !has(b"DV");
            let mut c1 = [0u8; 8];
            let n1 = norm_call(f[4], &mut c1);
            // the site: the repeater's call without its port letter
            let site = trim(match n1 {
                8 => c1.get(..7).unwrap_or(&[]),
                0..=7 => c1.get(..n1).unwrap_or(&[]),
                _ => &[],
            });
            row.set(ChanCol::Site, site);
            if fm {
                let narrow = has(b"FM-N") || has(b"FMN") || has(b"NFM");
                row.set(ChanCol::Mode, if narrow { b"NFM" } else { b"FM" });
                let tone = trim(f[10]);
                let mut tb = [0u8; 24];
                let t = num_fix(f[11], &mut tb);
                if tone.eq_ignore_ascii_case(b"TONE") {
                    row.set(ChanCol::TxTone, t);
                } else if tone.eq_ignore_ascii_case(b"TSQL") {
                    row.set(ChanCol::TxTone, t);
                    row.set(ChanCol::RxTone, t);
                }
            } else {
                row.set(ChanCol::Mode, b"DV");
                if n1 > 0 {
                    let mut c2 = [0u8; 8];
                    let n2 = norm_call(f[5], &mut c2);
                    row.set(
                        ChanCol::Rpt1,
                        if n1 > 8 {
                            b"?"
                        } else {
                            c1.get(..n1).unwrap_or(&[])
                        },
                    );
                    row.set(
                        ChanCol::Rpt2,
                        if n2 > 8 {
                            b"?"
                        } else {
                            c2.get(..n2).unwrap_or(&[])
                        },
                    );
                }
                row.set(ChanCol::Dest, b"CQCQCQ");
            }
            if unset(f[12]).eq_ignore_ascii_case(b"NO") {
                row.set(ChanCol::Skip, b"Y");
            }
            let mut lb = [0u8; 24];
            let mut gb = [0u8; 24];
            let la = num_fix(unset(f[13]), &mut lb);
            let lo = num_fix(unset(f[14]), &mut gb);
            let zero = |v: &[u8]| crate::parse_deg(v) == Some(0);
            if !la.is_empty() && !lo.is_empty() && !(zero(la) && zero(lo)) {
                row.set(ChanCol::Lat, la);
                row.set(ChanCol::Lon, lo);
            }
            if let Some(ch) = add_imported(book, &row, &notes, opts, File::Channels, line, s) {
                let mut zb = [0u8; 24];
                let gname = trim(f[1]);
                let zn = if gname.is_empty() {
                    text_of(&mut zb, |o| {
                        o.put(b"GROUP ");
                        o.put(trim(f[0]));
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
