//! Shared pieces of the importers, and two importers that many programs'
//! files fit:
//!
//! - [`import_people`]: a callsign database into PEOPLE: our PEOPLE.CSV,
//!   RadioID.net's DMR or NXDN user CSV (RADIO_ID, CALLSIGN, FIRST_NAME,
//!   LAST_NAME, CITY, STATE, COUNTRY), AnyTone's DigitalContactList (Radio
//!   ID, Callsign, Name, City, State, Country). Rows join on callsign, so a
//!   DMR list and an NXDN list make one station with both IDs. Nothing is
//!   fetched: the user drops in a file they downloaded.
//! - [`import_dests`]: a talk-group / contact list into DESTINATIONS (DMR):
//!   AnyTone's TalkGroups.CSV (Radio ID, Name, Call Type), OpenGD77's
//!   Contacts.csv (Name or Contact Name, ID, Type or ID Type), TYT/Retevis
//!   contacts (Name, Call_ID, Call_Type).
//!
//! Headers are matched by name, any case, blanks and punctuation ignored,
//! with each program's aliases; unknown columns are ignored; the delimiter
//! (`,` `;` tab) is found from the header line.

use crate::csv::{find_col, sniff_delim, Record, Records};
use crate::{trim, Book, DestCol, DestRow, File, Sink, Text, Why, NAME_LEN};

/// Values programs write for "not set".
pub fn unset(s: &[u8]) -> &[u8] {
    let s = trim(s);
    if [&b"None"[..], b"Off", b"-", b"N/A"]
        .iter()
        .any(|u| s.eq_ignore_ascii_case(u))
    {
        &[]
    } else {
        s
    }
}

/// Run `each` for every data row of an import file: the header is matched
/// against `cols` (aliases for each wanted column, loose); `need` must all
/// be found or the file is refused with [`Why::Header`]. The fields come in
/// `cols`' order (empty when missing); the record itself is passed too.
pub(crate) fn rows<const N: usize>(
    text: &[u8],
    file: File,
    cols: &[&[&str]; N],
    need: &[usize],
    rec: &mut Record,
    sink: &mut Sink,
    mut each: impl FnMut(u32, &[&[u8]; N], &Record, &mut Sink),
) -> u8 {
    let delim = sniff_delim(text);
    let mut rs = Records::new(text, delim, false);
    let mut map: Option<[Option<usize>; N]> = None;
    while let Some(r) = rs.next_into(rec) {
        let line = match r {
            Ok(l) => l,
            Err((l, why)) => {
                sink.put(file, l, why);
                if map.is_none() {
                    return delim;
                }
                continue;
            }
        };
        match &map {
            None => {
                let mut m = [None; N];
                for (slot, names) in m.iter_mut().zip(cols.iter()) {
                    *slot = find_col(rec, names, true);
                }
                if need.iter().any(|&i| m.get(i).copied().flatten().is_none()) {
                    sink.put(file, line, Why::Header);
                    return delim;
                }
                map = Some(m);
            }
            Some(m) => {
                let mut f: [&[u8]; N] = [&[]; N];
                for (slot, col) in f.iter_mut().zip(m.iter()) {
                    if let Some(c) = col {
                        *slot = rec.get(*c);
                    }
                }
                each(line, &f, rec, sink);
            }
        }
    }
    delim
}

/// A number written with a decimal comma (`;`-separated files) made a
/// decimal point; anything after the number ("MHz", "Hz") dropped.
pub fn num_fix<'b>(s: &[u8], buf: &'b mut [u8; 24]) -> &'b [u8] {
    let s = trim(s);
    let mut n = 0;
    for &c in s {
        let c = if c == b',' { b'.' } else { c };
        if !(c.is_ascii_digit() || c == b'.' || c == b'-' || c == b'+') {
            break;
        }
        match buf.get_mut(n) {
            Some(slot) => *slot = c,
            None => break,
        }
        n += 1;
    }
    buf.get(..n).unwrap_or(&[])
}

/// A name cut to 16 for a contact, zone or channel (true if it changed).
pub fn name16(s: &[u8]) -> (Text<NAME_LEN>, bool) {
    Text::<NAME_LEN>::cut(s)
}

