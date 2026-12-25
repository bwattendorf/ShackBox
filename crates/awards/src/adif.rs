//! ADIF 3 for award records: a field tokenizer, a record reader and a
//! record writer.
//!
//! A field is `<NAME:length[:type]>value`; the length counts bytes. A
//! record ends with `<EOR>`, the header with `<EOH>`. Names are not case
//! sensitive. Text before the first tag and between fields is ignored.

use crate::{AwardQso, Field, QSL_CARD, QSL_EQSL, QSL_LOTW};
use logbook::adif::parse_mhz;

/// One piece of ADIF text.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Item<'a> {
    /// A field: name and value.
    Field(&'a [u8], &'a [u8]),
    /// End of header.
    Eoh,
    /// End of record.
    Eor,
}

/// Walks ADIF text tag by tag. Stops (returns `None`) at the end, or at a
/// tag it cannot read (no closing `>`, a bad length, a value running past
/// the end): a file cut short ends there.
pub struct Fields<'a> {
    data: &'a [u8],
    pos: usize,
}

impl<'a> Fields<'a> {
    pub fn new(data: &'a [u8]) -> Self {
        Fields { data, pos: 0 }
    }

    /// Bytes read so far: where the next tag search starts.
    pub fn pos(&self) -> usize {
        self.pos
    }
}

fn parse_u32(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 9 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0, |n, b| n * 10 + (b - b'0') as u32))
}

impl<'a> Iterator for Fields<'a> {
    type Item = Item<'a>;

    fn next(&mut self) -> Option<Item<'a>> {
        loop {
            let rest = self.data.get(self.pos..)?;
            let lt = rest.iter().position(|&b| b == b'<')?;
            let start = self.pos + lt + 1;
            let tag_rest = self.data.get(start..)?;
            let gt = tag_rest.iter().position(|&b| b == b'>')?;
            let tag = tag_rest.get(..gt)?;
            self.pos = start + gt + 1;
            let mut parts = tag.split(|&b| b == b':');
            let name = parts.next().unwrap_or(&[]);
            if name.eq_ignore_ascii_case(b"EOH") {
                return Some(Item::Eoh);
            }
            if name.eq_ignore_ascii_case(b"EOR") {
                return Some(Item::Eor);
            }
            let Some(len) = parts.next() else {
                // A tag with no length and not EOH/EOR (a stray "<" in
                // the header text, say): skip it.
                continue;
            };
            let len = parse_u32(len)? as usize;
            let end = self.pos.checked_add(len)?;
            let value = self.data.get(self.pos..end)?;
            self.pos = end;
            return Some(Item::Field(name, value));
        }
    }
}

/// Is a QSL status "confirmed"? ADIF's `Y`, and `V` (verified, import
/// only) which also means the card or record was received.
fn yes(v: &[u8]) -> bool {
    v.eq_ignore_ascii_case(b"Y") || v.eq_ignore_ascii_case(b"V")
}

/// Small number fields (DXCC, zones); anything else reads as 0.
fn small(v: &[u8]) -> u32 {
    parse_u32(v).unwrap_or(0)
}

