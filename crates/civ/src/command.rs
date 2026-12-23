//! The commands ShackBox answers, decoded from a frame, and the commands it
//! always refuses.

use crate::bcd;
use crate::frame::Frame;
use crate::guard;
use crate::mem::{MemRec, BLANK};

/// Operating mode codes (commands 01, 04, 06, 26 and memory contents).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    Lsb,
    Usb,
    Am,
    Cw,
    Rtty,
    Fm,
    Wfm,
    CwR,
    RttyR,
    Dv,
}

impl Mode {
    pub const ALL: [Mode; 10] = [
        Mode::Lsb,
        Mode::Usb,
        Mode::Am,
        Mode::Cw,
        Mode::Rtty,
        Mode::Fm,
        Mode::Wfm,
        Mode::CwR,
        Mode::RttyR,
        Mode::Dv,
    ];

    pub const fn code(self) -> u8 {
        match self {
            Mode::Lsb => 0x00,
            Mode::Usb => 0x01,
            Mode::Am => 0x02,
            Mode::Cw => 0x03,
            Mode::Rtty => 0x04,
            Mode::Fm => 0x05,
            Mode::Wfm => 0x06,
            Mode::CwR => 0x07,
            Mode::RttyR => 0x08,
            Mode::Dv => 0x17,
        }
    }

    pub fn from_code(c: u8) -> Option<Mode> {
        Mode::ALL.iter().copied().find(|m| m.code() == c)
    }
}

/// Which VFO a `25`/`26` command means.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Vfo {
    Selected,
    Unselected,
}

impl Vfo {
    fn from_byte(b: u8) -> Option<Vfo> {
        match b {
            0 => Some(Vfo::Selected),
            1 => Some(Vfo::Unselected),
            _ => None,
        }
    }
    pub const fn byte(self) -> u8 {
        match self {
            Vfo::Selected => 0,
            Vfo::Unselected => 1,
        }
    }
}

/// VFO operations (command 07).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum VfoOp {
    A,
    B,
    /// A = B: copy the selected VFO to the other.
    Equalize,
    /// Swap the two.
    Exchange,
}

/// Why a command was refused (always answered NG, never passed on).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Refused {
    /// `1C 00 xx`: set transmit / receive.
    Ptt,
    /// `1C 01 xx`: antenna tuner (TUNE keys the transmitter).
    Tuner,
    /// `17`: send a CW message.
    CwSend,
    /// `28`: send a voice memory.
    VoiceSend,
    /// `16 46 xx`: VOX on/off.
    Vox,
    /// `24 00 xx`: the TX output power setting.
    TxPowerSetting,
    /// `1E 03`: user-set TX band edges (band limits).
    BandEdges,
    /// `1A 05 hh ll xx`: any setting write (the transmit switch and power
    /// cap are settings).
    SettingWrite,
    /// `22 00`: send DV data.
    DvSend,
    /// `1A D0`..`1A EF`: stock's undocumented service block (factory
    /// reset with no password, service mode, calibration writes...).
    Service,
    /// `24 xx` other than `24 00`: undocumented on the IC-705.
    Undocumented,
}

/// A decoded request.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Command {
    ReadFreq,
    ReadMode,
    SetFreq(u64),
    /// Filter `None`: the mode's default.
    SetMode(Mode, Option<u8>),
    ReadId,
    ReadPtt,
    ReadVfoFreq(Vfo),
    SetVfoFreq(Vfo, u64),
    ReadVfoMode(Vfo),
    SetVfoMode {
        vfo: Vfo,
        mode: Mode,
        data: bool,
        filter: u8,
    },
    ReadDataMode,
    SetDataMode {
        data: bool,
        filter: u8,
    },
    ReadRfPower,
    /// 0..=255 (the radio clamps it to its power cap).
    SetRfPower(u16),
    ReadSMeter,
    /// `07 00` / `07 01` / `07 A0` / `07 B0`.
    Vfo(VfoOp),
    ReadSplit,
    SetSplit(bool),
    MemRead {
        group: u16,
        channel: u16,
    },
    MemClear {
        group: u16,
        channel: u16,
    },
    MemWrite(MemRec),
    Refused(Refused),
    /// Not in the table, or malformed: answered NG.
    Unsupported,
}

