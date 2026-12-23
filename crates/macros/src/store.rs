//! Eight macros a mode, their defaults, and the file they live in on the
//! card (`\SHACKBOX\CONFIG\MACROS.TXT` is the planned name).
//!
//! The file is plain text, one macro a line:
//!
//! ```text
//! # comment
//! MODE;SLOT;LABEL;TEXT
//! RTTY;1;CQ;CQ CQ CQ DE <MYCALL> <MYCALL> <MYCALL> K
//! CW;4;;
//! ```
//!
//! MODE is RTTY, PSK (PSK31, PSK63 and PSK125 are read as PSK), CW, HELL or
//! OLIVIA, any case; SLOT is 1..8; LABEL is the key's caption, up to 8
//! printable characters (no `;`); TEXT is the rest of the line as written
//! (it may hold `;`), up to 160 bytes, checked with [`crate::check`] for
//! that mode. An empty TEXT clears the slot. Blank lines and lines starting
//! with `#` are skipped, CR LF line ends and a UTF-8 byte-order mark are
//! accepted. A bad line is skipped and reported with its number (from 1);
//! the good lines still load. A second line for the same mode and slot is
//! reported and the first one kept.

use crate::expand::{check, Error};
use crate::{Mode, ALL, MODES};

/// Macros a mode.
pub const SLOTS: usize = 8;
/// Longest label.
pub const LABEL_MAX: usize = 8;
/// Longest template.
pub const TEXT_MAX: usize = 160;

const HEADER: &[u8] =
    b"# ShackBox text macros: MODE;SLOT;LABEL;TEXT (slot 1-8, empty TEXT clears)\n";
/// Longest line [`Store::write`] makes: "OLIVIA;8;" + label + ";" + text + LF.
const LINE_MAX: usize = 6 + 3 + LABEL_MAX + 1 + TEXT_MAX + 1;
/// A buffer this size always holds [`Store::write`]'s file.
pub const FILE_MAX: usize = HEADER.len() + MODES * SLOTS * LINE_MAX;

/// Why a line of the file (or a [`Store::set`]) was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LineError {
    /// Fewer than four `;`-separated fields.
    Fields,
    /// Not a mode name.
    Mode,
    /// Not a slot number 1..8.
    Slot,
    /// Label too long, or not printable ASCII, or holds `;`.
    Label,
    /// Text over 160 bytes.
    TooLong,
    /// The text does not check for its mode.
    Template(Error),
    /// The same mode and slot again; the first is kept.
    Duplicate,
}

#[derive(Clone, Copy)]
struct Macro {
    label: [u8; LABEL_MAX],
    label_len: u8,
    text: [u8; TEXT_MAX],
    text_len: u8,
}

const EMPTY: Macro = Macro {
    label: [0; LABEL_MAX],
    label_len: 0,
    text: [0; TEXT_MAX],
    text_len: 0,
};

/// Default CQ, reply and 73 texts for a mode (slots 1..3).
fn defaults(mode: Mode) -> [(&'static str, &'static str); 3] {
    match mode {
        Mode::Rtty => [
            ("CQ", "<NL>CQ CQ CQ DE <MYCALL> <MYCALL> <MYCALL><NL>CQ CQ CQ DE <MYCALL> <MYCALL> <MYCALL> K<NL>"),
            (
                "REPLY",
                "<NL><CALL> DE <MYCALL> TNX FER CALL. UR RST <RST> <RST>. NAME <MYNAME>, QTH <QTH>. HW? <CALL> DE <MYCALL> K<NL>",
            ),
            ("73", "<NL><CALL> TNX FER QSO 73 <CALL> DE <MYCALL> SK<NL>"),
        ],
        Mode::Psk | Mode::Olivia => [
            ("CQ", "<NL>CQ CQ CQ de <MYCALL> <MYCALL> <MYCALL> pse k<NL>"),
            (
                "REPLY",
                "<NL><CALL> de <MYCALL>: tnx for the call. Your RST <RST>. Name <MYNAME>, QTH <QTH>, grid <GRID>. <CALL> de <MYCALL> k<NL>",
            ),
            ("73", "<NL><CALL> tnx for the QSO, 73! <CALL> de <MYCALL> sk<NL>"),
        ],
        Mode::Cw => [
            ("CQ", "CQ CQ CQ DE <MYCALL> <MYCALL> K"),
            ("REPLY", "<CALL> DE <MYCALL> TNX FER CALL UR RST <RST> <RST> NAME <MYNAME> QTH <QTH> HW? <CALL> DE <MYCALL> <KN>"),
            ("73", "<CALL> TNX FER QSO 73 DE <MYCALL> <SK>"),
        ],
        Mode::Hell => [
            ("CQ", "CQ CQ CQ DE <MYCALL> <MYCALL> K"),
            ("REPLY", "<CALL> DE <MYCALL> UR RST <RST> NAME <MYNAME> QTH <QTH> HW? <CALL> DE <MYCALL> K"),
            ("73", "<CALL> TNX QSO 73 DE <MYCALL> SK"),
        ],
    }
}

