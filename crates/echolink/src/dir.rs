//! The EchoLink directory (TCP 5200): signing in, and the list of stations.
//!
//! Each request is a connection of its own. Signing in sends one record and
//! gets `OK`; the server closes. The list is asked for with one letter and
//! comes as lines: `@@@`, a count, then four lines for each station (call
//! sign, description with its state in brackets, node number, address) and
//! `+++`. A station whose call sign is a blank is a line of the server's own
//! words, which is also how it says that a password is wrong: signing in
//! itself says `OK` even then.
//!
//! The list has several thousand stations, too long to keep on a radio, so
//! [`List`] reads it as it comes and keeps only what was looked for.
//!
//! **The password goes over the network as plain text.** That is the
//! directory's own way; there is no other. It is written into the caller's
//! buffer, which the caller wipes, and nowhere else.

use crate::wire::{printable, Put};

/// The directory's port (TCP).
pub const PORT: u16 = 5200;
/// Its servers, asked in this order.
pub const SERVERS: [&str; 4] = [
    "servers.echolink.org",
    "nasouth.echolink.org",
    "naeast.echolink.org",
    "backup.echolink.org",
];
/// The request for the list.
pub const LIST: &[u8] = b"s";

/// What the directory shows of us.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Shown {
    /// On line.
    Online,
    /// On line, in a contact.
    Busy,
    /// Gone.
    Off,
}

/// The sign-in record. `hh`:`mm` is the local time. The digits after
/// `ONLINE` and `BUSY` are the client version the directory expects there.
pub fn login(
    out: &mut [u8],
    call: &[u8],
    password: &[u8],
    shown: Shown,
    hh: u8,
    mm: u8,
    place: &[u8],
) -> Option<usize> {
    if call.is_empty() || password.is_empty() || hh > 23 || mm > 59 {
        return None;
    }
    let mut p = Put::new(out);
    p.b(b'l');
    for &c in call.iter().filter(|c| printable(**c)) {
        p.b(c.to_ascii_uppercase());
    }
    p.all(&[0xAC, 0xAC]);
    p.text(password, 64);
    p.b(b'\r');
    match shown {
        Shown::Online => p.all(b"ONLINE3.38("),
        Shown::Busy => p.all(b"BUSY3.40("),
        Shown::Off => p.all(b"OFF-V3.40"),
    }
    if shown != Shown::Off {
        p.all(&[
            b'0' + hh / 10,
            b'0' + hh % 10,
            b':',
            b'0' + mm / 10,
            b'0' + mm % 10,
            b')',
        ]);
    }
    p.b(b'\r');
    p.text(place, 27);
    p.b(b'\r');
    p.done()
}

/// The largest call sign kept, with its NUL.
pub const CALL_MAX: usize = 16;
/// The largest description kept, with its NUL.
pub const DESC_MAX: usize = 28;

/// A station of the list.
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct Entry {
    /// Its address, the first number in the highest byte.
    pub ip: u32,
    /// Its node number.
    pub node: u32,
    /// Its call sign, NUL-ended: `-L` a link, `-R` a repeater, `*NAME*` a
    /// conference.
    pub call: [u8; CALL_MAX],
    /// What it says of itself, NUL-ended.
    pub desc: [u8; DESC_MAX],
    /// 1: in a contact.
    pub busy: u8,
    /// How well it fits what was looked for, 1 best.
    pub rank: u8,
    /// Always 0.
    pub zero: [u8; 2],
}

/// The bytes before the first NUL.
pub fn until_nul(b: &[u8]) -> &[u8] {
    let n = b.iter().position(|&c| c == 0).unwrap_or(b.len());
    b.get(..n).unwrap_or(b)
}

fn keep(dst: &mut [u8], src: &[u8]) {
    dst.fill(0);
    let room = dst.len().saturating_sub(1);
    for (d, &s) in dst
        .iter_mut()
        .take(room)
        .zip(src.trim_ascii().iter().filter(|c| printable(**c)))
    {
        *d = s;
    }
}

fn number(s: &[u8]) -> Option<u32> {
    let s = s.trim_ascii();
    if s.is_empty() || s.len() > 9 {
        return None;
    }
    s.iter().try_fold(0u32, |v, &c| {
        c.is_ascii_digit().then(|| v * 10 + (c - b'0') as u32)
    })
}

