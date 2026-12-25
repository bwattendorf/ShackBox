//! A made-up IC-7110 that answers the questions the way Icom's public CI-V
//! guide says. For the tests and for `--demo`. A real radio may differ.

use civ::ic7110::ADDR;
use civ::{Event, Frame, Parser, CONTROLLER_ADDR};

#[derive(Clone, Copy, Debug)]
pub struct Band {
    pub hz: u64,
    pub mode: u8,
    pub s: u16,
}

pub struct FakeRadio {
    pub id: u8,
    pub on: bool,
    pub echo: bool,
    pub sel: u8,
    pub dualwatch: bool,
    pub tx: bool,
    pub bands: [Band; 2],
    /// USB SEND, USB Keying (CW), USB Keying (RTTY).
    pub keying: [u8; 3],
    /// Every question it heard.
    pub log: Vec<(u8, Vec<u8>)>,
    parser: Parser,
}

impl Default for FakeRadio {
    fn default() -> Self {
        FakeRadio {
            id: ADDR,
            on: true,
            echo: true,
            sel: 0,
            dualwatch: true,
            tx: false,
            bands: [
                Band {
                    hz: 14_074_000,
                    mode: 0x01,
                    s: 90,
                },
                Band {
                    hz: 144_390_000,
                    mode: 0x05,
                    s: 40,
                },
            ],
            keying: [0; 3],
            log: Vec::new(),
            parser: Parser::new(),
        }
    }
}

impl FakeRadio {
    fn band(&self, i: u8) -> Band {
        self.bands[usize::from(i != 0)]
    }

    /// Bytes from the program; what comes back on the line.
    pub fn hear(&mut self, b: &[u8]) -> Vec<u8> {
        let mut out = Vec::new();
        if !self.on {
            return out;
        }
        if self.echo {
            out.extend_from_slice(b);
        }
        for &x in b {
            if let Some(Event::Frame(f)) = self.parser.push(x) {
                if f.to == ADDR || f.to == 0 {
                    if let Some(a) = self.answer(&f) {
                        let mut buf = [0u8; civ::frame::MAX_FRAME];
                        if let Some(n) = a.encode(&mut buf) {
                            out.extend_from_slice(&buf[..n]);
                        }
                    }
                }
            }
        }
        out
    }

    fn answer(&mut self, f: &Frame) -> Option<Frame> {
        self.log.push((f.cmd, f.payload().to_vec()));
        let say = |cmd, p: &[u8]| Frame::new(CONTROLLER_ADDR, self.id, cmd, p);
        let with = |cmd, head: &[u8], tail: &[u8]| say(cmd, &[head, tail].concat());
        let bcd2 = |v: u16| civ::bcd::u16_to_bcd2(v).unwrap_or_default();
        let hz = |b: Band| civ::bcd::freq_to_bcd(b.hz).unwrap_or_default();
        let (main, now) = (self.band(0), self.band(self.sel));
        match (f.cmd, f.payload()) {
            (0x19, [0]) => say(0x19, &[0, self.id]),
            (0x1A, [0x05, 0x01, n @ 0x30..=0x32]) => {
                let v = self.keying[usize::from(n - 0x30)];
                say(0x1A, &[0x05, 0x01, *n, v])
            }
            (0x1C, [0]) => say(0x1C, &[0, u8::from(self.tx)]),
            (0x16, [0x59]) => say(0x16, &[0x59, u8::from(self.dualwatch)]),
            (0x25, [0]) => with(0x25, &[0], &hz(main)),
            (0x26, [0]) => say(0x26, &[0, main.mode, 0, 1]),
            (0x03, []) => say(0x03, &hz(now)),
            (0x04, []) => say(0x04, &[now.mode, 1]),
            (0x15, [0x01]) => say(0x15, &[0x01, 1]),
            (0x15, [0x02]) => with(0x15, &[0x02], &bcd2(now.s)),
            (0x07, [0xD2]) => say(0x07, &[0xD2, self.sel]),
            (0x07, [b @ (0xD0 | 0xD1)]) => {
                self.sel = b & 1;
                say(0xFB, &[])
            }
            _ => say(0xFA, &[]),
        }
    }
}
