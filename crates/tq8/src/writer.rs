//! The signed `.tq8` writer: the ADIF-like records the ARRL logbook
//! service reads, streamed through the gzip-of-stored-blocks wrapper to a
//! [`Sink`] (docs/LOGGING_DESIGN.md B4.2). It builds the exact string that
//! is signed, checks the refusals the service applies, signs with the
//! certificate's RSA key over SHA-1, and writes the record.
//!
//! The one place that names the tSTATION field tags and the signature tag
//! is the tables here; the exact spelling of a few is to be settled
//! against a file a real TQSL makes (the host tool's `compare` does that),
//! so they are gathered here and nowhere else.

use crate::cert::{CertInfo, Date};
use crate::gzip::GzipStored;
use crate::rsa::RsaPrivate;
use crate::{base64, sha1, Error, Result, Sink};

/// A station location. Empty fields are left out of the signature and the
/// record. The field order here is the order the signature uses.
#[derive(Clone, Copy, Default, PartialEq, Eq)]
pub struct Location<'a> {
    pub au_state: &'a str,
    pub ca_province: &'a str,
    pub ca_us_park: &'a str,
    pub cn_province: &'a str,
    pub cqz: &'a str,
    pub dx_us_park: &'a str,
    pub fi_kunta: &'a str,
    pub gridsquare: &'a str,
    pub iota: &'a str,
    pub ituz: &'a str,
    pub ja_city_gun_ku: &'a str,
    pub ja_prefecture: &'a str,
    pub ru_oblast: &'a str,
    pub us_county: &'a str,
    pub us_park: &'a str,
    pub us_state: &'a str,
}

/// One contact. `mode` is a ShackBox mode name; it is mapped to the
/// logbook service's own mode name (FT4, not MFSK) before it is signed and
/// written.
#[derive(Clone, Copy, Default)]
pub struct Contact<'a> {
    pub call: &'a str,
    pub band: &'a str,
    pub band_rx: &'a str,
    pub freq: &'a str,
    pub freq_rx: &'a str,
    pub mode: &'a str,
    pub prop_mode: &'a str,
    pub qso_date: &'a str, // YYYY-MM-DD
    pub qso_time: &'a str, // HH:MM:SSZ
    pub sat_name: &'a str,
}

/// The propagation modes the logbook service knows.
const PROP_MODES: &[&str] = &[
    "AS", "AUE", "AUR", "BS", "ECH", "EME", "ES", "F2", "FAI", "ION", "IRL", "MS", "RS", "SAT",
    "TEP", "TR",
];

/// ShackBox mode name -> the logbook service's mode name. Provisional
/// until settled against a real file; an unknown mode is refused.
const MODE_MAP: &[(&str, &str)] = &[
    ("FT8", "FT8"),
    ("FT4", "FT4"),
    ("JT65", "JT65"),
    ("JT9", "JT9"),
    ("MSK144", "MSK144"),
    ("FST4", "FST4"),
    ("FST4W", "FST4W"),
    ("CW", "CW"),
    ("RTTY", "RTTY"),
    ("PSK31", "PSK31"),
    ("PSK63", "PSK63"),
    ("PSK125", "PSK125"),
    ("OLIVIA", "OLIVIA"),
    ("HELL", "HELL"),
    ("SSTV", "SSTV"),
    ("SSB", "SSB"),
    ("USB", "SSB"),
    ("LSB", "SSB"),
    ("FM", "FM"),
    ("AM", "AM"),
    // the names `logbook::service_mode` gives that are not a mode of ours:
    // D-STAR, DMR, C4FM ... are DIGITALVOICE, JS8 is DATA
    ("DIGITALVOICE", "DIGITALVOICE"),
    ("DATA", "DATA"),
    ("Q65", "Q65"),
    ("PACKET", "PACKET"),
    ("ARDOP", "ARDOP"),
    ("FAX", "FAX"),
    ("WSPR", "WSPR"),
];

/// Map a ShackBox mode to the logbook service's mode name.
pub fn service_mode(mode: &str) -> Result<&'static str> {
    for (k, v) in MODE_MAP {
        if eq_ascii_upper(mode, k) {
            return Ok(v);
        }
    }
    Err(Error::UnknownMode)
}