const U_ID: &[&str] = &["RADIO_ID", "Radio ID", "DMR ID", "DMRID", "DMR_ID", "ID"];
const U_NXDN: &[&str] = &["NXDN_ID", "NXDN ID"];
const U_P25: &[&str] = &["P25_ID", "P25 ID"];
const U_CALL: &[&str] = &["CALL", "CALLSIGN", "Call Sign"];
const U_NAME: &[&str] = &["NAME", "Full Name"];
const U_FIRST: &[&str] = &["FIRST_NAME", "First Name", "FNAME"];
const U_LAST: &[&str] = &["LAST_NAME", "Last Name", "SURNAME"];
const U_CITY: &[&str] = &["CITY"];
const U_STATE: &[&str] = &["STATE", "Province"];
const U_COUNTRY: &[&str] = &["COUNTRY"];

/// Which ID a people file's plain ID column (RADIO_ID, ID) holds.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum IdIs {
    Dmr,
    Nxdn,
}

/// A callsign database into the book's people (rows merge by callsign in
/// [`Book::finish`]).
pub fn import_people(text: &[u8], ids: IdIs, book: &mut Book, rec: &mut Record, sink: &mut Sink) {
    let cols: [&[&str]; 10] = [
        U_ID, U_CALL, U_NAME, U_FIRST, U_LAST, U_CITY, U_STATE, U_COUNTRY, U_NXDN, U_P25,
    ];
    rows(
        text,
        File::People,
        &cols,
        &[1],
        rec,
        sink,
        |line, f, _, s| {
            let mut nb = [0u8; 48];
            let name: &[u8] = if !f[2].is_empty() {
                f[2]
            } else {
                let first = trim(f[3]);
                let last = trim(f[4]);
                let mut n = 0;
                let gap: &[u8] = if first.is_empty() || last.is_empty() {
                    b""
                } else {
                    b" "
                };
                for &c in first.iter().chain(gap.iter()).chain(last.iter()) {
                    if let Some(slot) = nb.get_mut(n) {
                        *slot = c;
                        n += 1;
                    }
                }
                nb.get(..n).unwrap_or(&[])
            };
            let (dmr, nxdn) = match ids {
                IdIs::Dmr => (f[0], f[8]),
                IdIs::Nxdn => (&[][..], if f[8].is_empty() { f[0] } else { f[8] }),
            };
            let g = [f[1], dmr, nxdn, f[9], name, f[5], f[6], f[7]];
            if let Err(w) = book.add_person(&g, line) {
                s.put(File::People, line, w);
            }
        },
    );
}

const C_NAME: &[&str] = &["Name", "Contact Name", "Contact"];
const C_ID: &[&str] = &["Radio ID", "ID", "Call_ID", "Call ID", "TG/DMR ID"];
const C_TYPE: &[&str] = &["Call Type", "Call_Type", "ID Type", "Type"];

/// The contact type words programs use.
pub fn contact_type(s: &[u8]) -> Option<&'static [u8]> {
    let s = unset(s);
    let is = |l: &[&[u8]]| l.iter().any(|w| s.eq_ignore_ascii_case(w));
    if s.is_empty() || is(&[b"Group", b"Group Call", b"GROUP"]) {
        Some(b"GROUP")
    } else if is(&[b"Private", b"Private Call"]) {
        Some(b"PRIVATE")
    } else if is(&[b"All", b"AllCall", b"All Call"]) {
        Some(b"ALL")
    } else {
        None
    }
}

/// A DMR destination row from a vendor's name, ID and type.
pub(crate) fn dmr_dest(name: &[u8], id: &[u8], kind: &[u8]) -> DestRow {
    let mut row = DestRow::default();
    row.set(DestCol::Name, name);
    row.set(DestCol::Mode, b"DMR");
    row.set(DestCol::Id, trim(id));
    row.set(DestCol::Type, contact_type(kind).unwrap_or(b"?"));
    row
}