/// The macros of every mode.
pub struct Store {
    m: [[Macro; SLOTS]; MODES],
}

impl Default for Store {
    fn default() -> Self {
        Self::defaults()
    }
}

fn printable(c: u8) -> bool {
    (32..127).contains(&c)
}

fn trim(s: &[u8]) -> &[u8] {
    let a = s
        .iter()
        .position(|&c| c != b' ' && c != b'\t')
        .unwrap_or(s.len());
    let b = s
        .iter()
        .rposition(|&c| c != b' ' && c != b'\t')
        .map_or(a, |b| b + 1);
    s.get(a..b).unwrap_or(&[])
}

fn slot_number(s: &[u8]) -> Option<usize> {
    match s {
        [d @ b'1'..=b'8'] => Some((d - b'1') as usize),
        _ => None,
    }
}

impl Store {
    /// Every slot empty.
    pub const fn new() -> Store {
        Store {
            m: [[EMPTY; SLOTS]; MODES],
        }
    }

    /// The shipped CQ, REPLY and 73 macros in slots 1..3 of each mode.
    pub fn defaults() -> Store {
        let mut s = Store::new();
        s.reset_defaults();
        s
    }

    /// Back to the shipped macros, in place (every other slot emptied):
    /// for a store in memory that must not be built on the stack. A store
    /// of all-zero bytes is a valid empty one to start from.
    pub fn reset_defaults(&mut self) {
        for row in self.m.iter_mut() {
            row.fill(EMPTY);
        }
        for mode in ALL {
            for (k, (label, text)) in defaults(mode).iter().enumerate() {
                // The defaults are tested to pass `set`.
                let _ = self.set(mode, k, label.as_bytes(), text.as_bytes());
            }
        }
    }

    fn slot(&self, mode: Mode, slot: usize) -> Option<&Macro> {
        self.m.get(mode.index())?.get(slot)
    }

    /// The label and template in `slot` (0..8) of `mode`; empty when unset,
    /// `None` for a slot out of range.
    pub fn get(&self, mode: Mode, slot: usize) -> Option<(&[u8], &[u8])> {
        let m = self.slot(mode, slot)?;
        Some((
            m.label.get(..m.label_len as usize)?,
            m.text.get(..m.text_len as usize)?,
        ))
    }

    /// Put a macro in `slot` (0..8) of `mode`; an empty `text` clears it.
    /// Refused, nothing changed, when the label or text is not acceptable.
    pub fn set(
        &mut self,
        mode: Mode,
        slot: usize,
        label: &[u8],
        text: &[u8],
    ) -> Result<(), LineError> {
        if slot >= SLOTS {
            return Err(LineError::Slot);
        }
        if label.len() > LABEL_MAX || !label.iter().all(|&c| printable(c) && c != b';') {
            return Err(LineError::Label);
        }
        if text.len() > TEXT_MAX {
            return Err(LineError::TooLong);
        }
        if !text.is_empty() {
            check(mode, text).map_err(LineError::Template)?;
        }
        let m = self
            .m
            .get_mut(mode.index())
            .and_then(|r| r.get_mut(slot))
            .ok_or(LineError::Slot)?;
        *m = EMPTY;
        if !text.is_empty() {
            m.label
                .get_mut(..label.len())
                .ok_or(LineError::Label)?
                .copy_from_slice(label);
            m.label_len = label.len() as u8;
            m.text
                .get_mut(..text.len())
                .ok_or(LineError::TooLong)?
                .copy_from_slice(text);
            m.text_len = text.len() as u8;
        }
        Ok(())
    }

    /// Read a macro file into the store (on top of what is there, usually
    /// the defaults). Each bad line goes to `bad` with its number; returns
    /// the lines applied.
    pub fn load(&mut self, file: &[u8], bad: &mut dyn FnMut(u32, LineError)) -> usize {
        let file = file.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(file);
        let mut seen = [[false; SLOTS]; MODES];
        let mut applied = 0;
        for (k, line) in file.split(|&c| c == b'\n').enumerate() {
            let no = (k as u32).saturating_add(1);
            let line = line.strip_suffix(b"\r").unwrap_or(line);
            let t = trim(line);
            if t.is_empty() || t.first() == Some(&b'#') {
                continue;
            }
            match self.line(line, &mut seen) {
                Ok(()) => applied += 1,
                Err(e) => bad(no, e),
            }
        }
        applied
    }