fn eq_ascii_upper(a: &str, b: &str) -> bool {
    a.eq_ignore_ascii_case(b)
}

/// A call sign must have a letter and a digit, be 3..=16 of `A-Z 0-9 /`,
/// and not start or end with `/`.
pub fn valid_call(call: &str) -> bool {
    let c = call.trim();
    let n = c.len();
    if !(3..=16).contains(&n) {
        return false;
    }
    let b = c.as_bytes();
    if b.first() == Some(&b'/') || b.last() == Some(&b'/') {
        return false;
    }
    let mut letter = false;
    let mut digit = false;
    for &ch in b {
        let u = ch.to_ascii_uppercase();
        match u {
            b'A'..=b'Z' => letter = true,
            b'0'..=b'9' => digit = true,
            b'/' => {}
            _ => return false,
        }
    }
    letter && digit
}

fn trim(s: &str) -> &str {
    s.trim_matches(|c: char| c == ' ' || c == '\t' || c == '\r' || c == '\n')
}

/// Build the exact string that is signed for a contact: the location's
/// values then the contact's values, in the fixed order, empties skipped,
/// each trimmed, the whole upper-cased. `mapped_mode` is the already-mapped
/// mode. Writes into `out`, returns its length.
pub fn build_signdata(
    loc: &Location,
    contact: &Contact,
    mapped_mode: &str,
    out: &mut [u8],
) -> Result<usize> {
    let mut n = 0usize;
    let mut push = |s: &str, n: &mut usize| -> Result<()> {
        let t = trim(s);
        for &b in t.as_bytes() {
            *out.get_mut(*n).ok_or(Error::OutputTooSmall)? = b.to_ascii_uppercase();
            *n += 1;
        }
        Ok(())
    };
    // location order
    push(loc.au_state, &mut n)?;
    push(loc.ca_province, &mut n)?;
    push(loc.ca_us_park, &mut n)?;
    push(loc.cn_province, &mut n)?;
    push(loc.cqz, &mut n)?;
    push(loc.dx_us_park, &mut n)?;
    push(loc.fi_kunta, &mut n)?;
    push(loc.gridsquare, &mut n)?;
    push(loc.iota, &mut n)?;
    push(loc.ituz, &mut n)?;
    push(loc.ja_city_gun_ku, &mut n)?;
    push(loc.ja_prefecture, &mut n)?;
    push(loc.ru_oblast, &mut n)?;
    push(loc.us_county, &mut n)?;
    push(loc.us_park, &mut n)?;
    push(loc.us_state, &mut n)?;
    // contact order
    push(contact.band, &mut n)?;
    push(contact.band_rx, &mut n)?;
    push(contact.call, &mut n)?;
    push(contact.freq, &mut n)?;
    push(contact.freq_rx, &mut n)?;
    push(mapped_mode, &mut n)?;
    push(contact.prop_mode, &mut n)?;
    push(contact.qso_date, &mut n)?;
    push(contact.qso_time, &mut n)?;
    push(contact.sat_name, &mut n)?;
    Ok(n)
}

/// Check the refusals for a contact against the certificate, and return
/// the mapped mode. The order of checks matches the error a caller shows.
pub fn check_contact<'c>(cert: &CertInfo, contact: &Contact<'c>) -> Result<&'static str> {
    let mode = service_mode(contact.mode)?;
    if !valid_call(contact.call) {
        return Err(Error::BadCall);
    }
    let pm = trim(contact.prop_mode);
    if !pm.is_empty() && !PROP_MODES.iter().any(|m| eq_ascii_upper(pm, m)) {
        return Err(Error::BadPropMode);
    }
    let sat = !trim(contact.sat_name).is_empty();
    let is_sat = eq_ascii_upper(pm, "SAT");
    if sat != is_sat {
        return Err(Error::SatMismatch);
    }
    let date = parse_iso(trim(contact.qso_date)).ok_or(Error::BadInput)?;
    cert.valid_on(date)?;
    Ok(mode)
}

