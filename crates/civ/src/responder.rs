//! The radio side: answer a PC program's frames from a [`Radio`].

use crate::bcd;
use crate::command::{self, Command, Mode, Vfo, VfoOp};
use crate::frame::{Event, Frame, Parser, BROADCAST, MAX_FRAME, MAX_PAYLOAD};
use crate::mem::{MemRec, BLANK, RECORD_LEN};

/// Result of a memory read.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MemRead {
    Found(MemRec),
    Blank,
    /// No such group/channel.
    NoSuch,
}

/// What the responder may ask of the radio. There is deliberately no way
/// to key the transmitter or to change the transmit switch, the power cap
/// or the band limits through this trait.
pub trait Radio {
    /// `None` if the radio cannot say (answered NG).
    fn freq(&self, vfo: Vfo) -> Option<u64>;
    /// Tune; false if the radio cannot (out of its receive range).
    fn set_freq(&mut self, vfo: Vfo, hz: u64) -> bool;
    /// Mode, data mode on, filter 1-3.
    fn mode(&self, vfo: Vfo) -> Option<(Mode, bool, u8)>;
    /// Filter `None`: the mode's default. False if not possible.
    fn set_mode(&mut self, vfo: Vfo, mode: Mode, data: Option<bool>, filter: Option<u8>) -> bool;
    /// True while transmitting (read only).
    fn transmitting(&self) -> Option<bool>;
    /// RF POWER knob 0..=255.
    fn rf_power(&self) -> Option<u16>;
    /// Set the RF POWER knob; the radio clamps it to its power cap exactly
    /// as it does the real knob. False if refused.
    fn set_rf_power(&mut self, level: u16) -> bool;
    /// S-meter 0..=255.
    fn s_meter(&self) -> Option<u16>;
    /// VFO A/B select, A=B or exchange. Default: not supported.
    fn vfo_op(&mut self, _op: VfoOp) -> bool {
        false
    }
    /// Split on or off. Default: not supported.
    fn split(&self) -> Option<bool> {
        None
    }
    fn set_split(&mut self, _on: bool) -> bool {
        false
    }
    fn mem_read(&self, group: u16, channel: u16) -> MemRead;
    fn mem_write(&mut self, rec: &MemRec) -> bool;
    fn mem_clear(&mut self, group: u16, channel: u16) -> bool;
}

/// Counts for a status display.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    /// Frames addressed to us.
    pub frames: u32,
    /// Answered with data or OK.
    pub ok: u32,
    /// Answered NG because the command is not handled or was malformed.
    pub unsupported: u32,
    /// Answered NG because it is on the refused list.
    pub refused: u32,
    /// Answered NG because the radio said no.
    pub failed: u32,
    /// Frames not for us, or our own echo.
    pub ignored: u32,
    /// Jammer codes seen.
    pub collisions: u32,
    /// Malformed frames dropped.
    pub junk: u32,
}

/// Answers frames for one CI-V address.
#[derive(Clone, Debug)]
pub struct Responder {
    pub addr: u8,
    pub counts: Counts,
}

impl Responder {
    pub const fn new(addr: u8) -> Self {
        Responder {
            addr,
            counts: Counts {
                frames: 0,
                ok: 0,
                unsupported: 0,
                refused: 0,
                failed: 0,
                ignored: 0,
                collisions: 0,
                junk: 0,
            },
        }
    }

