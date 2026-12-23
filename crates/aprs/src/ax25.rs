//! AX.25 addresses and UI frames, and TNC2 text ("SRC>DST,DIGI*:info").

use core::fmt::Write;

pub const MAX_DIGIS: usize = 8;

#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Addr {
    /// Callsign, space padded, upper case.
    pub call: [u8; 6],
    pub ssid: u8,
    /// Digipeater: has-been-repeated (H bit). Destination: command (C bit).
    pub flag: bool,
}

impl Addr {
    /// Parse "W1BAW-9" (a trailing '*' marks a used digipeater).
    pub fn parse(s: &str) -> Option<Addr> {
        let (s, flag) = match s.strip_suffix('*') {
            Some(t) => (t, true),
            None => (s, false),
        };
        let (call, ssid) = match s.split_once('-') {
            Some((c, n)) => (c, n.parse::<u8>().ok()?),
            None => (s, 0),
        };
        if call.is_empty() || call.len() > 6 || ssid > 15 {
            return None;
        }
        let mut a = Addr {
            call: [b' '; 6],
            ssid,
            flag,
        };
        for (i, c) in call.bytes().enumerate() {
            if !c.is_ascii_alphanumeric() {
                return None;
            }
            a.call[i] = c.to_ascii_uppercase();
        }
        Some(a)
    }

    /// The callsign without padding.
    pub fn call_str(&self) -> &str {
        let n = self.call.iter().position(|&c| c == b' ').unwrap_or(6);
        core::str::from_utf8(&self.call[..n]).unwrap_or("?")
    }

    fn encode(&self, out: &mut [u8], last: bool, flag_bit: bool) {
        for (o, &c) in out.iter_mut().zip(&self.call) {
            *o = c << 1;
        }
        out[6] = 0x60 | (self.ssid << 1) | (last as u8) | ((flag_bit as u8) << 7);
    }

    fn decode(b: &[u8]) -> Addr {
        let mut a = Addr::default();
        for (c, &x) in a.call.iter_mut().zip(b) {
            *c = (x >> 1) & 0x7F;
        }
        a.ssid = (b[6] >> 1) & 0x0F;
        a.flag = b[6] & 0x80 != 0;
        a
    }
}

impl core::fmt::Display for Addr {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str(self.call_str())?;
        if self.ssid != 0 {
            write!(f, "-{}", self.ssid)?;
        }
        Ok(())
    }
}

/// A decoded frame, borrowing the info field from the received bytes.
#[derive(Clone, Copy, Debug)]
pub struct Frame<'a> {
    pub dst: Addr,
    pub src: Addr,
    pub digis: [Addr; MAX_DIGIS],
    pub n_digis: usize,
    pub control: u8,
    pub pid: Option<u8>,
    pub info: &'a [u8],
}