/// Fill `q` from one field. False if the name is not one we keep.
pub fn apply(q: &mut AwardQso, name: &[u8], v: &[u8], st: &mut ReadState) -> bool {
    let is = |s: &str| name.eq_ignore_ascii_case(s.as_bytes());
    let b = &mut q.base;
    if is("CALL") {
        b.call.set_upper(v);
    } else if is("QSO_DATE") {
        b.date = parse_u32(v).unwrap_or(0);
    } else if is("TIME_ON") {
        b.time = match parse_u32(v) {
            Some(t) if v.len() == 4 => t * 100,
            Some(t) if v.len() == 6 => t,
            _ => 0,
        };
    } else if is("FREQ") {
        if let Some(hz) = parse_mhz(v) {
            b.set_freq(hz);
        }
    } else if is("BAND") {
        st.band.set_upper(v);
    } else if is("MODE") {
        st.mode.set_upper(v);
    } else if is("SUBMODE") {
        st.submode.set_upper(v);
    } else if is("RST_SENT") {
        b.rst_sent.set(v);
    } else if is("RST_RCVD") {
        b.rst_rcvd.set(v);
    } else if is("NAME") {
        b.name.set(v);
    } else if is("GRIDSQUARE") {
        b.grid.set_upper(v);
    } else if is("SIG") {
        st.sig_pota = v.eq_ignore_ascii_case(b"POTA");
    } else if is("SIG_INFO") {
        st.sig_info.set_upper(v);
    } else if is("MY_SIG") {
        st.my_sig_pota = v.eq_ignore_ascii_case(b"POTA");
    } else if is("MY_SIG_INFO") {
        st.my_sig_info.set_upper(v);
    } else if is("APP_SHACKBOX_ID") {
        q.id = parse_u32(v).unwrap_or(0);
    } else if is("DXCC") {
        q.dxcc = u16::try_from(small(v)).unwrap_or(0);
    } else if is("CQZ") {
        q.cqz = u8::try_from(small(v))
            .ok()
            .filter(|z| (1..=40).contains(z))
            .unwrap_or(0);
    } else if is("ITUZ") {
        q.ituz = u8::try_from(small(v))
            .ok()
            .filter(|z| (1..=90).contains(z))
            .unwrap_or(0);
    } else if is("CONT") {
        q.cont.set_upper(v);
    } else if is("STATE") {
        q.state.set_upper(v);
    } else if is("IOTA") {
        q.iota.set_upper(v);
    } else if is("POTA_REF") {
        q.pota.set_upper(v);
    } else if is("MY_POTA_REF") {
        q.my_pota.set_upper(v);
    } else if is("SOTA_REF") {
        q.sota.set_upper(v);
    } else if is("MY_SOTA_REF") {
        q.my_sota.set_upper(v);
    } else if is("VUCC_GRIDS") {
        q.vucc.set_upper(v);
    } else if is("PROP_MODE") {
        q.prop.set_upper(v);
    } else if is("SAT_NAME") {
        q.sat.set_upper(v);
    } else if is("QSL_RCVD") {
        set_flag(&mut q.qsl, QSL_CARD, yes(v));
    } else if is("LOTW_QSL_RCVD") {
        set_flag(&mut q.qsl, QSL_LOTW, yes(v));
    } else if is("EQSL_QSL_RCVD") {
        set_flag(&mut q.qsl, QSL_EQSL, yes(v));
    } else {
        return false;
    }
    true
}

fn set_flag(f: &mut u8, bit: u8, on: bool) {
    if on {
        *f |= bit;
    } else {
        *f &= !bit;
    }
}

/// What a record carries until its `<EOR>` settles it.
#[derive(Default)]
pub struct ReadState {
    band: Field<6>,
    /// MODE and SUBMODE as read (DIGITALVOICE is 12 characters).
    mode: Field<16>,
    submode: Field<16>,
    sig_pota: bool,
    my_sig_pota: bool,
    sig_info: Field<48>,
    my_sig_info: Field<48>,
}

/// Settle a record at its `<EOR>`: the band from the frequency or the BAND
/// field, and the POTA parks from SIG/SIG_INFO when POTA_REF was absent.
pub fn finish(q: &mut AwardQso, st: &ReadState) {
    if q.base.freq_hz != 0 && q.base.band.is_empty() {
        let f = q.base.freq_hz;
        q.base.set_freq(f);
    }
    if q.base.band.is_empty() {
        q.base.band.set_upper(st.band.as_bytes());
    }
    logbook::mode::from_adif(st.mode.as_bytes(), st.submode.as_bytes(), &mut q.base.mode);
    if q.pota.is_empty() && st.sig_pota {
        q.pota = st.sig_info;
    }
    if q.my_pota.is_empty() && st.my_sig_pota {
        q.my_pota = st.my_sig_info;
    }
    // The plain log record keeps the first park of each list.
    q.base.their_park.set_upper(first_item(q.pota.as_bytes()));
    q.base.my_park.set_upper(first_item(q.my_pota.as_bytes()));
}