fn level(b: &[u8]) -> Option<u16> {
    let v = bcd::bcd2_to_u16(b)?;
    (v <= 255).then_some(v)
}

fn filter(b: u8) -> Option<u8> {
    let f = bcd::bcd1(b)?;
    (1..=3).contains(&f).then_some(f)
}

fn data_flag(b: u8) -> Option<bool> {
    match b {
        0 => Some(false),
        1 => Some(true),
        _ => None,
    }
}

/// Decode a frame's command (addresses are the caller's business).
pub fn decode(f: &Frame) -> Command {
    decode_inner(f.cmd, f.payload()).unwrap_or(Command::Unsupported)
}

fn decode_inner(cmd: u8, p: &[u8]) -> Option<Command> {
    use Command as C;
    // The refused list comes first, so no later arm can ever pick up a
    // frame on it (crate::guard::RULES).
    if let Some(rule) = guard::forbidden(cmd, p) {
        return Some(C::Refused(rule.why));
    }
    Some(match (cmd, p) {
        (0x03, []) => C::ReadFreq,
        (0x04, []) => C::ReadMode,
        (0x05, f) => C::SetFreq(bcd::bcd_to_freq(f)?),
        (0x06, [m]) => C::SetMode(Mode::from_code(*m)?, None),
        (0x06, [m, fl]) => C::SetMode(Mode::from_code(*m)?, Some(filter(*fl)?)),
        (0x19, [0x00]) => C::ReadId,
        (0x1C, [0x00]) => C::ReadPtt,
        (0x25, [v]) => C::ReadVfoFreq(Vfo::from_byte(*v)?),
        (0x25, [v, f @ ..]) => C::SetVfoFreq(Vfo::from_byte(*v)?, bcd::bcd_to_freq(f)?),
        (0x26, [v]) => C::ReadVfoMode(Vfo::from_byte(*v)?),
        (0x26, [v, m, d, fl]) => C::SetVfoMode {
            vfo: Vfo::from_byte(*v)?,
            mode: Mode::from_code(*m)?,
            data: data_flag(*d)?,
            filter: filter(*fl)?,
        },
        (0x1A, [0x06]) => C::ReadDataMode,
        (0x1A, [0x06, d, fl]) => C::SetDataMode {
            data: data_flag(*d)?,
            filter: data_filter(*d, *fl)?,
        },
        (0x14, [0x0A]) => C::ReadRfPower,
        (0x14, [0x0A, l @ ..]) => C::SetRfPower(level(l)?),
        (0x15, [0x02]) => C::ReadSMeter,
        (0x07, [0x00]) => C::Vfo(VfoOp::A),
        (0x07, [0x01]) => C::Vfo(VfoOp::B),
        (0x07, [0xA0]) => C::Vfo(VfoOp::Equalize),
        (0x07, [0xB0]) => C::Vfo(VfoOp::Exchange),
        (0x0F, []) => C::ReadSplit,
        (0x0F, [0x00]) => C::SetSplit(false),
        (0x0F, [0x01]) => C::SetSplit(true),
        (0x1A, [0x00, g0, g1, c0, c1]) => C::MemRead {
            group: bcd::bcd2_to_u16(&[*g0, *g1])?,
            channel: bcd::bcd2_to_u16(&[*c0, *c1])?,
        },
        (0x1A, [0x00, g0, g1, c0, c1, BLANK]) => C::MemClear {
            group: bcd::bcd2_to_u16(&[*g0, *g1])?,
            channel: bcd::bcd2_to_u16(&[*c0, *c1])?,
        },
        (0x1A, [0x00, rest @ ..]) => C::MemWrite(MemRec::decode(rest)?),
        _ => return None,
    })
}

/// `1A 06` filter: 00 when data mode is off, else FIL1-3.
fn data_filter(d: u8, fl: u8) -> Option<u8> {
    if d == 0 {
        (fl == 0).then_some(0)
    } else {
        filter(fl)
    }
}