fn parse_iso(s: &str) -> Option<Date> {
    let b = s.as_bytes();
    if b.len() != 10 || b.get(4) != Some(&b'-') || b.get(7) != Some(&b'-') {
        return None;
    }
    let d2 = |i: usize| -> Option<u16> {
        let h = *b.get(i)?;
        let l = *b.get(i + 1)?;
        if !h.is_ascii_digit() || !l.is_ascii_digit() {
            return None;
        }
        Some(((h - b'0') as u16) * 10 + (l - b'0') as u16)
    };
    let y = d2(0)? * 100 + d2(2)?;
    let m = d2(5)? as u8;
    let dd = d2(8)? as u8;
    if m == 0 || m > 12 || dd == 0 || dd > 31 {
        return None;
    }
    Some(Date { y, m, d: dd })
}

/// Write `n` as decimal ASCII into `out`, returning the length.
fn itoa(mut n: usize, out: &mut [u8]) -> usize {
    if n == 0 {
        if let Some(c) = out.first_mut() {
            *c = b'0';
        }
        return 1;
    }
    let mut tmp = [0u8; 20];
    let mut i = 0;
    while n > 0 {
        tmp[i] = b'0' + (n % 10) as u8;
        n /= 10;
        i += 1;
    }
    for j in 0..i {
        if let Some(c) = out.get_mut(j) {
            *c = tmp[i - 1 - j];
        }
    }
    i
}

/// Streams a `.tq8` to a sink.
pub struct TqWriter<'s, S: Sink> {
    gz: GzipStored<'s, S>,
    station_uid: u32,
    have_loc: bool,
    last_loc: [u8; 512], // packed copy of the last location for change test
    last_loc_len: usize,
}

impl<'s, S: Sink> TqWriter<'s, S> {
    pub fn new(sink: &'s mut S) -> Self {
        TqWriter {
            gz: GzipStored::new(sink),
            station_uid: 0,
            have_loc: false,
            last_loc: [0u8; 512],
            last_loc_len: 0,
        }
    }

    fn field(&mut self, name: &str, typ: Option<u8>, value: &[u8]) -> Result<()> {
        let mut hdr = [0u8; 48];
        let mut p = 0usize;
        hdr[p] = b'<';
        p += 1;
        for &b in name.as_bytes() {
            *hdr.get_mut(p).ok_or(Error::BadInput)? = b;
            p += 1;
        }
        hdr[p] = b':';
        p += 1;
        let mut num = [0u8; 20];
        let ln = itoa(value.len(), &mut num);
        for &b in num.get(..ln).ok_or(Error::BadInput)? {
            *hdr.get_mut(p).ok_or(Error::BadInput)? = b;
            p += 1;
        }
        if let Some(t) = typ {
            hdr[p] = b':';
            p += 1;
            hdr[p] = t;
            p += 1;
        }
        hdr[p] = b'>';
        p += 1;
        self.gz.write(hdr.get(..p).ok_or(Error::BadInput)?)?;
        self.gz.write(value)?;
        self.gz.write(b"\n")
    }

    fn eor(&mut self) -> Result<()> {
        self.gz.write(b"<eor>\n")
    }

    /// Write the TQSL_IDENT line.
    pub fn ident(&mut self, ident: &str) -> Result<()> {
        self.field("TQSL_IDENT", None, ident.as_bytes())
    }

    /// Write the tCERT record for a certificate (DER), as base64 with
    /// 64-character lines.
    pub fn cert(&mut self, cert_der: &[u8]) -> Result<()> {
        self.gz.write(b"<Rec_Type:5>tCERT\n")?;
        self.field("CERT_UID", None, b"1")?;
        // base64 the DER with 64-char lines.
        let mut b64 = [0u8; 8192];
        let n = base64::encode_wrapped(cert_der, &mut b64, 64)?;
        self.field("CERTIFICATE", None, b64.get(..n).ok_or(Error::BadInput)?)?;
        self.eor()
    }