    fn line(&mut self, line: &[u8], seen: &mut [[bool; SLOTS]; MODES]) -> Result<(), LineError> {
        let mut f = line.splitn(4, |&c| c == b';');
        let (Some(mode), Some(slot), Some(label), Some(text)) =
            (f.next(), f.next(), f.next(), f.next())
        else {
            return Err(LineError::Fields);
        };
        let mode = Mode::from_name(trim(mode)).ok_or(LineError::Mode)?;
        let slot = slot_number(trim(slot)).ok_or(LineError::Slot)?;
        let once = seen
            .get_mut(mode.index())
            .and_then(|r| r.get_mut(slot))
            .ok_or(LineError::Slot)?;
        if *once {
            return Err(LineError::Duplicate);
        }
        self.set(mode, slot, trim(label), text)?;
        *once = true;
        Ok(())
    }

    /// Write every slot of every mode as a macro file (empty slots as
    /// `MODE;n;;`, so loading it over the defaults gives this store back).
    /// Returns the length, or `None` when `out` is too small (see
    /// [`FILE_MAX`]).
    pub fn write(&self, out: &mut [u8]) -> Option<usize> {
        let mut n = 0;
        let mut put = |b: &[u8]| -> Option<()> {
            out.get_mut(n..n + b.len())?.copy_from_slice(b);
            n += b.len();
            Some(())
        };
        put(HEADER)?;
        for mode in ALL {
            for slot in 0..SLOTS {
                let (label, text) = self.get(mode, slot)?;
                put(mode.name().as_bytes())?;
                put(&[b';', b'1' + slot as u8, b';'])?;
                put(label)?;
                put(b";")?;
                put(text)?;
                put(b"\n")?;
            }
        }
        Some(n)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::expand::{expand, Context};

    fn load(s: &mut Store, f: &str) -> (usize, Vec<(u32, LineError)>) {
        let mut bad = Vec::new();
        let n = s.load(f.as_bytes(), &mut |no, e| bad.push((no, e)));
        (n, bad)
    }

    /// In place, an edited store goes back to exactly the shipped one.
    #[test]
    fn reset_defaults_in_place_equals_a_new_default_store() {
        let mut s = Store::defaults();
        s.set(Mode::Cw, 7, b"SKED", b"QRV").unwrap();
        s.set(Mode::Rtty, 0, b"X", b"").unwrap();
        s.reset_defaults();
        let d = Store::defaults();
        for mode in ALL {
            for slot in 0..SLOTS {
                assert_eq!(s.get(mode, slot), d.get(mode, slot), "{mode:?} {slot}");
            }
        }
        let mut z = Store::new();
        z.reset_defaults();
        let (mut a, mut b) = ([0u8; FILE_MAX], [0u8; FILE_MAX]);
        assert_eq!(
            z.write(&mut a).map(|n| a[..n].to_vec()),
            d.write(&mut b).map(|n| b[..n].to_vec())
        );
    }

    #[test]
    fn every_mode_has_cq_reply_and_73_that_check_and_expand() {
        let s = Store::defaults();
        let ctx = Context {
            mycall: b"N0CALL",
            myname: b"Al",
            qth: b"Springfield",
            grid: b"JJ00",
            call: b"K1ABC",
            rst: b"599",
            ..Context::default()
        };
        for mode in ALL {
            for (slot, want) in ["CQ", "REPLY", "73"].iter().enumerate() {
                let (label, text) = s.get(mode, slot).unwrap();
                assert_eq!(label, want.as_bytes(), "{mode:?}");
                let mut out = [0u8; 300];
                let n = expand(mode, text, &ctx, &mut out)
                    .unwrap_or_else(|e| panic!("{mode:?} {slot}: {e:?}"));
                let out = &out[..n];
                assert!(out.windows(6).any(|w| w == b"N0CALL"), "{mode:?} {slot}");
                if slot > 0 {
                    assert!(out.windows(5).any(|w| w == b"K1ABC"), "{mode:?} {slot}");
                }
            }
            for slot in 3..SLOTS {
                assert_eq!(s.get(mode, slot), Some((&b""[..], &b""[..])));
            }
            assert_eq!(s.get(mode, SLOTS), None);
        }
    }

    #[test]
    fn bad_lines_are_reported_by_number_and_good_ones_still_load() {
        let mut s = Store::defaults();
        let f = "\u{feff}# my macros\r\n\
                 RTTY;4;RIG;RIG IS IC-705 5W<NL>\r\n\
                 \n\
                 FT8;1;CQ;CQ\n\
                 CW;9;X;TEST\n\
                 CW;1;WAYTOOLONGLABEL;TEST\n\
                 HELL;2;X;A;B\n\
                 PSK;2;tu;tu <CALL> 73; cu\n\
                 psk31;2;again;again\n\
                 OLIVIA;1\n\
                 CW;5;Q;<QTH> <FOO>\n\
                 cw;1;;\n";
        let (n, bad) = load(&mut s, f);
        assert_eq!(n, 3);
        assert_eq!(
            bad,
            vec![
                (4, LineError::Mode),
                (5, LineError::Slot),
                (6, LineError::Label),
                (7, LineError::Template(Error::NotSendable(1))),
                (9, LineError::Duplicate),
                (10, LineError::Fields),
                (11, LineError::Template(Error::UnknownToken(6))),
            ]
        );
        assert_eq!(
            s.get(Mode::Rtty, 3),
            Some((&b"RIG"[..], &b"RIG IS IC-705 5W<NL>"[..]))
        );
        // The text keeps its ';' and the first PSK slot 2 line wins.
        assert_eq!(
            s.get(Mode::Psk, 1),
            Some((&b"tu"[..], &b"tu <CALL> 73; cu"[..]))
        );
        // "cw;1;;" cleared the default CQ.
        assert_eq!(s.get(Mode::Cw, 0), Some((&b""[..], &b""[..])));
        // A refused line changed nothing: HELL slot 2 is still the default.
        assert_eq!(s.get(Mode::Hell, 1).unwrap().0, b"REPLY");
    }

    #[test]
    fn a_long_text_is_refused_by_set_and_by_load() {
        let mut s = Store::new();
        let long = "E".repeat(TEXT_MAX + 1);
        assert_eq!(
            s.set(Mode::Psk, 0, b"L", long.as_bytes()),
            Err(LineError::TooLong)
        );
        assert_eq!(s.set(Mode::Psk, 0, b"L", &long.as_bytes()[1..]), Ok(()));
        let (n, bad) = load(&mut s, &format!("PSK;2;L;{long}\n"));
        assert_eq!((n, bad), (0, vec![(1, LineError::TooLong)]));
        assert_eq!(s.set(Mode::Psk, SLOTS, b"L", b"x"), Err(LineError::Slot));
        assert_eq!(s.set(Mode::Psk, 0, b"a;b", b"x"), Err(LineError::Label));
        assert_eq!(s.set(Mode::Psk, 0, b"a\tb", b"x"), Err(LineError::Label));
    }

    #[test]
    fn write_then_load_over_the_defaults_gives_the_same_store() {
        let mut a = Store::defaults();
        a.set(Mode::Cw, 0, b"", b"").unwrap();
        a.set(Mode::Olivia, 7, b"SKED", b"QRV 14.072 <UTC>z; <DATE>")
            .unwrap();
        a.set(Mode::Hell, 5, b"ID", b"DE <MYCALL>").unwrap();
        let mut file = vec![0u8; FILE_MAX];
        let n = a.write(&mut file).unwrap();
        let mut b = Store::defaults();
        let (applied, bad) = load(&mut b, std::str::from_utf8(&file[..n]).unwrap());
        assert!(bad.is_empty(), "{bad:?}");
        assert_eq!(applied, MODES * SLOTS);
        for mode in ALL {
            for slot in 0..SLOTS {
                assert_eq!(a.get(mode, slot), b.get(mode, slot), "{mode:?} {slot}");
            }
        }
        // Too small a buffer is refused, never cut.
        assert_eq!(a.write(&mut file[..n - 1]), None);
    }

    #[test]
    fn the_file_bound_holds_for_a_full_store() {
        let mut s = Store::new();
        // 160 bytes that check in every mode (Hell's 120 counts the values,
        // which are not known yet).
        let text = "<CALL>".repeat(26) + "EEEE";
        assert_eq!(text.len(), TEXT_MAX);
        for mode in ALL {
            for slot in 0..SLOTS {
                s.set(mode, slot, b"ABCDEFGH", text.as_bytes()).unwrap();
            }
        }
        let mut out = vec![0u8; FILE_MAX];
        let n = s.write(&mut out).unwrap();
        // Only the longest mode name reaches the bound.
        let short = ALL
            .iter()
            .map(|m| SLOTS * (6 - m.name().len()))
            .sum::<usize>();
        assert_eq!(n + short, FILE_MAX);
    }
}
