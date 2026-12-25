//! PSKReporter's IPFIX datagram.
//!
//! Rebuilt from the rules on PSKReporter's developer page: a 16-byte
//! message header (version 10, length, export time, sequence number, a
//! random identifier), the record format descriptors (IPFIX templates,
//! enterprise 30351), one receiver record, then the sender records. All
//! integers are big-endian; strings are one length byte then the bytes
//! (at most 254); every set is padded with zeros to a multiple of four.

/// PSKReporter's IPFIX enterprise number.
pub const ENTERPRISE: u32 = 30351;
/// Largest datagram we build: fits a 1500-byte MTU with IP and UDP headers.
pub const MAX_DATAGRAM: usize = 1400;
/// Longest string a field may carry (the page's limit).
pub const MAX_STR: usize = 254;
/// Template id of the receiver record (call, locator, software).
pub const RX_TEMPLATE: u16 = 0x9992;
/// Template id of the receiver record with antenna information.
pub const RX_TEMPLATE_ANT: u16 = 0x9990;
/// Message header length.
pub const HEADER_LEN: usize = 16;
/// informationSource: automatically extracted (the only value that counts).
pub const SOURCE_AUTOMATIC: u8 = 1;
/// informationSource bit marking a test transmission.
pub const SOURCE_TEST: u8 = 0x80;

// Field ids (enterprise 30351 unless noted).
const F_SENDER_CALL: u16 = 1;
const F_RECEIVER_CALL: u16 = 2;
const F_SENDER_LOC: u16 = 3;
const F_RECEIVER_LOC: u16 = 4;
const F_FREQUENCY: u16 = 5;
const F_SNR: u16 = 6;
const F_SOFTWARE: u16 = 8;
const F_ANTENNA: u16 = 9;
const F_MODE: u16 = 10;
const F_SOURCE: u16 = 11;
/// flowStartSeconds, a standard IPFIX element (no enterprise bit).
const IE_FLOW_START_SECONDS: u16 = 150;
const VARIABLE: u16 = 0xFFFF;

/// Encoding failures.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Error {
    /// The output buffer is too small.
    TooSmall,
    /// A string is too long or has bytes other than printable ASCII.
    BadString,
}

/// Which sender record format a record uses.
///
/// `Basic` and `Loc` are standard descriptors from the page (with our own
/// template ids). `Snr` and `SnrLoc` carry an SNR without an IMD: the
/// page's SNR descriptor pairs the SNR with an IMD attribute we do not
/// measure, and PSKReporter's author confirmed (to Bruce by email,
/// 2026-12-24) that the right thing is to send that template with the IMD
/// attribute simply left out, which is exactly these. The reporter still
/// uses them only when turned on (SNR is off by default).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Layout {
    /// call, frequency, mode, informationSource, flowStartSeconds
    Basic,
    /// the same plus senderLocator (before the time)
    Loc,
    /// call, frequency, sNR, mode, informationSource, flowStartSeconds
    Snr,
    /// the same plus senderLocator (before the time)
    SnrLoc,
}

impl Layout {
    /// Every layout, in the order sets are written.
    pub const ALL: [Layout; 4] = [Layout::Basic, Layout::Loc, Layout::Snr, Layout::SnrLoc];

    /// The template id linking this layout's descriptor and data set.
    pub const fn template_id(self) -> u16 {
        match self {
            Layout::Basic => 0x9993,
            Layout::Loc => 0x9994,
            Layout::Snr => 0x9995,
            Layout::SnrLoc => 0x9996,
        }
    }

    /// Does the record carry the sender's locator?
    pub const fn has_loc(self) -> bool {
        matches!(self, Layout::Loc | Layout::SnrLoc)
    }

    /// Does the record carry an SNR?
    pub const fn has_snr(self) -> bool {
        matches!(self, Layout::Snr | Layout::SnrLoc)
    }

    /// The layout for a record with or without a locator and SNR.
    pub const fn pick(loc: bool, snr: bool) -> Layout {
        match (loc, snr) {
            (false, false) => Layout::Basic,
            (true, false) => Layout::Loc,
            (false, true) => Layout::Snr,
            (true, true) => Layout::SnrLoc,
        }
    }

    /// Number of fields in the descriptor.
    const fn field_count(self) -> u16 {
        5 + self.has_loc() as u16 + self.has_snr() as u16
    }

    /// Length of this layout's template set.
    pub const fn template_len(self) -> usize {
        // set header 4, template header 4, enterprise fields 8 each,
        // flowStartSeconds 4; always a multiple of four
        8 + 8 * (self.field_count() as usize - 1) + 4
    }
}

