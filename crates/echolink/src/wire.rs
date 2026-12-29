//! The EchoLink datagrams: control (UDP 5199) and sound (UDP 5198).
//!
//! Control packets look like RTCP (RFC 3550) with two differences: the
//! version field is 3, and each one starts with an empty receiver report.
//! A station says who it is with an SDES packet (its call sign and name are
//! in the NAME item, the call sign in the first 15 places) and ends with a
//! BYE. Sound packets have a 12-byte RTP-like header, version 3, payload
//! type 3 (GSM 06.10), a sequence number and zeros, then four 33-byte
//! frames: 80 ms. Text goes on the sound port, started by `oNDATA`: a
//! carriage return after it says it is the station's information, else it
//! is a line of chat.
//!
//! Where these layouts come from is in `docs/ECHOLINK_RESEARCH.md`
//! ("Where the byte layouts come from"). All code here is our own.

/// The sound port (UDP), both ways.
pub const PORT_SOUND: u16 = 5198;
/// The control port (UDP), both ways.
pub const PORT_CONTROL: u16 = 5199;

/// GSM frames in a sound packet.
pub const FRAMES: usize = 4;
/// Bytes in a GSM frame.
pub const FRAME: usize = gsm610::FRAME_BYTES;
/// The sound packet's header.
pub const SOUND_HEAD: usize = 12;
/// A whole sound packet.
pub const SOUND_LEN: usize = SOUND_HEAD + FRAMES * FRAME;
/// The longest datagram built here.
pub const OUT_MAX: usize = 304;

const RR: u8 = 201;
const SDES: u8 = 202;
const BYE: u8 = 203;
const V3: u8 = 0xC0;
const PT_GSM: u8 = 3;
const TEXT_MARK: &[u8] = b"oNDATA";

/// Bytes written one after the other into a slice; too many are an error at
/// the end, never a crash.
pub struct Put<'a> {
    out: &'a mut [u8],
    n: usize,
    full: bool,
}

impl<'a> Put<'a> {
    /// An empty writer over `out`.
    pub fn new(out: &'a mut [u8]) -> Self {
        Put {
            out,
            n: 0,
            full: false,
        }
    }
    /// One byte.
    pub fn b(&mut self, v: u8) {
        match self.out.get_mut(self.n) {
            Some(p) => {
                *p = v;
                self.n += 1;
            }
            None => self.full = true,
        }
    }
    /// Bytes as they are.
    pub fn all(&mut self, s: &[u8]) {
        for &c in s {
            self.b(c);
        }
    }
    /// Printable ASCII only, at most `max` bytes.
    pub fn text(&mut self, s: &[u8], max: usize) {
        for &c in s.iter().filter(|c| printable(**c)).take(max) {
            self.b(c);
        }
    }
    /// The length written, or `None` if it did not fit.
    pub fn done(self) -> Option<usize> {
        if self.full {
            None
        } else {
            Some(self.n)
        }
    }
}

/// 0x20..=0x7E.
pub fn printable(c: u8) -> bool {
    (0x20..=0x7E).contains(&c)
}

fn report(p: &mut Put) {
    p.all(&[V3, RR, 0, 1, 0, 0, 0, 0]);
}

/// Who we are: a control packet with `call` and `name`.
pub fn sdes(out: &mut [u8], call: &[u8], name: &[u8]) -> Option<usize> {
    let call = call.get(..call.len().min(15)).unwrap_or(&[]);
    let mut item = [b' '; 48];
    let mut w = Put::new(&mut item);
    w.text(call, 15);
    let had = w.n;
    for _ in had..15 {
        w.b(b' ');
    }
    w.text(name, 32);
    let item_len = w.done()?;

    let mut p = Put::new(out);
    report(&mut p);
    // The chunk: SSRC, four items, their end, then zeros to a 32-bit word.
    let items = (2 + 8) + (2 + item_len) + (2 + 8) + (2 + 5);
    let words = (4 + items + 2).div_ceil(4);
    p.all(&[V3 | 1, SDES, (words >> 8) as u8, words as u8, 0, 0, 0, 0]);
    p.all(&[1, 8]);
    p.all(b"CALLSIGN");
    p.all(&[2, item_len as u8]);
    p.all(item.get(..item_len)?);
    p.all(&[3, 8]);
    p.all(b"CALLSIGN");
    p.all(&[4, 5]);
    p.all(b"08:30");
    for _ in (4 + items)..(words * 4) {
        p.b(0);
    }
    p.done()
}