/// A DMR talk group / contact list into the book's destinations. Names cut
/// to 16 (noted). A name already in with the same ID and type is the same
/// destination (merged, not refused).
pub fn import_dests(text: &[u8], book: &mut Book, rec: &mut Record, sink: &mut Sink) {
    let cols: [&[&str]; 3] = [C_NAME, C_ID, C_TYPE];
    rows(
        text,
        File::Destinations,
        &cols,
        &[0, 1],
        rec,
        sink,
        |line, f, _, s| {
            let (name, cut) = name16(f[0]);
            let row = dmr_dest(name.as_bytes(), f[1], f[2]);
            match add_dest_merging(book, &row) {
                Ok((i, merged)) => {
                    if merged {
                        s.put_with(File::Destinations, line, Why::Merged, i as u32 + 1);
                    } else {
                        s.sum.dests += 1;
                        if cut {
                            s.put(File::Destinations, line, Why::NameCut);
                        }
                    }
                }
                Err(w) => s.put(File::Destinations, line, w),
            }
        },
    );
}

/// Add a destination, or find the one already in by that name with the
/// same mode, type and ID: (its index, merged).
pub(crate) fn add_dest_merging(book: &mut Book, row: &DestRow) -> Result<(usize, bool), Why> {
    match book.add_dest(row) {
        Ok(i) => Ok((i, false)),
        Err(Why::DestRepeat) => {
            let name = row.get(DestCol::Name).unwrap_or(&[]);
            let i = book.dest_index(name).ok_or(Why::DestRepeat)?;
            // check the row on its own to compare
            let id = row
                .get(DestCol::Id)
                .and_then(crate::parse_u32)
                .unwrap_or(u32::MAX);
            let ty = row.get(DestCol::Type).unwrap_or(&[]);
            match book.dests().get(i) {
                Some(d)
                    if d.id == id
                        && d.mode.name().as_bytes() == row.get(DestCol::Mode).unwrap_or(&[])
                        && d.kind.text().as_bytes().eq_ignore_ascii_case(ty) =>
                {
                    Ok((i, true))
                }
                _ => Err(Why::DestRepeat),
            }
        }
        Err(w) => Err(w),
    }
}

/// Notes an importer collects for one row.
#[derive(Clone, Copy, Default)]
pub(crate) struct Notes {
    w: [Option<Why>; 4],
}

impl Notes {
    pub(crate) fn add(&mut self, why: Why) {
        if self.w.contains(&Some(why)) {
            return;
        }
        if let Some(slot) = self.w.iter_mut().find(|s| s.is_none()) {
            *slot = Some(why);
        }
    }
}

/// Add an imported channel row: a refusal (`None`), or the channel number
/// kept, after its notes and its receive-only note. A row that is the same
/// radio channel as one already in ([`crate::Channel::same_as`]: mode,
/// frequencies, code, destination, D-STAR calls, tones, and the same site
/// if both have one) with the same name (any case), or where either is at
/// a known site, is merged into it
/// ([`Why::Merged`]: a site or position it lacked is taken) and that
/// channel's number is given.
pub(crate) fn add_imported(
    book: &mut Book,
    row: &crate::ChanRow,
    notes: &Notes,
    opts: &crate::Options,
    file: File,
    line: u32,
    s: &mut Sink,
) -> Option<u16> {
    let c = match book.check_channel(row, opts) {
        Ok(c) => c,
        Err(w) => {
            s.put(file, line, w);
            return None;
        }
    };
    let same = book.channels().iter().position(|o| {
        o.same_as(&c)
            && (o.name.as_bytes().eq_ignore_ascii_case(c.name.as_bytes())
                || !o.site.is_empty()
                || !c.site.is_empty())
    });
    if let Some(i) = same {
        book.merge_into(i, &c);
        let ch = book.channels().get(i).map(|o| o.ch)?;
        s.put_with(file, line, Why::Merged, ch.into());
        return Some(ch);
    }
    match book.push_channel(c) {
        Ok(_) => {
            s.sum.channels += 1;
            for w in notes.w.iter().flatten() {
                s.put(file, line, *w);
            }
            if let Some(w) = crate::rx_only(&c, &opts.bands) {
                s.put(file, line, w);
            }
            Some(c.ch)
        }
        Err(w) => {
            s.put(file, line, w);
            None
        }
    }
}