impl<'a> Frame<'a> {
    /// Decode a frame (FCS already removed).
    pub fn decode(b: &'a [u8]) -> Option<Frame<'a>> {
        // Address fields: 7 bytes each until the extension bit is set.
        let mut n_addr = 0;
        loop {
            let end = n_addr * 7 + 7;
            if end > b.len() || n_addr >= 2 + MAX_DIGIS {
                return None;
            }
            n_addr += 1;
            if b[end - 1] & 1 != 0 {
                break;
            }
        }
        if n_addr < 2 {
            return None;
        }
        let mut f = Frame {
            dst: Addr::decode(&b[0..7]),
            src: Addr::decode(&b[7..14]),
            digis: [Addr::default(); MAX_DIGIS],
            n_digis: n_addr - 2,
            control: 0,
            pid: None,
            info: &[],
        };
        for i in 0..f.n_digis {
            f.digis[i] = Addr::decode(&b[14 + 7 * i..21 + 7 * i]);
        }
        let mut p = n_addr * 7;
        f.control = *b.get(p)?;
        p += 1;
        // I and UI frames carry a PID.
        if f.control & 1 == 0 || f.control & 0xEF == 0x03 {
            f.pid = Some(*b.get(p)?);
            p += 1;
        }
        f.info = &b[p..];
        Some(f)
    }

    pub fn is_ui(&self) -> bool {
        self.control & 0xEF == 0x03
    }

    /// Write the frame as TNC2 text.
    pub fn write_tnc2(&self, w: &mut dyn Write) -> core::fmt::Result {
        write!(w, "{}>{}", self.src, self.dst)?;
        for d in &self.digis[..self.n_digis] {
            write!(w, ",{}", d)?;
            if d.flag {
                w.write_char('*')?;
            }
        }
        w.write_char(':')?;
        for &c in self.info {
            if c == b'\r' || c == b'\n' {
                break;
            }
            w.write_char(if (0x20..0x7F).contains(&c) {
                c as char
            } else {
                '.'
            })?;
        }
        Ok(())
    }
}

/// Build a UI frame (no FCS) into `out`. Returns its length, or None if it
/// doesn't fit.
pub fn encode_ui(
    dst: &Addr,
    src: &Addr,
    digis: &[Addr],
    info: &[u8],
    out: &mut [u8],
) -> Option<usize> {
    let n = 14 + 7 * digis.len() + 2 + info.len();
    if digis.len() > MAX_DIGIS || n > out.len() {
        return None;
    }
    dst.encode(&mut out[0..7], false, true); // command: C bit on destination
    src.encode(&mut out[7..14], digis.is_empty(), false);
    for (i, d) in digis.iter().enumerate() {
        let o = 14 + 7 * i;
        d.encode(&mut out[o..o + 7], i + 1 == digis.len(), d.flag);
    }
    let p = 14 + 7 * digis.len();
    out[p] = 0x03; // UI
    out[p + 1] = 0xF0; // no layer 3
    out[p + 2..n].copy_from_slice(info);
    Some(n)
}

/// Command or response (the C bits of the two end addresses, AX.25 v2.x).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum CmdResp {
    /// Destination C bit set, source clear.
    Command,
    /// Destination C bit clear, source set.
    Response,
}

impl<'a> Frame<'a> {
    /// What the frame is, from the C bits: `None` for the old version 1
    /// form (both bits equal), which acts as a command.
    pub fn cmd_resp(&self) -> Option<CmdResp> {
        match (self.dst.flag, self.src.flag) {
            (true, false) => Some(CmdResp::Command),
            (false, true) => Some(CmdResp::Response),
            _ => None,
        }
    }
}

/// What to put in a frame built by [`encode_frame`].
#[derive(Clone, Copy, Debug)]
pub struct Fields<'a> {
    pub dst: &'a Addr,
    pub src: &'a Addr,
    /// A digipeater's `flag` is its has-been-repeated bit.
    pub digis: &'a [Addr],
    pub cr: CmdResp,
    /// The whole control byte.
    pub control: u8,
    /// Present for I and UI frames.
    pub pid: Option<u8>,
    pub info: &'a [u8],
}

/// Build any frame (no FCS) into `out`. Returns the length, or None if it
/// doesn't fit.
pub fn encode_frame(f: &Fields, out: &mut [u8]) -> Option<usize> {
    let n = 14 + 7 * f.digis.len() + 1 + usize::from(f.pid.is_some()) + f.info.len();
    if f.digis.len() > MAX_DIGIS || n > out.len() {
        return None;
    }
    f.dst
        .encode(&mut out[0..7], false, f.cr == CmdResp::Command);
    f.src.encode(
        &mut out[7..14],
        f.digis.is_empty(),
        f.cr == CmdResp::Response,
    );
    for (i, d) in f.digis.iter().enumerate() {
        let o = 14 + 7 * i;
        d.encode(&mut out[o..o + 7], i + 1 == f.digis.len(), d.flag);
    }
    let mut p = 14 + 7 * f.digis.len();
    out[p] = f.control;
    p += 1;
    if let Some(pid) = f.pid {
        out[p] = pid;
        p += 1;
    }
    out[p..n].copy_from_slice(f.info);
    Some(n)
}

/// A `core::fmt::Write` over a byte slice.
pub struct SliceWriter<'a> {
    pub buf: &'a mut [u8],
    pub len: usize,
}

impl<'a> SliceWriter<'a> {
    pub fn new(buf: &'a mut [u8]) -> Self {
        SliceWriter { buf, len: 0 }
    }
    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.len]
    }
}

impl Write for SliceWriter<'_> {
    fn write_str(&mut self, s: &str) -> core::fmt::Result {
        let b = s.as_bytes();
        if self.len + b.len() > self.buf.len() {
            return Err(core::fmt::Error);
        }
        self.buf[self.len..self.len + b.len()].copy_from_slice(b);
        self.len += b.len();
        Ok(())
    }
}