/// The end of a contact, or "no" to one.
pub fn bye(out: &mut [u8]) -> Option<usize> {
    let mut p = Put::new(out);
    report(&mut p);
    p.all(&[V3 | 1, BYE, 0, 3, 0, 0, 0, 0, 7]);
    p.all(b"jan2002");
    p.done()
}

/// 80 ms of sound: `frames` is four GSM frames.
pub fn sound(out: &mut [u8], sequence: u16, frames: &[u8; FRAMES * FRAME]) -> Option<usize> {
    let mut p = Put::new(out);
    p.all(&[V3, PT_GSM, (sequence >> 8) as u8, sequence as u8]);
    p.all(&[0; 8]);
    p.all(frames);
    p.done()
}

/// The station's information, its lines ended by `\n` in `text`.
pub fn info(out: &mut [u8], text: &[u8]) -> Option<usize> {
    let mut p = Put::new(out);
    p.all(TEXT_MARK);
    p.b(b'\r');
    for &c in text {
        if c == b'\n' {
            p.b(b'\r');
        } else if printable(c) {
            p.b(c);
        }
    }
    p.b(0);
    p.done()
}

/// A line of chat from `call`.
pub fn chat(out: &mut [u8], call: &[u8], line: &[u8]) -> Option<usize> {
    let mut p = Put::new(out);
    p.all(TEXT_MARK);
    p.text(call, 15);
    p.b(b'>');
    p.text(line, 160);
    p.all(b"\r\n\0");
    p.done()
}

/// What came on the control port.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Control<'a> {
    /// A station says who it is: the NAME item as it came.
    Who(&'a [u8]),
    /// The end.
    Bye,
    /// Something else, or damaged.
    Other,
}

/// Read a control datagram.
pub fn control(p: &[u8]) -> Control<'_> {
    let mut rest = p;
    let mut who = Control::Other;
    let mut first = true;

    while let [v, kind, hi, lo, ..] = *rest {
        let ours = v >> 6 == 3 || (first && v >> 6 == 1);
        if !ours || (first && (v & 0x20 != 0 || !(kind == 200 || kind == RR))) {
            break;
        }
        first = false;
        let len = 4 + 4 * ((hi as usize) << 8 | lo as usize);
        let one = rest.get(..len.min(rest.len())).unwrap_or(rest);
        if kind == BYE {
            return Control::Bye;
        }
        if kind == SDES && who == Control::Other {
            if let Some(name) = name_item(one) {
                who = Control::Who(name);
            }
        }
        rest = rest.get(len..).unwrap_or(&[]);
    }
    who
}

fn name_item(p: &[u8]) -> Option<&[u8]> {
    let mut i = 8;
    loop {
        let kind = *p.get(i)?;
        if kind == 0 {
            return None;
        }
        let len = *p.get(i + 1)? as usize;
        let text = p.get(i + 2..i + 2 + len)?;
        if kind == 2 {
            return Some(text);
        }
        i += 2 + len;
    }
}

/// A NAME item's call sign and the rest of it.
pub fn call_and_name(item: &[u8]) -> (&[u8], &[u8]) {
    let item = item.trim_ascii();
    let at = item
        .iter()
        .position(|c| c.is_ascii_whitespace())
        .unwrap_or(item.len());
    let (call, rest) = item.split_at(at);
    (call, rest.trim_ascii())
}