fn first_item(list: &[u8]) -> &[u8] {
    list.split(|&b| b == b',').next().unwrap_or(&[])
}

/// Reads award records from ADIF text in memory.
pub struct Reader<'a> {
    fields: Fields<'a>,
}

impl<'a> Reader<'a> {
    pub fn new(data: &'a [u8]) -> Self {
        Reader {
            fields: Fields::new(data),
        }
    }

    /// The next record, or `None` at the end. A record with no `<EOR>` is
    /// not returned. Nothing is checked: the caller decides what counts.
    pub fn next_record(&mut self) -> Option<AwardQso> {
        let mut q = AwardQso::new();
        let mut st = ReadState::default();
        loop {
            match self.fields.next()? {
                Item::Eoh => {
                    q = AwardQso::new();
                    st = ReadState::default();
                }
                Item::Eor => {
                    finish(&mut q, &st);
                    return Some(q);
                }
                Item::Field(name, value) => {
                    apply(&mut q, name, value, &mut st);
                }
            }
        }
    }

    /// Bytes consumed so far (the end of the last record returned).
    pub fn pos(&self) -> usize {
        self.fields.pos()
    }
}

/// A writer into a caller's buffer. Running out of room is remembered.
pub(crate) struct Out<'a> {
    buf: &'a mut [u8],
    len: usize,
    full: bool,
}

impl<'a> Out<'a> {
    pub(crate) fn new(buf: &'a mut [u8]) -> Self {
        Out {
            buf,
            len: 0,
            full: false,
        }
    }

    pub(crate) fn bytes(&mut self, s: &[u8]) {
        let end = self.len + s.len();
        match self.buf.get_mut(self.len..end) {
            Some(dst) if !self.full => {
                dst.copy_from_slice(s);
                self.len = end;
            }
            _ => self.full = true,
        }
    }

    pub(crate) fn byte(&mut self, b: u8) {
        self.bytes(&[b]);
    }

    pub(crate) fn number(&mut self, n: u64, min_digits: usize) {
        let mut d = [b'0'; 20];
        let mut i = d.len();
        let mut n = n;
        while i > 0 && (n > 0 || d.len() - i < min_digits.max(1)) {
            i -= 1;
            d[i] = b'0' + (n % 10) as u8;
            n /= 10;
        }
        self.bytes(&d[i..]);
    }

    pub(crate) fn field(&mut self, name: &[u8], value: &[u8]) {
        if value.is_empty() {
            return;
        }
        self.byte(b'<');
        self.bytes(name);
        self.byte(b':');
        self.number(value.len() as u64, 1);
        self.byte(b'>');
        self.bytes(value);
        self.byte(b' ');
    }

    pub(crate) fn num_field(&mut self, name: &[u8], n: u64, min_digits: usize) {
        let mut d = [0u8; 20];
        let mut t = Out::new(&mut d);
        t.number(n, min_digits);
        let l = t.len;
        self.field(name, d.get(..l).unwrap_or(&[]));
    }

    pub(crate) fn len(&self) -> usize {
        self.len
    }

    pub(crate) fn is_full(&self) -> bool {
        self.full
    }

    pub(crate) fn done(self) -> Option<usize> {
        (!self.full).then_some(self.len)
    }
}

/// The file header (ADIF version and program). `None` if `out` is too
/// small.
pub fn write_header(out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    o.bytes(b"ShackBox log\n");
    o.field(b"ADIF_VER", b"3.1.4");
    o.field(b"PROGRAMID", b"ShackBox");
    o.bytes(b"<EOH>\n");
    o.done()
}