    /// Handle one frame. Returns the reply, or `None` when the frame is
    /// not for us (another address, broadcast transceive data, or our own
    /// echo on the bus).
    pub fn handle<R: Radio>(&mut self, f: &Frame, radio: &mut R) -> Option<Frame> {
        if f.to != self.addr || f.from == self.addr || f.from == BROADCAST {
            self.counts.ignored = self.counts.ignored.wrapping_add(1);
            return None;
        }
        self.counts.frames = self.counts.frames.wrapping_add(1);
        let (me, to) = (self.addr, f.from);
        let ok = Frame::ok(me, to);
        let ng = Frame::ng(me, to);
        let data = |cmd: u8, p: &[u8]| Frame::new(to, me, cmd, p);
        let reply = match command::decode(f) {
            Command::Unsupported => {
                self.counts.unsupported = self.counts.unsupported.wrapping_add(1);
                return Some(ng);
            }
            Command::Refused(_) => {
                self.counts.refused = self.counts.refused.wrapping_add(1);
                return Some(ng);
            }
            Command::ReadFreq => radio
                .freq(Vfo::Selected)
                .and_then(bcd::freq_to_bcd)
                .and_then(|b| data(0x03, &b)),
            Command::ReadMode => radio
                .mode(Vfo::Selected)
                .and_then(|(m, _, fl)| data(0x04, &[m.code(), bcd::to_bcd1(fl)?])),
            Command::SetFreq(hz) => radio.set_freq(Vfo::Selected, hz).then_some(ok),
            Command::SetMode(m, fl) => radio.set_mode(Vfo::Selected, m, None, fl).then_some(ok),
            Command::ReadId => data(0x19, &[0x00, me]),
            Command::ReadPtt => radio
                .transmitting()
                .and_then(|t| data(0x1C, &[0x00, u8::from(t)])),
            Command::ReadVfoFreq(v) => radio.freq(v).and_then(bcd::freq_to_bcd).and_then(|b| {
                let mut p = [0u8; 6];
                p[0] = v.byte();
                p[1..].copy_from_slice(&b);
                data(0x25, &p)
            }),
            Command::SetVfoFreq(v, hz) => radio.set_freq(v, hz).then_some(ok),
            Command::ReadVfoMode(v) => radio.mode(v).and_then(|(m, d, fl)| {
                data(0x26, &[v.byte(), m.code(), u8::from(d), bcd::to_bcd1(fl)?])
            }),
            Command::SetVfoMode {
                vfo,
                mode,
                data: d,
                filter,
            } => radio
                .set_mode(vfo, mode, Some(d), Some(filter))
                .then_some(ok),
            Command::ReadDataMode => radio.mode(Vfo::Selected).and_then(|(_, d, fl)| {
                let fl = if d { bcd::to_bcd1(fl)? } else { 0 };
                data(0x1A, &[0x06, u8::from(d), fl])
            }),
            Command::SetDataMode { data: d, filter } => {
                radio.mode(Vfo::Selected).and_then(|(m, _, cur)| {
                    let fl = if d { filter } else { cur };
                    radio
                        .set_mode(Vfo::Selected, m, Some(d), Some(fl))
                        .then_some(ok)
                })
            }
            Command::ReadRfPower => radio
                .rf_power()
                .and_then(|l| bcd::u16_to_bcd2(l.min(255)))
                .and_then(|b| data(0x14, &[0x0A, b[0], b[1]])),
            Command::SetRfPower(l) => radio.set_rf_power(l).then_some(ok),
            Command::ReadSMeter => radio
                .s_meter()
                .and_then(|l| bcd::u16_to_bcd2(l.min(255)))
                .and_then(|b| data(0x15, &[0x02, b[0], b[1]])),
            Command::MemRead { group, channel } => match radio.mem_read(group, channel) {
                MemRead::Found(rec) => {
                    let mut body = [0u8; RECORD_LEN];
                    rec.encode(&mut body).and_then(|_| {
                        let mut p = [0u8; RECORD_LEN + 1];
                        p[1..].copy_from_slice(&body);
                        data(0x1A, &p)
                    })
                }
                MemRead::Blank => match (bcd::u16_to_bcd2(group), bcd::u16_to_bcd2(channel)) {
                    (Some(g), Some(c)) => data(0x1A, &[0x00, g[0], g[1], c[0], c[1], BLANK]),
                    _ => None,
                },
                MemRead::NoSuch => None,
            },
            Command::Vfo(op) => radio.vfo_op(op).then_some(ok),
            Command::ReadSplit => radio.split().and_then(|on| data(0x0F, &[u8::from(on)])),
            Command::SetSplit(on) => radio.set_split(on).then_some(ok),
            Command::MemClear { group, channel } => radio.mem_clear(group, channel).then_some(ok),
            Command::MemWrite(rec) => radio.mem_write(&rec).then_some(ok),
        };
        match reply {
            Some(r) => {
                self.counts.ok = self.counts.ok.wrapping_add(1);
                Some(r)
            }
            None => {
                self.counts.failed = self.counts.failed.wrapping_add(1);
                Some(ng)
            }
        }
    }