    /// If `loc` differs from the last one written, write a new tSTATION
    /// record and advance the station UID. Returns the current UID.
    fn ensure_station(&mut self, cert: &CertInfo, loc: &Location) -> Result<u32> {
        let mut packed = [0u8; 512];
        let plen = pack_loc(loc, &mut packed)?;
        let changed = !self.have_loc
            || self.last_loc_len != plen
            || self.last_loc.get(..plen) != packed.get(..plen);
        if changed {
            self.station_uid += 1;
            self.write_station(cert, loc)?;
            self.last_loc
                .get_mut(..plen)
                .ok_or(Error::BadInput)?
                .copy_from_slice(packed.get(..plen).ok_or(Error::BadInput)?);
            self.last_loc_len = plen;
            self.have_loc = true;
        }
        Ok(self.station_uid)
    }

    fn write_station(&mut self, cert: &CertInfo, loc: &Location) -> Result<()> {
        self.gz.write(b"<Rec_Type:8>tSTATION\n")?;
        let mut num = [0u8; 20];
        let ln = itoa(self.station_uid as usize, &mut num);
        self.field("STATION_UID", None, num.get(..ln).ok_or(Error::BadInput)?)?;
        self.field("CERT_UID", None, b"1")?;
        if let Some(call) = cert.call {
            self.field("CALL", None, call)?;
        }
        if let Some(dxcc) = cert.dxcc {
            let mut d = [0u8; 20];
            let dl = itoa(dxcc as usize, &mut d);
            self.field("DXCC", None, d.get(..dl).ok_or(Error::BadInput)?)?;
        }
        // Location fields (same tags as the signature uses).
        for (name, val) in loc_fields(loc) {
            let t = trim(val);
            if !t.is_empty() {
                self.field(name, None, t.as_bytes())?;
            }
        }
        self.eor()
    }

    /// Check, sign and write one contact. The station record is written
    /// first if the location changed. Returns the specific refusal on a bad
    /// contact (nothing is written for it then).
    pub fn contact(
        &mut self,
        key: &RsaPrivate,
        cert: &CertInfo,
        loc: &Location,
        contact: &Contact,
    ) -> Result<()> {
        let mode = check_contact(cert, contact)?;
        let mut sd = [0u8; 1024];
        let sdlen = build_signdata(loc, contact, mode, &mut sd)?;
        let signdata = sd.get(..sdlen).ok_or(Error::BadInput)?;
        let hash = sha1::sha1(signdata);
        let mut sig = [0u8; 256];
        let siglen = key.sign_sha1(&hash, &mut sig)?;
        let mut sigb64 = [0u8; 400];
        let bl = base64::encode(sig.get(..siglen).ok_or(Error::BadInput)?, &mut sigb64)?;

        let uid = self.ensure_station(cert, loc)?;

        self.gz.write(b"<Rec_Type:8>tCONTACT\n")?;
        let mut num = [0u8; 20];
        let ln = itoa(uid as usize, &mut num);
        self.field("STATION_UID", None, num.get(..ln).ok_or(Error::BadInput)?)?;
        self.field("CALL", None, contact.call.as_bytes())?;
        self.field("BAND", None, contact.band.as_bytes())?;
        self.field("MODE", None, mode.as_bytes())?;
        self.opt_field("FREQ", contact.freq)?;
        self.opt_field("FREQ_RX", contact.freq_rx)?;
        self.opt_field("PROP_MODE", contact.prop_mode)?;
        self.opt_field("SAT_NAME", contact.sat_name)?;
        self.opt_field("BAND_RX", contact.band_rx)?;
        self.field("QSO_DATE", None, contact.qso_date.as_bytes())?;
        self.field("QSO_TIME", None, contact.qso_time.as_bytes())?;
        self.field(
            "SIGN_LOTW_V2.0",
            Some(b'6'),
            sigb64.get(..bl).ok_or(Error::BadInput)?,
        )?;
        self.field("SIGNDATA", None, signdata)?;
        self.eor()
    }

    fn opt_field(&mut self, name: &str, value: &str) -> Result<()> {
        let t = trim(value);
        if t.is_empty() {
            Ok(())
        } else {
            self.field(name, None, t.as_bytes())
        }
    }

    /// Finish the gzip stream.
    pub fn finish(self) -> Result<()> {
        self.gz.finish()
    }
}