/// One record ending in a newline, with every award field that is set.
/// `my_call` is STATION_CALLSIGN (may be empty). `None` if `out` is too
/// small.
pub fn write_record(q: &AwardQso, my_call: &[u8], out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    write_into(&mut o, q, my_call);
    o.done()
}

pub(crate) fn write_into(o: &mut Out<'_>, q: &AwardQso, my_call: &[u8]) {
    let b = &q.base;
    o.field(b"CALL", b.call.as_bytes());
    o.num_field(b"QSO_DATE", b.date as u64, 8);
    o.num_field(b"TIME_ON", b.time as u64, 6);
    o.field(b"BAND", b.band.as_bytes());
    freq_mode(o, b);
    o.field(b"RST_SENT", b.rst_sent.as_bytes());
    o.field(b"RST_RCVD", b.rst_rcvd.as_bytes());
    o.field(b"NAME", b.name.as_bytes());
    o.field(b"GRIDSQUARE", b.grid.as_bytes());
    o.field(b"STATION_CALLSIGN", my_call);
    if q.dxcc != 0 {
        o.num_field(b"DXCC", q.dxcc as u64, 1);
    }
    if q.cqz != 0 {
        o.num_field(b"CQZ", q.cqz as u64, 1);
    }
    if q.ituz != 0 {
        o.num_field(b"ITUZ", q.ituz as u64, 1);
    }
    o.field(b"CONT", q.cont.as_bytes());
    o.field(b"STATE", q.state.as_bytes());
    o.field(b"IOTA", q.iota.as_bytes());
    o.field(b"POTA_REF", q.pota.as_bytes());
    o.field(b"MY_POTA_REF", q.my_pota.as_bytes());
    o.field(b"SOTA_REF", q.sota.as_bytes());
    o.field(b"MY_SOTA_REF", q.my_sota.as_bytes());
    o.field(b"VUCC_GRIDS", q.vucc.as_bytes());
    o.field(b"PROP_MODE", q.prop.as_bytes());
    o.field(b"SAT_NAME", q.sat.as_bytes());
    if q.qsl & QSL_CARD != 0 {
        o.field(b"QSL_RCVD", b"Y");
    }
    if q.qsl & QSL_LOTW != 0 {
        o.field(b"LOTW_QSL_RCVD", b"Y");
    }
    if q.qsl & QSL_EQSL != 0 {
        o.field(b"EQSL_QSL_RCVD", b"Y");
    }
    if q.id != 0 {
        o.num_field(b"APP_SHACKBOX_ID", q.id as u64, 1);
    }
    o.bytes(b"<EOR>\n");
}

/// FREQ (MHz, six decimals) when known, and the ADIF 3.1.8 MODE and
/// SUBMODE for the log's mode name.
fn freq_mode(o: &mut Out<'_>, b: &crate::Qso) {
    if b.freq_hz != 0 {
        let mut f = [0u8; 20];
        let mut t = Out::new(&mut f);
        t.number((b.freq_hz / 1_000_000) as u64, 1);
        t.byte(b'.');
        t.number((b.freq_hz % 1_000_000) as u64, 6);
        let l = t.len;
        o.field(b"FREQ", f.get(..l).unwrap_or(&[]));
    }
    let (mode, submode) = logbook::mode::to_adif(b.mode.as_bytes());
    o.field(b"MODE", mode);
    o.field(b"SUBMODE", submode);
}

/// Why TQSL could not sign a contact as it stands.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum TqslProblem {
    /// Not a call ([`crate::call::Call::parse`] refuses it).
    Call,
    /// No date, a date before LoTW's first (1945-11-01), or no valid time.
    DateTime,
    /// Neither a known band nor a frequency.
    Band,
    /// No mode.
    Mode,
    /// A satellite contact (`PROP_MODE` SAT) with no `SAT_NAME`.
    SatName,
    /// Made through a repeater, the internet, EchoLink or IRLP: the ARRL
    /// awards do not count it, so it is left out of the TQSL file.
    Relayed,
}

