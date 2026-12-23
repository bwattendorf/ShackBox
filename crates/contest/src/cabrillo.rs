//! Cabrillo 3.0 text: a header, one `QSO:` line per contact, `END-OF-LOG:`.
//!
//! Format facts from the public Cabrillo descriptions (the WWROF
//! specification by N5KO, summarised on cqww.com/cabrillo.htm and in the
//! ARRL's Cabrillo tutorial; see docs/PROVENANCE.md). Lines end in CR LF.
//! A QSO line: `QSO:`, frequency, mode, date (yyyy-mm-dd), time (hhmm UTC),
//! own call, exchange sent, their call, exchange received, and for
//! multi-transmitter entries the transmitter number. Fields are separated by
//! spaces; calls are padded to 13 characters for the eye, which readers
//! ignore. Frequency: kHz below 30 MHz; from 50 MHz the band (50, 70, 144,
//! 222, 432, 902, 1.2G ...: these designators are typed from memory of the
//! specification and unchecked). Mode: CW, PH (SSB, AM, digital voice), FM,
//! RY (RTTY), DG (other data).
//!
//! Everything is written into a caller's buffer; a writer returns the bytes
//! written, or `None` when the buffer is too small (nothing useful written).

use crate::{Entry, ModeGroup};

/// The header. Empty fields are left out.
#[derive(Clone, Copy, Debug, Default)]
pub struct Header<'a> {
    pub contest: &'a str,
    pub callsign: &'a str,
    /// ARRL/RAC section, state or province, or DX.
    pub location: &'a str,
    /// SINGLE-OP, MULTI-OP, CHECKLOG.
    pub category_operator: &'a str,
    /// ALL, 160M ... 10M, 6M, 2M ...
    pub category_band: &'a str,
    /// CW, SSB, RTTY, FM, DIGI, MIXED.
    pub category_mode: &'a str,
    /// HIGH, LOW, QRP.
    pub category_power: &'a str,
    /// FIXED, MOBILE, PORTABLE, ...
    pub category_station: &'a str,
    /// ONE, TWO, LIMITED, UNLIMITED, SWL.
    pub category_transmitter: &'a str,
    pub claimed_score: Option<u32>,
    pub club: &'a str,
    pub name: &'a str,
    /// Calls of the operators, separated by spaces.
    pub operators: &'a str,
    pub created_by: &'a str,
    /// One line of remarks (cut to 75 characters).
    pub soapbox: &'a str,
}

struct Out<'a> {
    buf: &'a mut [u8],
    len: usize,
    full: bool,
}

impl Out<'_> {
    fn bytes(&mut self, s: &[u8]) {
        match self.buf.get_mut(self.len..self.len + s.len()) {
            Some(d) => {
                d.copy_from_slice(s);
                self.len += s.len();
            }
            None => self.full = true,
        }
    }
    /// Printable ASCII only (a value can never break a line), at most `max`.
    fn text(&mut self, s: &[u8], max: usize) {
        for &b in s.iter().filter(|b| (0x20..=0x7E).contains(*b)).take(max) {
            self.bytes(&[b]);
        }
    }
    fn padded(&mut self, s: &[u8], width: usize) {
        self.text(s, 32);
        for _ in s.len()..width {
            self.bytes(b" ");
        }
    }
    fn number(&mut self, mut n: u32, min_digits: usize) {
        let mut d = [b'0'; 10];
        let mut i = d.len();
        while n > 0 || d.len() - i < min_digits {
            i -= 1;
            d[i] = b'0' + (n % 10) as u8;
            n /= 10;
        }
        self.bytes(&d[i..]);
    }
    fn tag(&mut self, name: &str, value: &str) {
        if value.is_empty() {
            return;
        }
        self.bytes(name.as_bytes());
        self.bytes(b": ");
        self.text(value.as_bytes(), 200);
        self.bytes(b"\r\n");
    }
    fn done(self) -> Option<usize> {
        (!self.full).then_some(self.len)
    }
}

