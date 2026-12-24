//! OpenGD77 / Radioddity GD-77 CPS CSV exports (Channels.csv,
//! Contacts.csv, TG_Lists.csv, Zones.csv) into a book.
//!
//! Channels.csv's columns are from RepeaterBook's public-domain wiki page
//! "Import/Export Fields - OpenGD77": Channel Number, Channel Name, Channel
//! Type (Analogue, Digital), Rx Frequency, Tx Frequency, Bandwidth (kHz)
//! (12.5, 25), Colour Code, Timeslot, Contact, TG List, DMR ID, ..., RX
//! Tone, TX Tone ("67.0" or "D023N"), Squelch, Power, Rx Only, ..., Lat,
//! Long. Contacts.csv: name, ID, type (Group, Private, AllCall). TG_Lists
//! and Zones: a name, then member columns (contact or channel names). The
//! delimiter may be `;` (with decimal commas) where the PC's locale says
//! so. Channels take the lowest free numbers, in file order.

use crate::csv::Record;
use crate::directory::{add_imported, import_dests, name16, num_fix, rows, unset, Notes};
use crate::{text_of, trim, Book, ChanCol, ChanRow, File, Options, Sink, Why, NAME_LEN};

/// The export's files (any may be empty).
#[derive(Clone, Copy, Default)]
pub struct Files<'f> {
    pub channels: &'f [u8],
    pub contacts: &'f [u8],
    pub tg_lists: &'f [u8],
    pub zones: &'f [u8],
}

const CH_COLS: [&[&str]; 13] = [
    &["Channel Name"],
    &["Channel Type"],
    &["Rx Frequency"],
    &["Tx Frequency"],
    &["Bandwidth (kHz)", "Bandwidth"],
    &["Colour Code", "Color Code"],
    &["Timeslot"],
    &["Contact"],
    &["TG List"],
    &["RX Tone"],
    &["TX Tone"],
    &["Rx Only"],
    &["Lat"],
];

/// A name-then-members file (TG_Lists, Zones): each row's name and
/// members. The name column is the first whose header is one of `names`,
/// else the first that is not a row number; members are the columns whose
/// header starts with `member` (any case), else every column after the
/// name.
fn lists(
    text: &[u8],
    file: File,
    names: &[&str],
    member: &[u8],
    rec: &mut Record,
    sink: &mut Sink,
    mut each: impl FnMut(u32, &[u8], &Record, usize, &[bool; 256], &mut Sink),
) {
    let mut name_col: Option<usize> = None;
    let mut is_member = [false; 256];
    let delim = crate::csv::sniff_delim(text);
    let mut rs = crate::csv::Records::new(text, delim, false);
    let mut header = true;
    while let Some(r) = rs.next_into(rec) {
        let line = match r {
            Ok(l) => l,
            Err((l, w)) => {
                sink.put(file, l, w);
                continue;
            }
        };
        if header {
            header = false;
            name_col = crate::csv::find_col(rec, names, true).or_else(|| {
                (0..rec.len()).find(|&i| {
                    let h = rec.get(i);
                    !(h == b"#" || h.eq_ignore_ascii_case(b"No") || h.eq_ignore_ascii_case(b"No."))
                })
            });
            let nc = name_col.unwrap_or(0);
            let mut any = false;
            for i in 0..rec.len().min(256) {
                let h = rec.get(i);
                if i != nc
                    && h.len() >= member.len()
                    && h.get(..member.len())
                        .is_some_and(|p| p.eq_ignore_ascii_case(member))
                {
                    if let Some(m) = is_member.get_mut(i) {
                        *m = true;
                    }
                    any = true;
                }
            }
            if !any {
                for (i, m) in is_member.iter_mut().enumerate() {
                    *m = i > nc && i < rec.len();
                }
            }
            continue;
        }
        let nc = name_col.unwrap_or(0);
        let name = trim(rec.get(nc));
        let mut nb = [0u8; 40];
        let n = name.len().min(40);
        if let (Some(d), Some(src)) = (nb.get_mut(..n), name.get(..n)) {
            d.copy_from_slice(src);
        }
        each(line, nb.get(..n).unwrap_or(&[]), rec, nc, &is_member, sink);
    }
}