/// The tSTATION location fields, paired with their tag, in the signature
/// order (the one table that names them).
fn loc_fields<'a>(loc: &Location<'a>) -> [(&'static str, &'a str); 16] {
    [
        ("AU_STATE", loc.au_state),
        ("CA_PROVINCE", loc.ca_province),
        ("CA_US_PARK", loc.ca_us_park),
        ("CN_PROVINCE", loc.cn_province),
        ("CQZ", loc.cqz),
        ("DX_US_PARK", loc.dx_us_park),
        ("FI_KUNTA", loc.fi_kunta),
        ("GRIDSQUARE", loc.gridsquare),
        ("IOTA", loc.iota),
        ("ITUZ", loc.ituz),
        ("JA_CITY_GUN_KU", loc.ja_city_gun_ku),
        ("JA_PREFECTURE", loc.ja_prefecture),
        ("RU_OBLAST", loc.ru_oblast),
        ("US_COUNTY", loc.us_county),
        ("US_PARK", loc.us_park),
        ("US_STATE", loc.us_state),
    ]
}

/// Pack a location's fields (trimmed) with separators for a change test.
fn pack_loc(loc: &Location, out: &mut [u8]) -> Result<usize> {
    let mut n = 0;
    for (_, v) in loc_fields(loc) {
        for &b in trim(v).as_bytes() {
            *out.get_mut(n).ok_or(Error::OutputTooSmall)? = b;
            n += 1;
        }
        *out.get_mut(n).ok_or(Error::OutputTooSmall)? = 0;
        n += 1;
    }
    Ok(n)
}

// --- Reading fields back (for the host tool's unpack / compare) -------------

/// One ADIF-style field read from decompressed `.tq8` text.
pub struct Field<'a> {
    pub name: &'a [u8],
    pub value: &'a [u8],
    /// True for `<eor>` / `<eoh>` (no value).
    pub is_marker: bool,
}

/// Reads ADIF-style fields from decompressed text.
pub struct FieldReader<'a> {
    buf: &'a [u8],
    pos: usize,
}

impl<'a> FieldReader<'a> {
    pub fn new(buf: &'a [u8]) -> Self {
        FieldReader { buf, pos: 0 }
    }

    pub fn next_field(&mut self) -> Option<Result<Field<'a>>> {
        // Skip to the next '<'.
        while self.pos < self.buf.len() && self.buf.get(self.pos) != Some(&b'<') {
            self.pos += 1;
        }
        if self.pos >= self.buf.len() {
            return None;
        }
        let start = self.pos + 1;
        let close = match find(self.buf, start, b'>') {
            Some(c) => c,
            None => return Some(Err(Error::BadInput)),
        };
        let tag = self.buf.get(start..close)?;
        self.pos = close + 1;
        // tag is NAME, NAME:LEN or NAME:LEN:TYPE
        let mut parts = tag.split(|&b| b == b':');
        let name = parts.next().unwrap_or(&[]);
        match parts.next() {
            None => Some(Ok(Field {
                name,
                value: &[],
                is_marker: true,
            })),
            Some(lenb) => {
                let len = match ascii_usize(lenb) {
                    Some(l) => l,
                    None => return Some(Err(Error::BadInput)),
                };
                let vstart = self.pos;
                let vend = vstart.checked_add(len)?;
                let value = match self.buf.get(vstart..vend) {
                    Some(v) => v,
                    None => return Some(Err(Error::BadInput)),
                };
                self.pos = vend;
                Some(Ok(Field {
                    name,
                    value,
                    is_marker: false,
                }))
            }
        }
    }
}

/// The certificate (DER) in the text of a `.tq8` that this module wrote, into
/// `out`; its length. A file with none, or with more than one, has no answer.
pub fn file_cert(text: &[u8], out: &mut [u8]) -> Result<usize> {
    let mut r = FieldReader::new(text);
    let mut found = None;
    while let Some(f) = r.next_field() {
        let f = f?;
        if !f.is_marker
            && f.name.eq_ignore_ascii_case(b"CERTIFICATE")
            && found.replace(f.value).is_some()
        {
            return Err(Error::BadInput);
        }
    }
    base64::decode(found.ok_or(Error::BadInput)?, out)
}

