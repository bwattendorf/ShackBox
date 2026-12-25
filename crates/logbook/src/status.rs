//! Upload and confirmation status lines, kept in a second file (`LOG.STA`)
//! so the append-only journal does not grow a whole record every time a
//! contact's upload state changes.
//!
//! One line per change: `S|id|rev|service|state|yyyymmdd*HH`, where `HH` is
//! two upper-case hex digits, the XOR of every byte before the `*`, the same
//! seal `contest_card` uses. A line with a bad seal, a missing field or a
//! field out of range is skipped when the file is read again. The file is
//! append only; the latest line for an (id, service) pair wins.

/// A service a contact can be uploaded to or confirmed by.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Service {
    /// ARRL Logbook of the World.
    Lotw,
    /// QRZ Logbook.
    Qrz,
    /// Club Log.
    Clublog,
    /// eQSL.
    Eqsl,
    /// HamQTH.
    Hamqth,
    /// Wavelog.
    Wavelog,
}

impl Service {
    pub fn name(self) -> &'static [u8] {
        match self {
            Service::Lotw => b"LOTW",
            Service::Qrz => b"QRZ",
            Service::Clublog => b"CLUBLOG",
            Service::Eqsl => b"EQSL",
            Service::Hamqth => b"HAMQTH",
            Service::Wavelog => b"WAVELOG",
        }
    }

    pub fn from_name(s: &[u8]) -> Option<Service> {
        const ALL: [Service; 6] = [
            Service::Lotw,
            Service::Qrz,
            Service::Clublog,
            Service::Eqsl,
            Service::Hamqth,
            Service::Wavelog,
        ];
        ALL.into_iter().find(|v| s.eq_ignore_ascii_case(v.name()))
    }
}

/// Where a contact's upload to a service stands.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum UpState {
    /// Queued, not sent yet.
    Waiting,
    /// Sent, no answer yet.
    Sent,
    /// The service stored it.
    Done,
    /// The service refused it.
    Refused,
    /// Held back (the operator must confirm the time first).
    Held,
    /// Confirmed by the service (a match).
    Confirmed,
}

impl UpState {
    pub fn name(self) -> &'static [u8] {
        match self {
            UpState::Waiting => b"WAITING",
            UpState::Sent => b"SENT",
            UpState::Done => b"DONE",
            UpState::Refused => b"REFUSED",
            UpState::Held => b"HELD",
            UpState::Confirmed => b"CONFIRMED",
        }
    }

    pub fn from_name(s: &[u8]) -> Option<UpState> {
        const ALL: [UpState; 6] = [
            UpState::Waiting,
            UpState::Sent,
            UpState::Done,
            UpState::Refused,
            UpState::Held,
            UpState::Confirmed,
        ];
        ALL.into_iter().find(|v| s.eq_ignore_ascii_case(v.name()))
    }
}

/// One status line.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct StatusLine {
    /// The contact's `APP_SHACKBOX_ID`.
    pub id: u32,
    /// The contact's revision the status is about.
    pub rev: u16,
    pub service: Service,
    pub state: UpState,
    /// The day the status was recorded, `YYYYMMDD` (0 if not known).
    pub yyyymmdd: u32,
}

impl StatusLine {
    /// Write the line and its seal into `out`. Bytes written, or `None` if
    /// `out` is too small.
    pub fn write(&self, out: &mut [u8]) -> Option<usize> {
        let mut w = Writer {
            buf: out,
            len: 0,
            ok: true,
        };
        w.byte(b'S');
        w.bar_num(self.id as u64);
        w.bar_num(self.rev as u64);
        w.bar(self.service.name());
        w.bar(self.state.name());
        w.bar_num(self.yyyymmdd as u64);
        // Seal: '*' + two hex of the XOR of everything so far, CR LF.
        let mut x = 0u8;
        for &b in w.buf.get(..w.len)? {
            x ^= b;
        }
        w.byte(b'*');
        w.byte(hex_digit(x >> 4));
        w.byte(hex_digit(x & 0xF));
        w.byte(b'\r');
        w.byte(b'\n');
        if w.ok {
            Some(w.len)
        } else {
            None
        }
    }

    /// Parse one line (with or without the trailing CR LF). `None` if the
    /// seal is wrong or any field is missing or out of range.
    pub fn parse(line: &[u8]) -> Option<StatusLine> {
        let mut n = line.len();
        while n > 0 && matches!(line.get(n - 1), Some(b'\r') | Some(b'\n')) {
            n -= 1;
        }
        let line = line.get(..n)?;
        // '*HH' at the end; the body is everything before the '*'.
        if line.len() < 4 || line.get(line.len() - 3) != Some(&b'*') {
            return None;
        }
        let body = line.get(..line.len() - 3)?;
        // Printable only, and the running XOR.
        let mut x = 0u8;
        for &b in body {
            if !(0x20..=0x7E).contains(&b) {
                return None;
            }
            x ^= b;
        }
        let h1 = hex_val(*line.get(line.len() - 2)?)?;
        let h2 = hex_val(*line.last()?)?;
        if (h1 << 4 | h2) != x {
            return None;
        }

        let mut fields = body.split(|&b| b == b'|');
        if fields.next()? != b"S" {
            return None;
        }
        let id = parse_u32(fields.next()?)?;
        let rev = u16::try_from(parse_u32(fields.next()?)?).ok()?;
        let service = Service::from_name(fields.next()?)?;
        let state = UpState::from_name(fields.next()?)?;
        let yyyymmdd = parse_u32(fields.next()?)?;
        if fields.next().is_some() {
            return None; // an extra field: not our line
        }
        Some(StatusLine {
            id,
            rev,
            service,
            state,
            yyyymmdd,
        })
    }
}

struct Writer<'a> {
    buf: &'a mut [u8],
    len: usize,
    ok: bool,
}

impl Writer<'_> {
    fn byte(&mut self, b: u8) {
        match self.buf.get_mut(self.len) {
            Some(slot) => {
                *slot = b;
                self.len += 1;
            }
            None => self.ok = false,
        }
    }

    fn bar(&mut self, s: &[u8]) {
        self.byte(b'|');
        for &b in s {
            self.byte(b);
        }
    }

    fn bar_num(&mut self, mut v: u64) {
        self.byte(b'|');
        let mut d = [0u8; 20];
        let mut i = d.len();
        loop {
            i -= 1;
            d[i] = b'0' + (v % 10) as u8;
            v /= 10;
            if v == 0 {
                break;
            }
        }
        for &b in &d[i..] {
            self.byte(b);
        }
    }
}

fn hex_digit(n: u8) -> u8 {
    if n < 10 {
        b'0' + n
    } else {
        b'A' + (n - 10)
    }
}

fn hex_val(b: u8) -> Option<u8> {
    match b {
        b'0'..=b'9' => Some(b - b'0'),
        b'A'..=b'F' => Some(b - b'A' + 10),
        b'a'..=b'f' => Some(b - b'a' + 10),
        _ => None,
    }
}

fn parse_u32(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 10 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let mut n: u32 = 0;
    for &b in s {
        n = n.checked_mul(10)?.checked_add((b - b'0') as u32)?;
    }
    Some(n)
}
