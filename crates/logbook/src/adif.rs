//! ADIF 3 text: write one record at a time, read a whole file back.
//!
//! A field is `<NAME:length>value`, where the length counts bytes, so a
//! value can hold anything, `<` included. A record ends with `<EOR>`; the
//! optional header ends with `<EOH>`. Names are not case sensitive.

use crate::{Field, Qso};

/// A writer into a caller's buffer. Running out of room is remembered, not
/// a panic.
struct Out<'a> {
    buf: &'a mut [u8],
    len: usize,
    full: bool,
}

impl Out<'_> {
    fn bytes(&mut self, s: &[u8]) {
        if self.len + s.len() > self.buf.len() {
            self.full = true;
            return;
        }
        self.buf[self.len..self.len + s.len()].copy_from_slice(s);
        self.len += s.len();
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

    fn field(&mut self, name: &str, value: &[u8]) {
        if value.is_empty() {
            return;
        }
        self.bytes(b"<");
        self.bytes(name.as_bytes());
        self.bytes(b":");
        self.number(value.len() as u32, 1);
        self.bytes(b">");
        self.bytes(value);
        self.bytes(b" ");
    }

    fn done(self) -> Option<usize> {
        (!self.full).then_some(self.len)
    }
}

/// The file header. `None` if `out` is too small.
pub fn write_header(out: &mut [u8]) -> Option<usize> {
    let mut o = Out {
        buf: out,
        len: 0,
        full: false,
    };
    o.bytes(b"ShackBox log\n");
    o.field("ADIF_VER", b"3.1.4");
    o.field("PROGRAMID", b"shackbox-modes");
    o.bytes(b"<EOH>\n");
    o.done()
}

/// One record, ending with a newline. `my_call` is the operator's call
/// (STATION_CALLSIGN). `None` if `out` is too small.
pub fn write_record(q: &Qso, my_call: &[u8], out: &mut [u8]) -> Option<usize> {
    let mut o = Out {
        buf: out,
        len: 0,
        full: false,
    };
    let mut digits = [0u8; 10];
    let mut text = |n: u32, w: usize| -> ([u8; 10], usize) {
        let mut tmp = Out {
            buf: &mut digits,
            len: 0,
            full: false,
        };
        tmp.number(n, w);
        let l = tmp.len;
        (digits, l)
    };
    o.field("CALL", q.call.as_bytes());
    let (d, l) = text(q.date, 8);
    o.field("QSO_DATE", &d[..l]);
    let (d, l) = text(q.time, 6);
    o.field("TIME_ON", &d[..l]);
    o.field("BAND", q.band.as_bytes());
    if q.freq_hz != 0 {
        // MHz with six decimals, from whole Hz.
        let mut f = [0u8; 16];
        let mut t = Out {
            buf: &mut f,
            len: 0,
            full: false,
        };
        t.number(q.freq_hz / 1_000_000, 1);
        t.bytes(b".");
        t.number(q.freq_hz % 1_000_000, 6);
        let l = t.len;
        o.field("FREQ", &f[..l]);
    }
    let (mode, submode) = crate::mode::to_adif(q.mode.as_bytes());
    o.field("MODE", mode);
    o.field("SUBMODE", submode);
    o.field("RST_SENT", q.rst_sent.as_bytes());
    o.field("RST_RCVD", q.rst_rcvd.as_bytes());
    o.field("NAME", q.name.as_bytes());
    o.field("GRIDSQUARE", q.grid.as_bytes());
    o.field("STATION_CALLSIGN", my_call);
    if !q.my_park.is_empty() {
        o.field("MY_SIG", b"POTA");
        o.field("MY_SIG_INFO", q.my_park.as_bytes());
    }
    if !q.their_park.is_empty() {
        o.field("SIG", b"POTA");
        o.field("SIG_INFO", q.their_park.as_bytes());
    }
    o.bytes(b"<EOR>\n");
    o.done()
}

/// Frequency from ADIF MHz text ("144.489", "14.0955"), whole Hz. Digits
/// past the sixth decimal are dropped. `None` for anything else.
pub fn parse_mhz(s: &[u8]) -> Option<u32> {
    let mut whole: u64 = 0;
    let mut frac: u64 = 0;
    let mut frac_digits = 0;
    let mut seen_dot = false;
    let mut any = false;
    for &b in s {
        match b {
            b'0'..=b'9' => {
                any = true;
                if !seen_dot {
                    whole = whole * 10 + (b - b'0') as u64;
                    if whole > 5_000 {
                        return None;
                    }
                } else if frac_digits < 6 {
                    frac = frac * 10 + (b - b'0') as u64;
                    frac_digits += 1;
                }
            }
            b'.' if !seen_dot => seen_dot = true,
            _ => return None,
        }
    }
    if !any {
        return None;
    }
    while frac_digits < 6 {
        frac *= 10;
        frac_digits += 1;
    }
    u32::try_from(whole * 1_000_000 + frac).ok()
}