fn find(buf: &[u8], from: usize, byte: u8) -> Option<usize> {
    let mut i = from;
    while i < buf.len() {
        if buf.get(i) == Some(&byte) {
            return Some(i);
        }
        i += 1;
    }
    None
}

fn ascii_usize(b: &[u8]) -> Option<usize> {
    if b.is_empty() {
        return None;
    }
    let mut n = 0usize;
    for &c in b {
        if !c.is_ascii_digit() {
            return None;
        }
        n = n.checked_mul(10)?.checked_add((c - b'0') as usize)?;
    }
    Some(n)
}

/// One contact to sign, with the station location it was made from. A
/// batch is a slice of these (the sender groups a batch by certificate, so
/// every item in one call signs with the same key and certificate).
pub struct Item<'a> {
    pub loc: Location<'a>,
    pub contact: Contact<'a>,
}

/// Build one complete `.tq8` (gzip) for a batch of contacts that share one
/// certificate, into `sink`. This is the sender's one entry point
/// (docs/LOGGING_DESIGN.md C3): the upload app opens the sealed key file to
/// its PKCS#8 DER with [`seal::open`](crate::seal::open), passes that as
/// `key_der` and the public certificate DER as `cert_der`, and streams the
/// result to the card file before it is sent.
///
/// `ident` is the `TQSL_IDENT` line's text. For item `i`, `outcomes[i]` is
/// set to `0` if the contact was signed and written, or to a negative
/// [`Error::code`] if the service's own refusals ([`check_contact`]) hold
/// it (a bad call, a date outside the certificate, an unknown mode, a
/// satellite contact missing its name, ...); a held contact writes nothing
/// and the caller shows the reason. `outcomes` must be at least `items.len()`.
///
/// Returns the number of contacts signed (0 or more), or a negative
/// [`Error`] for a fatal problem that stops the whole file: a key that will
/// not parse, a certificate that will not parse, or a sink write error.
/// `outcomes` is left untouched for items past a fatal error.
pub fn build_lotw<S: Sink>(
    key_der: &[u8],
    cert_der: &[u8],
    ident: &str,
    items: &[Item],
    outcomes: &mut [i32],
    sink: &mut S,
) -> Result<usize> {
    if outcomes.len() < items.len() {
        return Err(Error::OutputTooSmall);
    }
    let item = |i: usize| {
        items.get(i).map(|it| Item {
            loc: it.loc,
            contact: it.contact,
        })
    };
    build_lotw_each(
        key_der,
        cert_der,
        ident,
        items.len(),
        item,
        outcomes,
        sink,
        |_| true,
    )
}