/// `START-OF-LOG: 3.0` and the header tags.
pub fn write_header(h: &Header, out: &mut [u8]) -> Option<usize> {
    let mut o = Out {
        buf: out,
        len: 0,
        full: false,
    };
    o.bytes(b"START-OF-LOG: 3.0\r\n");
    o.tag("CONTEST", h.contest);
    o.tag("CALLSIGN", h.callsign);
    o.tag("LOCATION", h.location);
    o.tag("CATEGORY-OPERATOR", h.category_operator);
    o.tag("CATEGORY-BAND", h.category_band);
    o.tag("CATEGORY-MODE", h.category_mode);
    o.tag("CATEGORY-POWER", h.category_power);
    o.tag("CATEGORY-STATION", h.category_station);
    o.tag("CATEGORY-TRANSMITTER", h.category_transmitter);
    if let Some(s) = h.claimed_score {
        o.bytes(b"CLAIMED-SCORE: ");
        o.number(s, 1);
        o.bytes(b"\r\n");
    }
    o.tag("CLUB", h.club);
    o.tag("NAME", h.name);
    o.tag("OPERATORS", h.operators);
    o.tag("CREATED-BY", h.created_by);
    if !h.soapbox.is_empty() {
        o.bytes(b"SOAPBOX: ");
        o.text(h.soapbox.as_bytes(), 75);
        o.bytes(b"\r\n");
    }
    o.done()
}

/// `END-OF-LOG:`.
pub fn write_end(out: &mut [u8]) -> Option<usize> {
    let mut o = Out {
        buf: out,
        len: 0,
        full: false,
    };
    o.bytes(b"END-OF-LOG:\r\n");
    o.done()
}

/// The Cabrillo mode of a logged mode.
pub fn mode(m: &[u8]) -> &'static str {
    let eq = |s: &str| m.eq_ignore_ascii_case(s.as_bytes());
    match crate::mode_group(m) {
        ModeGroup::Cw => "CW",
        ModeGroup::Phone if eq("FM") => "FM",
        ModeGroup::Phone => "PH",
        ModeGroup::Data if eq("RTTY") => "RY",
        ModeGroup::Data => "DG",
    }
}

/// The frequency field: kHz below 30 MHz, the band designator above.
fn frequency(o: &mut Out, e: &Entry) {
    if e.freq_hz >= 30_000_000 {
        let b = e.band.as_bytes();
        let des: Option<&str> = match b {
            b"6M" => Some("50"),
            b"4M" => Some("70"),
            b"2M" => Some("144"),
            b"1.25M" => Some("222"),
            b"70CM" => Some("432"),
            b"33CM" => Some("902"),
            b"23CM" => Some("1.2G"),
            _ => None,
        };
        if let Some(d) = des {
            for _ in d.len()..5 {
                o.bytes(b" ");
            }
            o.bytes(d.as_bytes());
            return;
        }
    }
    let khz = e.freq_hz / 1000;
    let digits = if khz == 0 {
        1
    } else {
        (khz.ilog10() + 1) as usize
    };
    for _ in digits..5 {
        o.bytes(b" ");
    }
    o.number(khz, 1);
}

/// One `QSO:` line for contact `e` made by `mycall`. With `tx`, the
/// transmitter number (multi-transmitter entries) ends the line.
pub fn write_qso(e: &Entry, mycall: &str, tx: bool, out: &mut [u8]) -> Option<usize> {
    let mut o = Out {
        buf: out,
        len: 0,
        full: false,
    };
    o.bytes(b"QSO: ");
    frequency(&mut o, e);
    o.bytes(b" ");
    o.bytes(mode(e.mode.as_bytes()).as_bytes());
    o.bytes(b" ");
    o.number(e.date / 10_000, 4);
    o.bytes(b"-");
    o.number(e.date / 100 % 100, 2);
    o.bytes(b"-");
    o.number(e.date % 100, 2);
    o.bytes(b" ");
    o.number(e.time / 100, 4);
    o.bytes(b" ");
    let mut call = [0u8; 13];
    let n = mycall.len().min(13);
    call[..n].copy_from_slice(&mycall.as_bytes()[..n]);
    call[..n].make_ascii_uppercase();
    o.padded(&call[..n], 13);
    o.bytes(b" ");
    o.text(e.sent.as_bytes(), 24);
    o.bytes(b" ");
    o.padded(e.call.as_bytes(), 13);
    o.bytes(b" ");
    o.text(e.rcvd.as_bytes(), 24);
    if tx {
        o.bytes(b" ");
        o.number(u32::from(e.tx), 1);
    }
    o.bytes(b"\r\n");
    o.done()
}