/// Add an OpenGD77 export to `book` (call [`Book::finish`] after the
/// last import).
pub fn import(files: &Files, book: &mut Book, opts: &Options, rec: &mut Record, sink: &mut Sink) {
    import_dests(files.contacts, book, rec, sink);
    lists(
        files.tg_lists,
        File::RxGroups,
        &["TG List Name", "Name", "TG List"],
        b"Contact",
        rec,
        sink,
        |line, name, r, _, is_m, s| {
            let (gname, cut) = name16(name);
            if cut {
                s.put(File::RxGroups, line, Why::NameCut);
            }
            for i in 0..r.len() {
                if !is_m.get(i).copied().unwrap_or(false) {
                    continue;
                }
                let m = unset(r.get(i));
                if m.is_empty() {
                    continue;
                }
                let (mn, _) = name16(m);
                match book.add_group_member(gname.as_bytes(), mn.as_bytes()) {
                    Ok(_) => s.sum.group_members += 1,
                    Err(w) => s.put(File::RxGroups, line, w),
                }
            }
        },
    );
    let mut next = 1u16;
    let delim = crate::csv::sniff_delim(files.channels);
    rows(
        files.channels,
        File::Channels,
        &CH_COLS,
        &[1, 2],
        rec,
        sink,
        |line, f, r, s| {
            let mut row = ChanRow::default();
            let mut notes = Notes::default();
            let Some(ch) = book.free_ch(next) else {
                s.put(File::Channels, line, Why::Full);
                return;
            };
            next = ch + 1;
            let mut nb = [0u8; 24];
            row.set(ChanCol::Ch, text_of(&mut [0u8; 10], |o| o.num(ch.into())));
            if row.set_cut(ChanCol::Name, f[0], NAME_LEN) {
                notes.add(Why::NameCut);
            }
            let fix = |s: &[u8], b: &mut [u8; 24]| -> usize {
                let v = if delim == b';' {
                    num_fix(s, b)
                } else {
                    trim(s)
                };
                let n = v.len().min(24);
                let mut t = [0u8; 24];
                if let (Some(d), Some(src)) = (t.get_mut(..n), v.get(..n)) {
                    d.copy_from_slice(src);
                }
                *b = t;
                n
            };
            let n = fix(f[2], &mut nb);
            row.set(ChanCol::Rx, nb.get(..n).unwrap_or(&[]));
            if crate::parse_yes(trim(f[11])) == Some(true) {
                row.set(ChanCol::Tx, b"OFF");
            } else {
                let n = fix(f[3], &mut nb);
                row.set(ChanCol::Tx, nb.get(..n).unwrap_or(&[]));
            }
            let digital = trim(f[1]).eq_ignore_ascii_case(b"Digital");
            if digital {
                row.set(ChanCol::Mode, b"DMR");
                let cc = unset(f[5]);
                let ts = unset(f[6]);
                let mut cb = [0u8; 24];
                let code = text_of(&mut cb, |o| {
                    o.put(if cc.is_empty() { b"1" } else { cc });
                    o.put(b"/");
                    o.put(if ts.is_empty() { b"1" } else { ts });
                });
                row.set(ChanCol::Code, code);
                let c = unset(f[7]);
                if !c.is_empty() {
                    let (cn, _) = name16(c);
                    if book.dest_index(cn.as_bytes()).is_some() {
                        row.set(ChanCol::Dest, cn.as_bytes());
                    } else {
                        notes.add(Why::DestDropped);
                    }
                }
                let g = unset(f[8]);
                if !g.is_empty() {
                    let (gn, _) = name16(g);
                    if book.group_index(gn.as_bytes()).is_some() {
                        row.set(ChanCol::RxGroup, gn.as_bytes());
                    } else {
                        notes.add(Why::Dropped);
                    }
                }
            } else {
                let narrow = trim(f[4]).starts_with(b"12.5") || trim(f[4]).starts_with(b"12,5");
                row.set(ChanCol::Mode, if narrow { b"NFM" } else { b"FM" });
                let n = fix(unset(f[10]), &mut nb);
                row.set(ChanCol::TxTone, tone_text(unset(f[10]), &nb, n));
                let n = fix(unset(f[9]), &mut nb);
                row.set(ChanCol::RxTone, tone_text(unset(f[9]), &nb, n));
            }
            // Lat and the Long column after it
            let lat = unset(f[12]);
            let lon_col = crate::csv::find_col(r, &["Long", "Lon", "Longitude"], true);
            let lon = lon_col.map_or(&[][..], |c| unset(r.get(c)));
            let mut lb = [0u8; 24];
            let mut ob = [0u8; 24];
            let ln = fix(lat, &mut lb);
            let on = fix(lon, &mut ob);
            let la = lb.get(..ln).unwrap_or(&[]);
            let lo = ob.get(..on).unwrap_or(&[]);
            let zero = |v: &[u8]| crate::parse_deg(v) == Some(0);
            if !la.is_empty() && !lo.is_empty() && !(zero(la) && zero(lo)) {
                row.set(ChanCol::Lat, la);
                row.set(ChanCol::Lon, lo);
            }
            add_imported(book, &row, &notes, opts, File::Channels, line, s);
        },
    );
    book.sort_channels();
    lists(
        files.zones,
        File::Zones,
        &["Zone Name", "Name"],
        b"Channel",
        rec,
        sink,
        |line, name, r, _, is_m, s| {
            let (zname, cut) = name16(name);
            if cut {
                s.put(File::Zones, line, Why::NameCut);
            }
            for i in 0..r.len() {
                if !is_m.get(i).copied().unwrap_or(false) {
                    continue;
                }
                let m = unset(r.get(i));
                if m.is_empty() {
                    continue;
                }
                let (mn, _) = name16(m);
                let res = match book.channel_named(mn.as_bytes(), 0).map(|c| c.ch) {
                    Some(ch) => {
                        let mut b = [0u8; 10];
                        let t = text_of(&mut b, |o| o.num(ch.into()));
                        book.add_zone_member(zname.as_bytes(), t)
                    }
                    None => Err(Why::ZoneChannel),
                };
                match res {
                    Ok(_) => s.sum.zone_members += 1,
                    Err(w) => s.put(File::Zones, line, w),
                }
            }
        },
    );
}

/// A tone as GD-77 writes it: a DCS code is kept as written ("D023N"), a
/// CTCSS tone with its decimal point fixed.
fn tone_text<'b>(raw: &'b [u8], fixed: &'b [u8; 24], n: usize) -> &'b [u8] {
    if raw.first().is_some_and(|c| c.eq_ignore_ascii_case(&b'D')) {
        raw
    } else {
        fixed.get(..n).unwrap_or(&[])
    }
}