/// [`build_lotw`] with each contact asked for as its turn comes (`item`:
/// `None` is a contact that is not text, which stops the file), so the
/// caller needs no list of them, and with `go` asked before each one, with
/// the number done: `false` stops the file with [`Error::Stopped`]. Each
/// signature takes the radio some tens of milliseconds.
#[allow(clippy::too_many_arguments)]
pub fn build_lotw_each<'i, S: Sink>(
    key_der: &[u8],
    cert_der: &[u8],
    ident: &str,
    n: usize,
    mut item: impl FnMut(usize) -> Option<Item<'i>>,
    outcomes: &mut [i32],
    sink: &mut S,
    mut go: impl FnMut(usize) -> bool,
) -> Result<usize> {
    if outcomes.len() < n {
        return Err(Error::OutputTooSmall);
    }
    let key = crate::p12::rsa_from_pkcs8(key_der)?;
    let cert = crate::cert::parse(cert_der)?;
    if !key.has_modulus(cert.rsa_n) {
        return Err(Error::NotTheKeysCert);
    }
    let mut w = TqWriter::new(sink);
    w.ident(ident)?;
    w.cert(cert_der)?;
    let mut signed = 0usize;
    for (i, out) in outcomes.iter_mut().take(n).enumerate() {
        if !go(i) {
            return Err(Error::Stopped);
        }
        let it = item(i).ok_or(Error::BadInput)?;
        match w.contact(&key, &cert, &it.loc, &it.contact) {
            Ok(()) => {
                *out = 0;
                signed += 1;
            }
            // The service's own refusals (check_contact): the contact is
            // held, nothing was written for it (contact() checks and signs
            // before it writes anything), so the file stays valid and the
            // rest carry on. Anything else -- a sink write that failed, a
            // buffer too small -- is fatal and stops the whole file.
            Err(
                e @ (Error::BadCall
                | Error::DateOutOfRange
                | Error::CertNotValidNow
                | Error::BadPropMode
                | Error::SatMismatch
                | Error::UnknownMode),
            ) => *out = e.code(),
            Err(e) => return Err(e),
        }
    }
    w.finish()?;
    Ok(signed)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mode_map_and_calls() {
        assert_eq!(service_mode("FT8").unwrap(), "FT8");
        assert_eq!(service_mode("usb").unwrap(), "SSB");
        assert!(matches!(service_mode("MFSK"), Err(Error::UnknownMode)));
        assert!(valid_call("Q1ABC"));
        assert!(valid_call("KH6/Q0ABC"));
        assert!(!valid_call("HELLO")); // no digit
        assert!(!valid_call("12345")); // no letter
        assert!(!valid_call("/Q1ABC"));
        assert!(!valid_call("AB"));
    }

    #[test]
    fn signdata_order_and_upper() {
        let loc = Location {
            cqz: "5",
            gridsquare: "FN42",
            ituz: "8",
            us_county: "Middlesex",
            us_state: "MA",
            ..Default::default()
        };
        let c = Contact {
            call: "Q1XYZ",
            band: "20M",
            freq: "14.074",
            mode: "FT8",
            qso_date: "2026-12-25",
            qso_time: "18:05:00Z",
            ..Default::default()
        };
        let mut out = [0u8; 256];
        let n = build_signdata(&loc, &c, "FT8", &mut out).unwrap();
        assert_eq!(
            &out[..n],
            b"5FN428MIDDLESEXMA20MQ1XYZ14.074FT82026-12-2518:05:00Z"
        );
    }

    #[test]
    fn the_certificate_of_a_file() {
        extern crate std;
        use std::{format, string::String, vec::Vec};
        struct V(Vec<u8>);
        impl Sink for V {
            fn put(&mut self, d: &[u8]) -> Result<()> {
                self.0.extend_from_slice(d);
                Ok(())
            }
        }
        let der: Vec<u8> = (0..1300u32).map(|i| (i * 7) as u8).collect();
        let mut v = V(Vec::new());
        let mut w = TqWriter::new(&mut v);
        w.ident("test").unwrap();
        w.cert(&der).unwrap();
        w.finish().unwrap();
        let mut text = std::vec![0u8; 8000];
        let n = crate::gzip::unstore(&v.0, &mut text).unwrap();
        text.truncate(n);
        let mut out = std::vec![0u8; 2048];
        assert_eq!(file_cert(&text, &mut out), Ok(der.len()));
        assert_eq!(out[..der.len()], der[..]);
        assert!(file_cert(&text, &mut [0u8; 100]).is_err());
        assert!(file_cert(b"<TQSL_IDENT:4>test\n", &mut out).is_err());
        let twice = format!(
            "{}<certificate:4>AAAA\n<eor>\n",
            String::from_utf8(text).unwrap()
        );
        assert!(file_cert(twice.as_bytes(), &mut out).is_err());
    }

    #[test]
    fn field_reader_round_trip() {
        let text = b"<TQSL_IDENT:4>test\n<Rec_Type:5>tCERT\n<eor>\n";
        let mut r = FieldReader::new(text);
        let f = r.next_field().unwrap().unwrap();
        assert_eq!(f.name, b"TQSL_IDENT");
        assert_eq!(f.value, b"test");
        let f = r.next_field().unwrap().unwrap();
        assert_eq!(f.name, b"Rec_Type");
        assert_eq!(f.value, b"tCERT");
        let f = r.next_field().unwrap().unwrap();
        assert!(f.is_marker);
        assert_eq!(f.name, b"eor");
        assert!(r.next_field().is_none());
    }
}