/// What came on the sound port.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Sound<'a> {
    /// Four GSM frames.
    Gsm(&'a [u8; FRAMES * FRAME]),
    /// Sound in a codec not built here (its payload type).
    Codec(u8),
    /// The station's information; its lines end with a carriage return.
    Info(&'a [u8]),
    /// A line of chat.
    Chat(&'a [u8]),
    /// Something else, or damaged.
    Other,
}

/// Read a datagram of the sound port.
pub fn sound_in(p: &[u8]) -> Sound<'_> {
    let (Some(&a), Some(&b)) = (p.first(), p.get(1)) else {
        return Sound::Other;
    };
    if a == V3 {
        if p.len() < SOUND_HEAD {
            return Sound::Other;
        }
        if b != PT_GSM {
            return Sound::Codec(b);
        }
        return match p.get(SOUND_HEAD..SOUND_LEN).and_then(|f| f.try_into().ok()) {
            Some(f) => Sound::Gsm(f),
            None => Sound::Other,
        };
    }
    if p.get(1..6) != TEXT_MARK.get(1..) {
        return Sound::Other;
    }
    let is_info = p.get(6) == Some(&b'\r');
    let text = p.get(if is_info { 7 } else { 6 }..).unwrap_or(&[]);
    let Some(end) = text.iter().position(|&c| c == 0) else {
        return Sound::Other;
    };
    let text = text.get(..end).unwrap_or(&[]);
    if is_info {
        Sound::Info(text)
    } else {
        Sound::Chat(text)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn who_we_are() {
        let mut b = [0xAA; 200];
        let n = sdes(&mut b, b"Q9ABC", b"Jo").unwrap();
        assert_eq!(&b[..8], [0xC0, 201, 0, 1, 0, 0, 0, 0]);
        assert_eq!(&b[8..10], [0xC1, 202]);
        assert_eq!(n % 4, 0);
        let words = (b[10] as usize) << 8 | b[11] as usize;
        assert_eq!(n, 8 + 4 + words * 4);
        assert_eq!(&b[12..16], [0; 4]);
        assert_eq!(&b[16..26], b"\x01\x08CALLSIGN");
        assert_eq!(&b[26..28], [2, 17]);
        assert_eq!(&b[28..45], b"Q9ABC          Jo");
        assert_eq!(&b[45..55], b"\x03\x08CALLSIGN");
        assert_eq!(&b[55..62], b"\x04\x0508:30");
        assert!(b[62..n].iter().all(|&c| c == 0) && n - 62 >= 2);
        assert_eq!(b[n], 0xAA);
        match control(&b[..n]) {
            Control::Who(w) => {
                assert_eq!(call_and_name(w), (&b"Q9ABC"[..], &b"Jo"[..]))
            }
            x => panic!("{x:?}"),
        }
        assert_eq!(sdes(&mut [0; 40], b"Q9ABC", b"Jo"), None);
        // the longest there is still fits, and reads back
        let n = sdes(&mut b, &[b'Q'; 40], &[b'n'; 90]).unwrap();
        let Control::Who(w) = control(&b[..n]) else {
            panic!()
        };
        assert_eq!(w.len(), 47);
    }

    #[test]
    fn the_end() {
        let mut b = [0; 64];
        let n = bye(&mut b).unwrap();
        assert_eq!(n, 24);
        assert_eq!(&b[..8], [0xC0, 201, 0, 1, 0, 0, 0, 0]);
        assert_eq!(&b[8..17], [0xC1, 203, 0, 3, 0, 0, 0, 0, 7]);
        assert_eq!(&b[17..24], b"jan2002");
        assert_eq!(control(&b[..n]), Control::Bye);
    }

    #[test]
    fn eighty_ms_of_sound() {
        let f = [0xD5; FRAMES * FRAME];
        let mut b = [0; 200];
        let n = sound(&mut b, 0x0102, &f).unwrap();
        assert_eq!(n, 144);
        assert_eq!(&b[..12], [0xC0, 3, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0]);
        assert_eq!(sound_in(&b[..n]), Sound::Gsm(&f));
        assert_eq!(sound_in(&b[..n - 1]), Sound::Other);
        b[1] = 0x96;
        assert_eq!(sound_in(&b[..n]), Sound::Codec(0x96));
    }

    #[test]
    fn text() {
        let mut b = [0; 200];
        let n = info(&mut b, b"Station Q9ABC\nRV").unwrap();
        assert_eq!(&b[..n], b"oNDATA\rStation Q9ABC\rRV\0");
        assert_eq!(sound_in(&b[..n]), Sound::Info(b"Station Q9ABC\rRV"));
        let n = chat(&mut b, b"Q9ABC", b"hello\x07").unwrap();
        assert_eq!(&b[..n], b"oNDATAQ9ABC>hello\r\n\0");
        assert_eq!(sound_in(&b[..n]), Sound::Chat(b"Q9ABC>hello\r\n"));
        assert_eq!(sound_in(b"oNDATAno end"), Sound::Other);
        assert_eq!(sound_in(b""), Sound::Other);
    }

    #[test]
    fn nothing_that_comes_can_harm() {
        let mut x = 0x1234_5678u32;
        let mut b = [0u8; 90];
        for i in 0..200_000usize {
            for c in b.iter_mut() {
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                *c = x as u8;
            }
            let len = b[11] & 31;
            if i % 2 == 0 {
                b[..12].copy_from_slice(&[0xC0, 201, 0, 1, 0, 0, 0, 0, 0xC1, 202, 0, len]);
            }
            let n = i % 91;
            if let Control::Who(w) = control(&b[..n]) {
                call_and_name(w);
            }
            sound_in(&b[..n]);
        }
    }
}