fn address(s: &[u8]) -> Option<u32> {
    let mut ip = 0;
    let mut parts = 0;
    for part in s.trim_ascii().split(|&c| c == b'.') {
        let v = number(part).filter(|&v| v < 256)?;
        ip = ip << 8 | v;
        parts += 1;
    }
    (parts == 4).then_some(ip)
}

fn holds(text: &[u8], what: &[u8]) -> bool {
    !what.is_empty()
        && text
            .windows(what.len())
            .any(|w| w.eq_ignore_ascii_case(what))
}

/// What is wrong, as the server's own words say it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Fault {
    /// Nothing.
    None,
    /// It did not take the sign-in: a call sign not validated, for one.
    NotLoggedIn,
    /// A wrong password.
    Password,
}

/// How far the list is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Progress {
    /// More to come.
    More,
    /// Its end was read.
    Done,
    /// This is not a list.
    Bad,
}

const LINE: usize = 80;

/// The list, read as it comes.
pub struct List {
    what: [u8; CALL_MAX],
    exact: bool,
    line: [u8; LINE],
    n: usize,
    lines: u32,
    part: u8,
    now: Entry,
    words: bool,
    /// Stations read.
    pub stations: u32,
    /// What the server complains about.
    pub fault: Fault,
    state: Progress,
}

impl List {
    /// Nothing read. `what` is looked for in call signs, descriptions and
    /// node numbers; with `exact` only the station with that call sign.
    pub const fn new() -> Self {
        List {
            what: [0; CALL_MAX],
            exact: false,
            line: [0; LINE],
            n: 0,
            lines: 0,
            part: 0,
            now: Entry {
                ip: 0,
                node: 0,
                call: [0; CALL_MAX],
                desc: [0; DESC_MAX],
                busy: 0,
                rank: 0,
                zero: [0; 2],
            },
            words: false,
            stations: 0,
            fault: Fault::None,
            state: Progress::More,
        }
    }

    /// From the start, looking for `what`.
    pub fn start(&mut self, what: &[u8], exact: bool) {
        *self = List::new();
        keep(&mut self.what, what);
        self.exact = exact;
    }

    /// The next bytes. Stations that fit go into `out`, the best first;
    /// `have` counts them.
    pub fn feed(&mut self, bytes: &[u8], out: &mut [Entry], have: &mut usize) -> Progress {
        for &c in bytes {
            if self.state != Progress::More {
                break;
            }
            if c == b'\n' {
                self.end_of_line(out, have);
                self.n = 0;
            } else {
                if let Some(p) = self.line.get_mut(self.n) {
                    *p = c;
                    self.n += 1;
                }
                // The end has no line end of its own.
                if self.part == 0 && self.lines >= 2 && self.line.get(..self.n) == Some(b"+++") {
                    self.state = Progress::Done;
                }
            }
        }
        self.state
    }

    fn end_of_line(&mut self, out: &mut [Entry], have: &mut usize) {
        let line = self.line;
        let line = line.get(..self.n).unwrap_or(&[]);
        let line = line.strip_suffix(b"\r").unwrap_or(line);
        self.lines += 1;
        if self.lines == 1 {
            if line != b"@@@" {
                self.state = Progress::Bad;
            }
            return;
        }
        if self.lines == 2 {
            return;
        }
        match self.part {
            0 => {
                if line == b"." {
                    return;
                }
                self.words = line == b" " || line.is_empty();
                keep(&mut self.now.call, line);
            }
            1 => {
                if self.words {
                    let l = line.trim_ascii();
                    if l.starts_with(b"INCORRECT PASSWORD") {
                        self.fault = Fault::Password;
                    } else if l.starts_with(b"NOT LOGGED IN") && self.fault == Fault::None {
                        self.fault = Fault::NotLoggedIn;
                    }
                } else {
                    let at = line.iter().rposition(|&c| c == b'[').unwrap_or(line.len());
                    let (desc, state) = line.split_at(at);
                    keep(&mut self.now.desc, desc);
                    self.now.busy = holds(state, b"BUSY") as u8;
                }
            }
            2 => self.now.node = number(line).unwrap_or(0),
            _ => {
                if !self.words {
                    self.stations += 1;
                    self.now.ip = address(line).unwrap_or(0);
                    self.now.rank = self.rank();
                    if self.now.rank != 0 && self.now.ip != 0 {
                        put(out, have, self.now);
                    }
                    if self.exact && *have > 0 {
                        self.state = Progress::Done;
                    }
                }
                self.part = 0;
                return;
            }
        }
        self.part += 1;
    }

