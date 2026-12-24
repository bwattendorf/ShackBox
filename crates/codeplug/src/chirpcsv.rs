//! CHIRP's generic CSV into a book, through the `chirp` crate's reader
//! (its rules for Location, Frequency, Duplex, Offset, the tone modes,
//! Mode and Skip), plus the D-STAR columns URCALL, RPT1CALL and RPT2CALL,
//! which a memory channel had no place for and a code plug channel has.
//! Location becomes CH (CHIRP's reader takes 1..=100), or the lowest free
//! number when the book already uses it. Power is never
//! imported. A tone on a channel that is not FM, and a P (priority) skip,
//! are noted as dropped.

use crate::csv::{find_col, Record, Records};
use crate::directory::{add_imported, Notes};
use crate::{text_of, trim, Book, ChanCol, ChanRow, File, Options, Sink, Why};
use chirp::{Duplex, Header, Mode, Skip, Sq, DROP_COMMENT, DROP_NAME};

fn why_of(w: chirp::Why) -> Why {
    use chirp::Why as C;
    match w {
        C::Location => Why::Ch,
        C::LocationRepeat => Why::ChRepeat,
        C::Frequency => Why::Rx,
        C::NotCovered => Why::NotCovered,
        C::Mode => Why::Mode,
        C::Duplex | C::Offset => Why::Tx,
        C::ToneMode | C::Tone | C::Dcs | C::Polarity | C::CrossMode => Why::Tone,
        C::Skip => Why::Skip,
        _ => Why::Full,
    }
}

/// Add a CHIRP CSV to `book` (call [`Book::finish`] after the last
/// import).
pub fn import(text: &[u8], book: &mut Book, opts: &Options, rec: &mut Record, sink: &mut Sink) {
    let mut rd = chirp::Reader::new(chirp::Options { bands: opts.bands });
    let cover = |hz: u32| (opts.cover)(hz);
    // the D-STAR columns, read alongside by line
    let mut side = Records::new(text, b',', false);
    let mut dcols = [None::<usize>; 3];
    let mut side_line = 0u32;
    let mut side_ok = false;
    if let Some(Ok(_)) = side.next_into(rec) {
        dcols = [
            find_col(rec, &["URCALL"], false),
            find_col(rec, &["RPT1CALL"], false),
            find_col(rec, &["RPT2CALL"], false),
        ];
        side_ok = true;
    }
    let mut dv = [[0u8; 16]; 3];
    let mut dv_len: [usize; 3];
    let mut rest = text;
    loop {
        let row = if rest.is_empty() {
            match rd.end(&cover) {
                Some(r) => r,
                None => break,
            }
        } else {
            let (used, r) = rd.feed(rest, &cover);
            rest = rest.get(used..).unwrap_or(&[]);
            match r {
                Some(r) => r,
                None => continue,
            }
        };
        let line = row.report.line;
        // bring the side reader to this line
        dv_len = [0; 3];
        while side_ok && side_line < line {
            match side.next_into(rec) {
                Some(Ok(l)) => {
                    side_line = l;
                    if l == line {
                        for (k, c) in dcols.iter().enumerate() {
                            if let Some(c) = c {
                                let v = trim(rec.get(*c));
                                let n = v.len().min(16);
                                if let (Some(d), Some(src)) =
                                    (dv.get_mut(k).and_then(|d| d.get_mut(..n)), v.get(..n))
                                {
                                    d.copy_from_slice(src);
                                }
                                if let Some(l) = dv_len.get_mut(k) {
                                    *l = if v.len() > 16 { 17 } else { n };
                                }
                            }
                        }
                    }
                }
                Some(Err((l, _))) => side_line = l,
                None => side_ok = false,
            }
        }
        let Some(c) = row.chan else {
            sink.put(File::Channels, line, why_of(row.report.why));
            continue;
        };
        let mut r = ChanRow::default();
        let mut notes = Notes::default();
        let mut nb = [0u8; 16];
        let ch = if book.channel(c.ch.into()).is_some() {
            match book.free_ch(1) {
                Some(f) => f,
                None => {
                    sink.put(File::Channels, line, Why::Full);
                    continue;
                }
            }
        } else {
            u16::from(c.ch)
        };
        r.set(ChanCol::Ch, text_of(&mut nb, |o| o.num(ch.into())));
        r.set(ChanCol::Name, c.name());
        if c.drops & (DROP_NAME | DROP_COMMENT) != 0 {
            notes.add(Why::NameCut);
        }
        r.set(ChanCol::Mode, crate::mode_text(c.mode, c.narrow).as_bytes());
        r.set(ChanCol::Rx, text_of(&mut nb, |o| o.mhz(c.rx_hz)));
        if c.duplex == Duplex::Off {
            r.set(ChanCol::Tx, b"OFF");
        } else {
            r.set(ChanCol::Tx, text_of(&mut nb, |o| o.mhz(c.tx_hz)));
        }
        if c.mode == Mode::Fm {
            r.set(ChanCol::TxTone, text_of(&mut nb, |o| o.sq(c.tx_sq)));
            r.set(ChanCol::RxTone, text_of(&mut nb, |o| o.sq(c.rx_sq)));
        } else if c.tx_sq != Sq::None || c.rx_sq != Sq::None {
            notes.add(Why::Dropped);
        }
        match c.skip {
            Skip::Skip => r.set(ChanCol::Skip, b"Y"),
            Skip::Priority => notes.add(Why::Dropped),
            Skip::None => {}
        }
        r.set(ChanCol::Comment, c.comment());
        if c.mode == Mode::Dv {
            for (k, col) in [ChanCol::Dest, ChanCol::Rpt1, ChanCol::Rpt2]
                .into_iter()
                .enumerate()
            {
                let n = dv_len.get(k).copied().unwrap_or(0);
                if n > 16 {
                    r.set(col, b"?too long");
                } else {
                    r.set(col, dv.get(k).and_then(|d| d.get(..n)).unwrap_or(&[]));
                }
            }
        }
        add_imported(book, &r, &notes, opts, File::Channels, line, sink);
    }
    if rd.header() == Header::NotChirp {
        sink.put(File::Channels, 1, Why::Header);
    }
}