/// The receiving station (one record in every datagram).
#[derive(Clone, Copy, Debug)]
pub struct Receiver<'a> {
    /// The operator's call sign.
    pub call: &'a str,
    /// The operator's locator (4 or 6 characters).
    pub locator: &'a str,
    /// Decoding software name and version.
    pub software: &'a str,
    /// Free text about the antenna, if the operator gave one.
    pub antenna: Option<&'a str>,
}

/// One station heard.
#[derive(Clone, Copy, Debug)]
pub struct Sender<'a> {
    /// The call sign heard (the whole string, prefixes and suffixes too).
    pub call: &'a str,
    /// Frequency of the signal in Hz.
    pub freq_hz: u32,
    /// SNR in dB, if the layout carries one.
    pub snr: i8,
    /// ADIF MODE or SUBMODE.
    pub mode: &'a str,
    /// informationSource byte.
    pub source: u8,
    /// The sender's locator, if the layout carries one.
    pub locator: &'a str,
    /// Start of the transmission, Unix seconds.
    pub start: u32,
}

/// A bounded writer over the caller's buffer.
pub struct Writer<'a> {
    buf: &'a mut [u8],
    n: usize,
}

impl<'a> Writer<'a> {
    /// Write into `buf`, at most [`MAX_DATAGRAM`] bytes of it.
    pub fn new(buf: &'a mut [u8]) -> Self {
        Self { buf, n: 0 }
    }

    /// Bytes written so far.
    pub fn len(&self) -> usize {
        self.n
    }

    /// Nothing written yet?
    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    fn cap(&self) -> usize {
        self.buf.len().min(MAX_DATAGRAM)
    }

    fn put(&mut self, bytes: &[u8]) -> Result<(), Error> {
        let end = self.n.checked_add(bytes.len()).ok_or(Error::TooSmall)?;
        if end > self.cap() {
            return Err(Error::TooSmall);
        }
        let dst = self.buf.get_mut(self.n..end).ok_or(Error::TooSmall)?;
        dst.copy_from_slice(bytes);
        self.n = end;
        Ok(())
    }

    fn u8(&mut self, v: u8) -> Result<(), Error> {
        self.put(&[v])
    }

    fn u16(&mut self, v: u16) -> Result<(), Error> {
        self.put(&v.to_be_bytes())
    }

    fn u32(&mut self, v: u32) -> Result<(), Error> {
        self.put(&v.to_be_bytes())
    }

    fn set_u16(&mut self, at: usize, v: u16) -> Result<(), Error> {
        let dst = self.buf.get_mut(at..at + 2).ok_or(Error::TooSmall)?;
        dst.copy_from_slice(&v.to_be_bytes());
        Ok(())
    }

    fn pad4(&mut self) -> Result<(), Error> {
        while !self.n.is_multiple_of(4) {
            self.u8(0)?;
        }
        Ok(())
    }

    fn string(&mut self, s: &str) -> Result<(), Error> {
        let b = s.as_bytes();
        if !string_ok(s) {
            return Err(Error::BadString);
        }
        // string_ok keeps the length within 254
        self.u8(b.len() as u8)?;
        self.put(b)
    }

    fn field(&mut self, id: u16, len: u16) -> Result<(), Error> {
        self.u16(0x8000 | id)?;
        self.u16(len)?;
        self.u32(ENTERPRISE)
    }

    /// Start a set; returns where its length goes.
    fn set_start(&mut self, id: u16) -> Result<usize, Error> {
        let at = self.n;
        self.u16(id)?;
        self.u16(0)?;
        Ok(at)
    }

    /// Pad the set and fill in its length.
    fn set_end(&mut self, at: usize) -> Result<(), Error> {
        self.pad4()?;
        let len = u16::try_from(self.n - at).map_err(|_| Error::TooSmall)?;
        self.set_u16(at + 2, len)
    }

    /// The message header; the length is filled in by [`Writer::finish`].
    pub fn header(&mut self, export_time: u32, seq: u32, ident: u32) -> Result<(), Error> {
        self.u16(10)?;
        self.u16(0)?;
        self.u32(export_time)?;
        self.u32(seq)?;
        self.u32(ident)
    }

    /// The receiver's record format descriptor (an options template).
    pub fn receiver_template(&mut self, antenna: bool) -> Result<(), Error> {
        let at = self.set_start(3)?;
        self.u16(if antenna {
            RX_TEMPLATE_ANT
        } else {
            RX_TEMPLATE
        })?;
        self.u16(if antenna { 4 } else { 3 })?;
        self.u16(1)?; // scope field count
        self.field(F_RECEIVER_CALL, VARIABLE)?;
        self.field(F_RECEIVER_LOC, VARIABLE)?;
        self.field(F_SOFTWARE, VARIABLE)?;
        if antenna {
            self.field(F_ANTENNA, VARIABLE)?;
        }
        self.set_end(at)
    }