    fn rank(&self) -> u8 {
        let what = until_nul(&self.what);
        let call = until_nul(&self.now.call);
        let same = call.eq_ignore_ascii_case(what);

        if self.exact {
            return (same || number(what).is_some_and(|n| n == self.now.node)) as u8;
        }
        // a conference is found without its stars
        let bare = call.strip_prefix(b"*").unwrap_or(call);
        if what.is_empty() {
            0
        } else if same || number(what).is_some_and(|n| n == self.now.node) {
            1
        } else if bare
            .get(..what.len())
            .is_some_and(|s| s.eq_ignore_ascii_case(what))
        {
            2
        } else if holds(call, what) {
            3
        } else if holds(until_nul(&self.now.desc), what) {
            4
        } else {
            0
        }
    }
}

impl Default for List {
    fn default() -> Self {
        List::new()
    }
}

fn put(out: &mut [Entry], have: &mut usize, e: Entry) {
    let n = (*have).min(out.len());
    let at = out
        .iter()
        .take(n)
        .position(|o| o.rank > e.rank)
        .unwrap_or(n);
    let end = (n + 1).min(out.len());
    if let Some(tail) = out.get_mut(at..end) {
        if tail.is_empty() {
            return;
        }
        tail.rotate_right(1);
        if let Some(first) = tail.first_mut() {
            *first = e;
        }
        *have = end;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const REPLY: &[u8] = b"@@@\n6\n \nWelcome\n    \n127.0.0.1\n*ECHOTEST*\nConference [BUSY 07:01]\n9999\n10.0.0.1\n.\nQ1DEMO-R\nSample City, CT  [ON 06:59]\n123456\n10.0.0.2\nQ0CALL\nAnytown [x] ID [ON 07:02]\n654321\n10.0.0.3\nQ0BAD\nNo address [ON 07:02]\n77\nnowhere\n+++";

    fn look(what: &str, exact: bool, cap: usize, step: usize) -> (Progress, Vec<Entry>, List) {
        let mut l = List::new();
        let mut out = vec![Entry::default(); cap];
        let mut have = 0;
        let mut p = Progress::More;
        l.start(what.as_bytes(), exact);
        for c in REPLY.chunks(step) {
            p = l.feed(c, &mut out, &mut have);
        }
        out.truncate(have);
        (p, out, l)
    }
    fn calls(v: &[Entry]) -> Vec<&str> {
        v.iter()
            .map(|e| core::str::from_utf8(until_nul(&e.call)).unwrap())
            .collect()
    }

    #[test]
    fn signing_in() {
        let mut b = [0; 160];
        let n = login(
            &mut b,
            b"q9abc",
            b"made up",
            Shown::Online,
            7,
            5,
            b"RV, New England",
        )
        .unwrap();
        assert_eq!(
            &b[..n],
            b"lQ9ABC\xAC\xACmade up\rONLINE3.38(07:05)\rRV, New England\r"
        );
        let n = login(&mut b, b"Q9ABC", b"x", Shown::Busy, 23, 59, b"").unwrap();
        assert_eq!(&b[..n], b"lQ9ABC\xAC\xACx\rBUSY3.40(23:59)\r\r");
        let n = login(&mut b, b"Q9ABC", b"x", Shown::Off, 0, 0, &[b'p'; 60]).unwrap();
        assert!(b[..n].ends_with(&[b"\rOFF-V3.40\r".as_slice(), &[b'p'; 27], b"\r"].concat()));
        assert_eq!(login(&mut b, b"", b"x", Shown::Online, 0, 0, b""), None);
        assert_eq!(login(&mut b, b"Q9ABC", b"", Shown::Online, 0, 0, b""), None);
        assert_eq!(
            login(&mut [0; 10], b"Q9ABC", b"x", Shown::Online, 0, 0, b""),
            None
        );
    }

    #[test]
    fn what_is_looked_for_in_any_pieces() {
        for step in [1, 2, 3, 7, 50, 1000] {
            let (p, v, l) = look("q", false, 8, step);
            assert_eq!(p, Progress::Done);
            assert_eq!(calls(&v), ["Q1DEMO-R", "Q0CALL"]);
            assert_eq!((v[0].ip, v[0].node, v[0].busy), (0x0A000002, 123456, 0));
            assert_eq!(until_nul(&v[0].desc), b"Sample City, CT");
            assert_eq!(until_nul(&v[1].desc), b"Anytown [x] ID");
            assert_eq!((l.stations, l.fault), (4, Fault::None));
        }
        assert_eq!(calls(&look("9999", false, 8, 9).1), ["*ECHOTEST*"]);
        assert_eq!(look("echo", false, 8, 9).1[0].rank, 2);
        assert_eq!(look("echo", false, 8, 9).1[0].busy, 1);
        assert_eq!(calls(&look("sample", false, 8, 9).1), ["Q1DEMO-R"]);
        assert!(look("", false, 8, 9).1.is_empty());
        assert!(look("zz", false, 8, 9).1.is_empty());
    }

    #[test]
    fn one_station_and_no_more() {
        let (p, v, l) = look("q1demo-r", true, 1, 9);
        assert_eq!((p, calls(&v)), (Progress::Done, vec!["Q1DEMO-R"]));
        assert_eq!(l.stations, 2); // stopped there
        assert!(look("q1demo", true, 1, 9).1.is_empty());
        assert_eq!(calls(&look("654321", true, 1, 9).1), ["Q0CALL"]);
    }

    #[test]
    fn the_best_stay_when_it_is_full() {
        let e = |rank, node| Entry {
            rank,
            node,
            ..Entry::default()
        };
        let mut out = [Entry::default(); 3];
        let mut have = 0;
        for (r, n) in [(4, 1), (3, 2), (4, 3), (4, 4), (1, 5), (3, 6), (4, 7)] {
            put(&mut out, &mut have, e(r, n));
        }
        assert_eq!(have, 3);
        assert_eq!(out.map(|o| o.node), [5, 2, 6]);
        put(&mut [], &mut have, e(1, 1));
    }

    #[test]
    fn what_the_server_complains_about() {
        let say = |t: &str| {
            let mut l = List::new();
            let mut have = 0;
            l.start(b"q", false);
            let p = l.feed(t.as_bytes(), &mut [], &mut have);
            (p, l.fault)
        };
        assert_eq!(
            say("@@@\n7\n \nNOT LOGGED IN                        \n    \n127.0.0.1\n \n          \n    \n127.0.0.1\n+++"),
            (Progress::Done, Fault::NotLoggedIn)
        );
        assert_eq!(
            say("@@@\n1\n \nINCORRECT PASSWORD\n    \n127.0.0.1\n+++"),
            (Progress::Done, Fault::Password)
        );
        assert_eq!(say("HTTP/1.1 400\nx"), (Progress::Bad, Fault::None));
        assert_eq!(say("@@@\n1\nQ9"), (Progress::More, Fault::None));
    }

    #[test]
    fn nothing_that_comes_can_harm() {
        let mut x = 0x2545_F491u32;
        let mut out = [Entry::default(); 4];
        for _ in 0..3000 {
            let mut l = List::new();
            let mut have = 0;
            l.start(b"1", false);
            l.feed(b"@@@\n1\n", &mut out, &mut have);
            for _ in 0..40 {
                let mut b = [0u8; 17];
                for c in b.iter_mut() {
                    x ^= x << 13;
                    x ^= x >> 17;
                    x ^= x << 5;
                    *c = match x >> 28 {
                        0..=4 => b'\n',
                        5 => b'[',
                        6 => b'+',
                        7..=10 => b'1',
                        _ => x as u8,
                    };
                }
                l.feed(&b, &mut out, &mut have);
                assert!(have <= 4);
            }
        }
    }
}