/// ARRL's LoTW "Propagation Mode" enumeration (adif.org / lotw.arrl.org,
/// read 2026-12-25). A PROP_MODE outside this set (LOS line-of-sight and
/// GWAVE ground-wave among them) is not written to the TQSL file. ECH and
/// IRL are listed here for completeness, but a contact that carries them is
/// relayed and so is left out of the file entirely ([`tqsl_ready`]).
const ARRL_PROP_MODES: [&[u8]; 16] = [
    b"AS", b"AUE", b"AUR", b"BS", b"ECH", b"EME", b"ES", b"F2", b"FAI", b"ION", b"IRL", b"MS",
    b"RS", b"SAT", b"TEP", b"TR",
];

/// The PROP_MODE to write for `q` in the TQSL file: its value when ARRL's
/// LoTW knows it, otherwise empty (the field is left out).
fn tqsl_prop_mode(q: &AwardQso) -> &[u8] {
    let p = q.prop.as_bytes();
    if ARRL_PROP_MODES.iter().any(|m| p.eq_ignore_ascii_case(m)) {
        p
    } else {
        &[]
    }
}

/// Can TQSL sign this contact? Checks the fields LoTW needs (call, UTC
/// date and time, band, mode, and the satellite name for a satellite
/// contact); the operator's own details (call sign certificate, grid,
/// zones) come from TQSL's station location, not from the file.
pub fn tqsl_ready(q: &AwardQso) -> Result<(), TqslProblem> {
    let b = &q.base;
    if q.relayed() {
        return Err(TqslProblem::Relayed);
    }
    if crate::call::Call::parse(b.call.as_bytes()).is_err() {
        return Err(TqslProblem::Call);
    }
    let (y, m, d) = (b.date / 10000, b.date / 100 % 100, b.date % 100);
    let (hh, mm, ss) = (b.time / 10000, b.time / 100 % 100, b.time % 100);
    if b.date < 19451101
        || y > 9999
        || !(1..=12).contains(&m)
        || !(1..=31).contains(&d)
        || hh > 23
        || mm > 59
        || ss > 59
    {
        return Err(TqslProblem::DateTime);
    }
    if b.band.is_empty() && b.freq_hz == 0 {
        return Err(TqslProblem::Band);
    }
    if b.mode.is_empty() {
        return Err(TqslProblem::Mode);
    }
    if q.satellite() && q.sat.is_empty() {
        return Err(TqslProblem::SatName);
    }
    Ok(())
}

/// One record for TQSL (ARRL's signing program) ending in a newline:
/// only the fields LoTW uses (CALL, QSO_DATE, TIME_ON, BAND, FREQ, MODE,
/// SUBMODE, PROP_MODE, SAT_NAME, and STATION_CALLSIGN when `my_call` is
/// given, which TQSL checks against the certificate). PROP_MODE is written
/// only when it is one of ARRL's LoTW enumeration ([`ARRL_PROP_MODES`]);
/// LOS, GWAVE and any other value are left out. (Relayed contacts never
/// reach here: the export leaves them out, see [`tqsl_ready`].) Nothing is signed
/// here: TQSL signs the file with the operator's own certificate on the
/// PC. `None` if `out` is too small.
pub fn write_tqsl_record(q: &AwardQso, my_call: &[u8], out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    let b = &q.base;
    o.field(b"CALL", b.call.as_bytes());
    o.num_field(b"QSO_DATE", b.date as u64, 8);
    o.num_field(b"TIME_ON", b.time as u64, 6);
    o.field(b"BAND", b.band.as_bytes());
    freq_mode(&mut o, b);
    o.field(b"PROP_MODE", tqsl_prop_mode(q));
    o.field(b"SAT_NAME", q.sat.as_bytes());
    o.field(b"STATION_CALLSIGN", my_call);
    o.bytes(b"<EOR>\n");
    o.done()
}