fn parse_u32(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 9 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0, |n, b| n * 10 + (b - b'0') as u32))
}

/// Reads records from ADIF text held in memory.
pub struct Reader<'a> {
    data: &'a [u8],
    pos: usize,
}

impl<'a> Reader<'a> {
    pub fn new(data: &'a [u8]) -> Self {
        Reader { data, pos: 0 }
    }

    /// The next record, or `None` at the end. A record cut short (no
    /// `<EOR>`) is not returned. Records the log would refuse (see
    /// [`Qso::validate`]) are still returned: the caller decides.
    pub fn next_record(&mut self) -> Option<Qso> {
        let mut q = Qso::new();
        let mut sig_pota = false;
        let mut my_sig_pota = false;
        let mut band_text: Field<5> = Field::new();
        // DIGITALVOICE is 12 characters; the longest submode the log keeps is 8.
        let mut mode_text: Field<16> = Field::new();
        let mut submode_text: Field<16> = Field::new();
        let mut sig_info: Field<10> = Field::new();
        let mut my_sig_info: Field<10> = Field::new();
        loop {
            // Skip to the next tag.
            let rest = self.data.get(self.pos..)?;
            let lt = rest.iter().position(|&b| b == b'<')?;
            let tag_start = self.pos + lt + 1;
            let tag_rest = self.data.get(tag_start..)?;
            let gt = tag_rest.iter().position(|&b| b == b'>')?;
            let tag = &tag_rest[..gt];
            self.pos = tag_start + gt + 1;
            let mut parts = tag.split(|&b| b == b':');
            let name = parts.next().unwrap_or(&[]);
            let is = |s: &str| name.eq_ignore_ascii_case(s.as_bytes());
            if is("EOH") {
                q = Qso::new();
                sig_pota = false;
                my_sig_pota = false;
                band_text = Field::new();
                mode_text = Field::new();
                submode_text = Field::new();
                sig_info = Field::new();
                my_sig_info = Field::new();
                continue;
            }
            if is("EOR") {
                if q.freq_hz != 0 && q.band.is_empty() {
                    q.set_freq(q.freq_hz);
                }
                if q.band.is_empty() {
                    q.band = band_text;
                }
                crate::mode::from_adif(mode_text.as_bytes(), submode_text.as_bytes(), &mut q.mode);
                if my_sig_pota {
                    q.my_park = my_sig_info;
                }
                if sig_pota {
                    q.their_park = sig_info;
                }
                return Some(q);
            }
            let len = parts.next().and_then(parse_u32)? as usize;
            let value = self.data.get(self.pos..self.pos.checked_add(len)?)?;
            self.pos += len;
            if is("CALL") {
                q.call.set_upper(value);
            } else if is("QSO_DATE") {
                q.date = parse_u32(value).unwrap_or(0);
            } else if is("TIME_ON") {
                // HHMM or HHMMSS.
                q.time = match parse_u32(value) {
                    Some(t) if value.len() == 4 => t * 100,
                    Some(t) if value.len() == 6 => t,
                    _ => 0,
                };
            } else if is("FREQ") {
                if let Some(hz) = parse_mhz(value) {
                    q.set_freq(hz);
                }
            } else if is("BAND") {
                band_text.set_upper(value);
            } else if is("MODE") {
                mode_text.set_upper(value);
            } else if is("SUBMODE") {
                submode_text.set_upper(value);
            } else if is("RST_SENT") {
                q.rst_sent.set(value);
            } else if is("RST_RCVD") {
                q.rst_rcvd.set(value);
            } else if is("NAME") {
                q.name.set(value);
            } else if is("GRIDSQUARE") {
                q.grid.set_upper(value);
            } else if is("MY_SIG") {
                my_sig_pota = value.eq_ignore_ascii_case(b"POTA");
            } else if is("MY_SIG_INFO") {
                my_sig_info.set_upper(value);
            } else if is("SIG") {
                sig_pota = value.eq_ignore_ascii_case(b"POTA");
            } else if is("SIG_INFO") {
                sig_info.set_upper(value);
            }
        }
    }
}
