//! Yaesu ADMS export (the FTM-6000's memory-channel CSV).
//!
//! There is no single "Yaesu ADMS" file: each ADMS version and radio uses
//! a different layout, several of them column-position based with
//! model-specific C4FM / System-Fusion fields. The one cleanly published,
//! header-less, comma-separated layout is the FTM-6000's, documented field
//! by field at n1lks.oddbit.com (docs/PROVENANCE.md): 19 fields a line, one
//! line a channel, analog **FM and AM only** (narrow is its own field, not
//! a mode; the CSV carries no C4FM/AMS field). So this exporter writes that
//! layout, analog FM/NFM and AM channels only; every other mode is left out
//! and reported by [`crate::export::report`].
//!
//! Only [`write`] exists (no importer): there is nothing to round-trip a
//! Yaesu file against, and no real ADMS file or radio was available, so the
//! output is checked only against a golden of the documented shape. Several
//! fields the published layout carries that a ShackBox channel does not
//! track are written with a fixed, documented default (transmit power HIGH,
//! tune step 25 kHz, name tag OFF, clock shift OFF). Yaesu's own full
//! export pads to 999 lines; this writes only the channels that fit, each
//! as the documented per-line format.
//!
//! The 19 fields, in order (n1lks.oddbit.com): channel, rx freq, tx freq,
//! tx offset, offset dir (`+RPT`/`-RPT`/`OFF`), mode (`FM`/`AM`), tag
//! (`ON`/`OFF`), name (<= 6 chars), tone mode (`OFF`/`TONE`/`TONE
//! SQL`/`DCS`), ctcss freq (`nnn.n Hz`), dcs code (`nnn`), user ctcss, tx
//! power (`HIGH`/`MID`/`LOW`), scan (`YES`/`NO`), step (`nn.nKHz`), narrow
//! (`ON`/`OFF`), clock shift (`ON`/`OFF`), comment, zero (always `0`).

use crate::{Book, Channel, Mode, Out, Sq};

/// The FTM-6000 name field is at most this many characters.
const NAME_MAX: usize = 6;

/// Is a channel one the FTM-6000 CSV can hold (analog FM/NFM or AM)? Every
/// other mode (WFM, SSB, CW, RTTY and all the digital modes) is left out,
/// reported by [`crate::export::report`].
pub(crate) fn adms_channel(c: &Channel) -> bool {
    matches!(c.mode, Mode::Fm | Mode::Am)
}

/// Write one CSV field (no quoting: the published FTM-6000 layout has none,
/// so a comma inside a name or comment is replaced with a space). A blank
/// `min`-cut keeps the field printable and single-line.
fn field(o: &mut Out, s: &[u8], max: usize) {
    for &ch in s.iter().take(max) {
        let c = match ch {
            b',' | b'\r' | b'\n' => b' ',
            32..=126 => ch,
            _ => b' ',
        };
        o.put(&[c]);
    }
}

/// CTCSS frequency as `nnn.n Hz` for the tone field (885 -> "88.5 Hz").
fn ctcss(o: &mut Out, t: u16) {
    o.num(u32::from(t / 10));
    o.put(b".");
    o.num(u32::from(t % 10));
    o.put(b" Hz");
}

/// Write a Yaesu FTM-6000 ADMS memory CSV: analog FM/NFM and AM channels,
/// one line each in the documented 19-field layout, numbered in book order
/// from 1. Other modes are skipped (reported by [`crate::export::report`]).
/// A repeater shift becomes `+RPT`/`-RPT` with the offset; a receive-only
/// channel (TX OFF) is written simplex (the layout has no transmit-off
/// mark), reported. Not verified against ADMS or a radio. Bytes written, or
/// `None` if `out` is too small.
pub fn write(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    let mut slot = 0u32;
    for c in book.channels() {
        if !adms_channel(c) {
            continue;
        }
        slot += 1;
        // 1 channel
        o.num(slot);
        o.put(b",");
        // 2 rx freq
        o.mhz(c.rx_hz);
        o.put(b",");
        // 3 tx freq (simplex = rx)
        let tx = if c.tx_hz == 0 { c.rx_hz } else { c.tx_hz };
        o.mhz(tx);
        o.put(b",");
        // 4 tx offset, 5 offset dir
        let (off, dir): (u32, &[u8]) = if c.tx_hz != 0 && c.tx_hz > c.rx_hz {
            (c.tx_hz - c.rx_hz, b"+RPT")
        } else if c.tx_hz != 0 && c.tx_hz < c.rx_hz {
            (c.rx_hz - c.tx_hz, b"-RPT")
        } else {
            (0, b"OFF")
        };
        o.mhz(off);
        o.put(b",");
        o.put(dir);
        o.put(b",");
        // 6 mode
        o.put(if c.mode == Mode::Am { b"AM" } else { b"FM" });
        o.put(b",");
        // 7 tag (whether the name shows; our fixed default)
        o.put(b"OFF,");
        // 8 name (<= 6 chars)
        field(&mut o, c.name.as_bytes(), NAME_MAX);
        o.put(b",");
        // 9 tone mode, 10 ctcss freq, 11 dcs code
        let tone = |s: Sq| matches!(s, Sq::Tone(_));
        if let Sq::Tone(t) = c.tx_sq {
            if tone(c.rx_sq) && c.tx_sq == c.rx_sq {
                o.put(b"TONE SQL,");
            } else {
                o.put(b"TONE,");
            }
            ctcss(&mut o, t);
            o.put(b",,"); // no dcs code
        } else if let Sq::Dcs { code, .. } = c.tx_sq {
            o.put(b"DCS,,"); // no ctcss freq
            o.put(&[
                b'0' + ((code >> 6) & 7) as u8,
                b'0' + ((code >> 3) & 7) as u8,
                b'0' + (code & 7) as u8,
            ]);
            o.put(b",");
        } else {
            o.put(b"OFF,,,");
        }
        // 12 user ctcss (none)
        o.put(b",");
        // 13 tx power (fixed default)
        o.put(b"HIGH,");
        // 14 scan
        o.put(if c.skip { b"NO," } else { b"YES," });
        // 15 step (fixed default)
        o.put(b"25.0KHz,");
        // 16 narrow
        o.put(if c.narrow { b"ON," } else { b"OFF," });
        // 17 clock shift (fixed default)
        o.put(b"OFF,");
        // 18 comment
        field(&mut o, c.comment.as_bytes(), 64);
        o.put(b",");
        // 19 zero
        o.put(b"0\r\n");
    }
    o.done()
}
