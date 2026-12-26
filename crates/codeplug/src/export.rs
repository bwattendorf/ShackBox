//! What each export target cannot hold.
//!
//! The crate exports a code plug to other programs' files: AnyTone CPS
//! ([`crate::anytone`]), OpenGD77 CPS ([`crate::gd77`]), CHIRP
//! ([`crate::chirpcsv`]), an Icom D-STAR repeater list ([`crate::icom`]),
//! an Icom memory-channel CSV ([`crate::icommem`]) and a Yaesu FTM-6000
//! ADMS CSV ([`crate::adms`]). None of them holds every mode or every field a
//! ShackBox channel can carry, so each export silently leaves some rows
//! and fields out. [`report`] writes a plain, line-by-line account of
//! exactly what each target drops, so the operator is never surprised by a
//! missing channel.
//!
//! The report is not a file any radio reads; it is for the person running
//! the export. The web builder shows the same text (web/codeplug.js
//! `exportReport`), byte for byte.

use crate::{mode_text, Book, Channel, Mode, Out, Target, TxRule};

/// An export target.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Fmt {
    Anytone,
    Gd77,
    Chirp,
    Icom,
    Icommem,
    Adms,
}

impl Fmt {
    /// The heading line (the target and what it holds).
    fn label(self) -> &'static [u8] {
        match self {
            Fmt::Anytone => b"AnyTone: analog FM and DMR",
            Fmt::Gd77 => b"OpenGD77: analog FM and DMR",
            Fmt::Chirp => b"CHIRP: analog FM/WFM/AM/SSB/CW/RTTY and D-STAR",
            Fmt::Icom => b"Icom repeater list: analog FM and D-STAR",
            Fmt::Icommem => b"Icom memory CSV: analog FM/WFM/AM/SSB/CW/RTTY and D-STAR",
            Fmt::Adms => b"Yaesu FTM-6000 ADMS: analog FM and AM",
        }
    }

    /// Does this target hold a channel of `c`'s mode at all?
    fn holds(self, c: &Channel) -> bool {
        match self {
            Fmt::Anytone | Fmt::Gd77 => matches!(c.mode, Mode::Fm | Mode::Dmr),
            Fmt::Chirp | Fmt::Icommem => matches!(
                c.mode,
                Mode::Fm
                    | Mode::Wfm
                    | Mode::Am
                    | Mode::Usb
                    | Mode::Lsb
                    | Mode::Cw
                    | Mode::Rtty
                    | Mode::Dv
            ),
            Fmt::Icom => matches!(c.mode, Mode::Fm | Mode::Dv),
            Fmt::Adms => matches!(c.mode, Mode::Fm | Mode::Am),
        }
    }
}

/// Every target, in report order.
pub const FORMATS: [Fmt; 6] = [
    Fmt::Anytone,
    Fmt::Gd77,
    Fmt::Chirp,
    Fmt::Icom,
    Fmt::Icommem,
    Fmt::Adms,
];

/// `  CH <ch> <name>: ` to start a per-channel line.
fn chan_head(o: &mut Out, c: &Channel) {
    o.put(b"  CH ");
    o.num(c.ch.into());
    o.put(b" ");
    o.put(c.name.as_bytes());
    o.put(b": ");
}

/// Write the export report: a heading per target, then one line for each
/// channel it leaves out (with the mode) and for each field it cannot keep
/// on a channel it does hold. A target that drops nothing says so. Bytes
/// written, or `None` if `out` is too small.
pub fn report(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    o.put(b"# ShackBox code plug export: what each target leaves out\r\n");
    for fmt in FORMATS {
        o.put(fmt.label());
        o.put(b"\r\n");
        let mut any = false;
        for c in book.channels() {
            if !fmt.holds(c) {
                chan_head(&mut o, c);
                o.put(mode_text(c.mode, c.narrow).as_bytes());
                o.put(b" channel left out\r\n");
                any = true;
                continue;
            }
            // Field losses on a channel the target does hold.
            match fmt {
                Fmt::Anytone | Fmt::Gd77 => {
                    if c.mode == Mode::Dmr {
                        if let Target::Number(v) = c.dest {
                            chan_head(&mut o, c);
                            o.put(b"talk group ");
                            o.num(v);
                            o.put(b" has no contact name\r\n");
                            any = true;
                        }
                    }
                }
                Fmt::Icom => {
                    if c.tx_hz == 0 {
                        chan_head(&mut o, c);
                        o.put(b"receive-only kept as transmit\r\n");
                        any = true;
                    }
                    if !matches!(c.rx_sq, crate::Sq::Tone(_) | crate::Sq::None)
                        || !matches!(c.tx_sq, crate::Sq::Tone(_) | crate::Sq::None)
                    {
                        chan_head(&mut o, c);
                        o.put(b"DCS tone left out\r\n");
                        any = true;
                    }
                    if c.mode == Mode::Dv {
                        if let Target::Dest(i) = c.dest {
                            if let Some(d) = book.dests().get(i as usize) {
                                if d.kind == crate::Kind::Reflector {
                                    chan_head(&mut o, c);
                                    o.put(b"reflector link left out (set to CQCQCQ)\r\n");
                                    any = true;
                                }
                            }
                        }
                    }
                }
                Fmt::Icommem => {
                    if c.tx_hz == 0 {
                        chan_head(&mut o, c);
                        o.put(b"receive-only kept as simplex\r\n");
                        any = true;
                    }
                    // A DCS channel whose transmit and receive codes differ
                    // keeps the transmit code only.
                    if let (crate::Sq::Dcs { code: t, .. }, crate::Sq::Dcs { code: r, .. }) =
                        (c.tx_sq, c.rx_sq)
                    {
                        if t != r {
                            chan_head(&mut o, c);
                            o.put(b"DCS receive code left out (transmit code kept)\r\n");
                            any = true;
                        }
                    }
                    if c.mode == Mode::Dv {
                        if let Target::Dest(i) = c.dest {
                            if let Some(d) = book.dests().get(i as usize) {
                                if d.kind == crate::Kind::Reflector {
                                    chan_head(&mut o, c);
                                    o.put(b"reflector link left out (set to CQCQCQ)\r\n");
                                    any = true;
                                }
                            }
                        }
                    }
                }
                Fmt::Adms => {
                    if c.tx_hz == 0 {
                        chan_head(&mut o, c);
                        o.put(b"receive-only kept as simplex\r\n");
                        any = true;
                    }
                    if c.name.as_bytes().len() > 6 {
                        chan_head(&mut o, c);
                        o.put(b"name cut to 6 characters\r\n");
                        any = true;
                    }
                    // The FTM-6000 CSV has a DCS code but no polarity and no
                    // separate receive code.
                    let dcs_lost =
                        |s: crate::Sq| matches!(s, crate::Sq::Dcs { inverted: true, .. });
                    if dcs_lost(c.tx_sq) || dcs_lost(c.rx_sq) {
                        chan_head(&mut o, c);
                        o.put(b"DCS polarity left out\r\n");
                        any = true;
                    }
                }
                Fmt::Chirp => {}
            }
            if fmt != Fmt::Anytone && c.tx_rule != TxRule::Always {
                chan_head(&mut o, c);
                o.put(b"transmit rule left out\r\n");
                any = true;
            }
        }
        if !any {
            o.put(b"  (nothing left out)\r\n");
        }
    }
    o.done()
}