    /// The transceive frame for a frequency change (command 00 to the
    /// broadcast address), for when CI-V Transceive is on.
    pub fn transceive_freq(&self, hz: u64) -> Option<Frame> {
        Frame::new(BROADCAST, self.addr, 0x00, &bcd::freq_to_bcd(hz)?)
    }

    /// The transceive frame for a mode change (command 01).
    pub fn transceive_mode(&self, mode: Mode, filter: u8) -> Option<Frame> {
        Frame::new(
            BROADCAST,
            self.addr,
            0x01,
            &[mode.code(), bcd::to_bcd1(filter)?],
        )
    }
}

/// Output queue size in bytes.
pub const OUT_CAP: usize = 512;

/// A parser, a responder and an output queue: bytes in, reply bytes out.
#[derive(Clone, Debug)]
pub struct Station {
    pub parser: Parser,
    pub responder: Responder,
    out: [u8; OUT_CAP],
    head: usize,
    len: usize,
    /// Replies dropped because the queue was full.
    pub dropped: u32,
}

impl Station {
    pub const fn new(addr: u8) -> Self {
        Station {
            parser: Parser::new(),
            responder: Responder::new(addr),
            out: [0; OUT_CAP],
            head: 0,
            len: 0,
            dropped: 0,
        }
    }

    /// Feed received bytes; replies go to the output queue.
    pub fn push<R: Radio>(&mut self, bytes: &[u8], radio: &mut R) {
        for &b in bytes {
            match self.parser.push(b) {
                Some(Event::Frame(f)) => {
                    if let Some(r) = self.responder.handle(&f, radio) {
                        self.queue(&r);
                    }
                }
                Some(Event::Collision) => {
                    self.responder.counts.collisions =
                        self.responder.counts.collisions.wrapping_add(1)
                }
                Some(Event::Junk) => {
                    self.responder.counts.junk = self.responder.counts.junk.wrapping_add(1)
                }
                None => {}
            }
        }
    }

    /// Queue a frame (a reply or a transceive frame). False if it did not
    /// fit (nothing is queued then).
    pub fn queue(&mut self, f: &Frame) -> bool {
        let mut tmp = [0u8; MAX_FRAME];
        let Some(n) = f.encode(&mut tmp) else {
            return false;
        };
        if self.len + n > OUT_CAP {
            self.dropped = self.dropped.wrapping_add(1);
            return false;
        }
        for &b in tmp.iter().take(n) {
            let i = (self.head + self.len) % OUT_CAP;
            if let Some(s) = self.out.get_mut(i) {
                *s = b;
            }
            self.len += 1;
        }
        true
    }

    /// Bytes waiting to be sent.
    pub fn pending(&self) -> usize {
        self.len
    }

    /// Copy out up to `out.len()` bytes to send; returns how many.
    pub fn read(&mut self, out: &mut [u8]) -> usize {
        let mut n = 0;
        for d in out.iter_mut() {
            if self.len == 0 {
                break;
            }
            *d = self.out.get(self.head).copied().unwrap_or(0);
            self.head = (self.head + 1) % OUT_CAP;
            self.len -= 1;
            n += 1;
        }
        n
    }
}

const _: () = assert!(RECORD_LEN < MAX_PAYLOAD);