/// Kind of an entry in [`TABLE`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Access {
    Read,
    Write,
    Refused,
}

/// One row of the command table (for documentation and tests).
#[derive(Clone, Copy, Debug)]
pub struct Entry {
    pub cmd: u8,
    pub sub: &'static [u8],
    pub access: Access,
    pub what: &'static str,
}

/// Every command handled, with the commands always refused.
pub const TABLE: &[Entry] = &[
    Entry {
        cmd: 0x03,
        sub: &[],
        access: Access::Read,
        what: "operating frequency",
    },
    Entry {
        cmd: 0x04,
        sub: &[],
        access: Access::Read,
        what: "operating mode and filter",
    },
    Entry {
        cmd: 0x05,
        sub: &[],
        access: Access::Write,
        what: "set operating frequency",
    },
    Entry {
        cmd: 0x06,
        sub: &[],
        access: Access::Write,
        what: "set operating mode (and filter)",
    },
    Entry {
        cmd: 0x14,
        sub: &[0x0A],
        access: Access::Write,
        what: "RF POWER level 0000-0255 (read; write clamped to the cap)",
    },
    Entry {
        cmd: 0x15,
        sub: &[0x02],
        access: Access::Read,
        what: "S-meter level",
    },
    Entry {
        cmd: 0x07,
        sub: &[],
        access: Access::Write,
        what: "VFO A / B / A=B / exchange",
    },
    Entry {
        cmd: 0x0F,
        sub: &[],
        access: Access::Write,
        what: "split off / on (read and set; duplex not handled)",
    },
    Entry {
        cmd: 0x19,
        sub: &[0x00],
        access: Access::Read,
        what: "transceiver ID",
    },
    Entry {
        cmd: 0x1A,
        sub: &[0x00],
        access: Access::Write,
        what: "memory contents read / write / clear",
    },
    Entry {
        cmd: 0x1A,
        sub: &[0x06],
        access: Access::Write,
        what: "data mode and filter",
    },
    Entry {
        cmd: 0x1C,
        sub: &[0x00],
        access: Access::Read,
        what: "TX/RX status (read only)",
    },
    Entry {
        cmd: 0x25,
        sub: &[],
        access: Access::Write,
        what: "selected/unselected VFO frequency",
    },
    Entry {
        cmd: 0x26,
        sub: &[],
        access: Access::Write,
        what: "selected/unselected VFO mode, data, filter",
    },
    Entry {
        cmd: 0x1C,
        sub: &[0x00],
        access: Access::Refused,
        what: "set TX/RX (PTT)",
    },
    Entry {
        cmd: 0x1C,
        sub: &[0x01],
        access: Access::Refused,
        what: "antenna tuner / TUNE",
    },
    Entry {
        cmd: 0x17,
        sub: &[],
        access: Access::Refused,
        what: "send CW message",
    },
    Entry {
        cmd: 0x28,
        sub: &[],
        access: Access::Refused,
        what: "send voice memory",
    },
    Entry {
        cmd: 0x16,
        sub: &[0x46],
        access: Access::Refused,
        what: "VOX on/off",
    },
    Entry {
        cmd: 0x24,
        sub: &[0x00],
        access: Access::Refused,
        what: "TX output power setting",
    },
    Entry {
        cmd: 0x1E,
        sub: &[0x03],
        access: Access::Refused,
        what: "user TX band edges",
    },
    Entry {
        cmd: 0x1A,
        sub: &[0x05],
        access: Access::Refused,
        what: "setting writes (transmit switch, power cap...)",
    },
    Entry {
        cmd: 0x22,
        sub: &[0x00],
        access: Access::Refused,
        what: "send DV data",
    },
    Entry {
        cmd: 0x1A,
        sub: &[0xD0],
        access: Access::Refused,
        what: "service block 1A D0..EF (factory reset, service mode, ...)",
    },
    Entry {
        cmd: 0x24,
        sub: &[0x01],
        access: Access::Refused,
        what: "undocumented 24 xx",
    },
];