    /// A sender layout's record format descriptor.
    pub fn sender_template(&mut self, l: Layout) -> Result<(), Error> {
        let at = self.set_start(2)?;
        self.u16(l.template_id())?;
        self.u16(l.field_count())?;
        self.field(F_SENDER_CALL, VARIABLE)?;
        self.field(F_FREQUENCY, 4)?;
        if l.has_snr() {
            self.field(F_SNR, 1)?;
        }
        self.field(F_MODE, VARIABLE)?;
        self.field(F_SOURCE, 1)?;
        if l.has_loc() {
            self.field(F_SENDER_LOC, VARIABLE)?;
        }
        self.u16(IE_FLOW_START_SECONDS)?;
        self.u16(4)?;
        self.set_end(at)
    }

    /// The receiver record (as its own set).
    pub fn receiver(&mut self, r: &Receiver<'_>) -> Result<(), Error> {
        let at = self.set_start(if r.antenna.is_some() {
            RX_TEMPLATE_ANT
        } else {
            RX_TEMPLATE
        })?;
        self.string(r.call)?;
        self.string(r.locator)?;
        self.string(r.software)?;
        if let Some(a) = r.antenna {
            self.string(a)?;
        }
        self.set_end(at)
    }

    /// Start a set of sender records of one layout.
    pub fn senders_start(&mut self, l: Layout) -> Result<usize, Error> {
        self.set_start(l.template_id())
    }

    /// One sender record in the open set.
    pub fn sender(&mut self, l: Layout, s: &Sender<'_>) -> Result<(), Error> {
        self.string(s.call)?;
        self.u32(s.freq_hz)?;
        if l.has_snr() {
            self.put(&s.snr.to_be_bytes())?;
        }
        self.string(s.mode)?;
        self.u8(s.source)?;
        if l.has_loc() {
            self.string(s.locator)?;
        }
        self.u32(s.start)
    }

    /// Close a set of sender records.
    pub fn senders_end(&mut self, at: usize) -> Result<(), Error> {
        self.set_end(at)
    }

    /// Fill in the message length; returns it.
    pub fn finish(&mut self) -> Result<usize, Error> {
        let len = u16::try_from(self.n).map_err(|_| Error::TooSmall)?;
        self.set_u16(2, len)?;
        Ok(self.n)
    }
}

/// Printable ASCII, at most [`MAX_STR`] bytes.
pub fn string_ok(s: &str) -> bool {
    s.len() <= MAX_STR && s.bytes().all(|c| (0x20..0x7F).contains(&c))
}

/// Bytes a string field takes.
pub const fn string_len(s: &str) -> usize {
    1 + s.len()
}

/// Bytes one sender record takes (no padding).
pub fn sender_len(l: Layout, s: &Sender<'_>) -> usize {
    string_len(s.call)
        + 4
        + l.has_snr() as usize
        + string_len(s.mode)
        + 1
        + if l.has_loc() {
            string_len(s.locator)
        } else {
            0
        }
        + 4
}

/// Bytes the receiver record's set takes (with padding).
pub fn receiver_set_len(r: &Receiver<'_>) -> usize {
    let raw = 4
        + string_len(r.call)
        + string_len(r.locator)
        + string_len(r.software)
        + r.antenna.map_or(0, string_len);
    round4(raw)
}

/// Bytes the receiver template set takes.
pub const fn receiver_template_len(antenna: bool) -> usize {
    if antenna {
        44
    } else {
        36
    }
}

/// Round up to a multiple of four.
pub const fn round4(n: usize) -> usize {
    (n + 3) & !3
}

/// A whole datagram in one call: header, the receiver template and the
/// given sender templates if `templates`, the receiver record, then one
/// set per layout (in [`Layout::ALL`] order) of the records whose layout
/// is that one. Returns the length.
pub fn datagram(
    out: &mut [u8],
    export_time: u32,
    seq: u32,
    ident: u32,
    templates: Option<&[Layout]>,
    rx: &Receiver<'_>,
    records: &[(Layout, Sender<'_>)],
) -> Result<usize, Error> {
    let mut w = Writer::new(out);
    w.header(export_time, seq, ident)?;
    if let Some(ts) = templates {
        w.receiver_template(rx.antenna.is_some())?;
        for l in ts {
            w.sender_template(*l)?;
        }
    }
    w.receiver(rx)?;
    for l in Layout::ALL {
        if !records.iter().any(|(rl, _)| *rl == l) {
            continue;
        }
        let at = w.senders_start(l)?;
        for (_, s) in records.iter().filter(|(rl, _)| *rl == l) {
            w.sender(l, s)?;
        }
        w.senders_end(at)?;
    }
    w.finish()
}
