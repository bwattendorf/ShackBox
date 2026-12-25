//! The typed messages carried in a frame, in both directions.
//!
//! [`HostCmd`] is what the host (the Pi) sends to the modem (the radio);
//! [`ModemMsg`] is what the modem sends back. Each knows how to come out of
//! a whole frame and how to go into one.
//!
//! The opcode constants and the frame layouts are rebuilt in our own words
//! from the published MMDVM Specification (20150922); see
//! `docs/MMDVM_MODEM_RESEARCH.md`. One care point from the document: in its
//! DMR section the byte-index column is written one too high for the
//! single-byte-payload frames (it labels the lone control byte "byte 4"
//! where the frame's own length byte puts it at index 3). The length field
//! is unambiguous, so every layout here is driven by length
//! (payload bytes = frame length − 3), which resolves that.

use crate::frame::{self, HEADER};
use crate::{Error, Result, PROTOCOL_VERSION};

// ---- Opcodes (the "type" byte) ----

/// Get Version (host→modem request, and the modem's reply share this byte).
pub const GET_VERSION: u8 = 0x00;
/// Get Status.
pub const GET_STATUS: u8 = 0x01;
/// Set Config (host→modem).
pub const SET_CONFIG: u8 = 0x02;
/// Set Mode (host→modem).
pub const SET_MODE: u8 = 0x03;
/// Calibration data: a received-level report (modem→host, 8-byte frame) or
/// a transmitter on/off command (host→modem, 4-byte frame). The direction
/// and the length tell the two apart.
pub const CAL: u8 = 0x08;
/// D-STAR header (bidirectional).
pub const DSTAR_HEADER: u8 = 0x10;
/// D-STAR voice/data frame (bidirectional).
pub const DSTAR_DATA: u8 = 0x11;
/// D-STAR transmission lost (modem→host).
pub const DSTAR_LOST: u8 = 0x12;
/// D-STAR end of transmission (bidirectional).
pub const DSTAR_EOT: u8 = 0x13;
/// DMR voice/data frame (bidirectional; a control byte then the burst).
pub const DMR_DATA: u8 = 0x18;
/// DMR set end of transmission (host→modem; one control byte).
pub const DMR_SET_EOT: u8 = 0x19;
/// DMR set CACH short LC data (host→modem; 9 bytes, 68 bits used).
pub const DMR_CACH_SHORT_LC: u8 = 0x1A;
/// DMR set idle message (host→modem; 33 bytes).
pub const DMR_IDLE: u8 = 0x1B;
/// DMR transmit start (host→modem).
pub const DMR_TX_START: u8 = 0x1C;
/// DMR transmission lost (modem→host; one control byte).
pub const DMR_LOST: u8 = 0x1D;
/// System Fusion (YSF) data frame (bidirectional; 120 bytes).
pub const YSF_DATA: u8 = 0x20;
/// System Fusion set end of transmission (host→modem).
pub const YSF_SET_EOT: u8 = 0x21;
/// System Fusion transmission lost (modem→host).
pub const YSF_LOST: u8 = 0x22;
/// Positive acknowledgement (modem→host).
pub const OP_ACK: u8 = 0x70;
/// Negative acknowledgement (modem→host).
pub const OP_NAK: u8 = 0x7F;

// ---- Fixed payload sizes, in bytes ----

const DSTAR_HEADER_LEN: usize = 41;
const DSTAR_DATA_LEN: usize = 12;
const DMR_BURST_LEN: usize = 33;
const DMR_CACH_LEN: usize = 9;
const YSF_DATA_LEN: usize = 120;
const CONFIG_LEN: usize = 6;
const STATUS_LEN: usize = 7;
const CAL_LEVEL_LEN: usize = 5;

/// The most bytes of firmware version text a Get Version reply carries.
pub const MAX_VERSION_TEXT: usize = 96;

/// The modem's operating state. The on-air values are 0..3 and 99 for
/// calibration, exactly as the specification numbers them.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ModeState {
    /// Receiving / not transmitting any mode.
    Idle,
    /// D-STAR.
    DStar,
    /// DMR.
    Dmr,
    /// System Fusion (YSF).
    Ysf,
    /// Calibration.
    Calibration,
}

impl ModeState {
    /// The wire value.
    pub const fn value(self) -> u8 {
        match self {
            ModeState::Idle => 0,
            ModeState::DStar => 1,
            ModeState::Dmr => 2,
            ModeState::Ysf => 3,
            ModeState::Calibration => 99,
        }
    }

    /// From a wire value, or [`Error::BadField`] if it is not one of them.
    pub const fn from_value(v: u8) -> Result<ModeState> {
        match v {
            0 => Ok(ModeState::Idle),
            1 => Ok(ModeState::DStar),
            2 => Ok(ModeState::Dmr),
            3 => Ok(ModeState::Ysf),
            99 => Ok(ModeState::Calibration),
            _ => Err(Error::BadField),
        }
    }
}

/// Why the modem sent a NAK. The numbers are the specification's.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum NakReason {
    /// The command byte is not one the modem knows.
    InvalidCommand,
    /// The command is not valid in the modem's current mode.
    WrongMode,
    /// The command was longer than the modem can hold.
    CommandTooLong,
    /// A field in the command was wrong.
    DataIncorrect,
    /// The modem had no buffer space for the data.
    NoBufferSpace,
}

impl NakReason {
    /// The wire value (1..5).
    pub const fn value(self) -> u8 {
        match self {
            NakReason::InvalidCommand => 1,
            NakReason::WrongMode => 2,
            NakReason::CommandTooLong => 3,
            NakReason::DataIncorrect => 4,
            NakReason::NoBufferSpace => 5,
        }
    }
}

/// The DMR control byte that rides with a DMR data or lost frame.
///
/// The slot bit is on both directions; the two sync bits are only set by
/// the modem when it reports a received frame.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct DmrControl {
    /// Set for slot 2, clear for slot 1.
    pub slot2: bool,
    /// The modem saw the data sync pattern (modem→host only).
    pub data_sync: bool,
    /// The modem saw the voice sync pattern (modem→host only).
    pub voice_sync: bool,
}

impl DmrControl {
    const SLOT2: u8 = 0x80;
    const DATA_SYNC: u8 = 0x40;
    const VOICE_SYNC: u8 = 0x20;

    /// The wire byte.
    pub const fn byte(self) -> u8 {
        let mut b = 0u8;
        if self.slot2 {
            b |= Self::SLOT2;
        }
        if self.data_sync {
            b |= Self::DATA_SYNC;
        }
        if self.voice_sync {
            b |= Self::VOICE_SYNC;
        }
        b
    }

    /// From a wire byte. Unknown bits are ignored, never an error.
    pub const fn from_byte(b: u8) -> DmrControl {
        DmrControl {
            slot2: b & Self::SLOT2 != 0,
            data_sync: b & Self::DATA_SYNC != 0,
            voice_sync: b & Self::VOICE_SYNC != 0,
        }
    }
}

/// The parameters a Set Config command carries.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Config {
    /// Inversion flags: 0x01 invert RX audio, 0x02 invert TX audio,
    /// 0x04 invert the transmit output line.
    pub invert: u8,
    /// Which modes to enable: 0x01 D-STAR, 0x02 DMR, 0x04 YSF.
    pub mode_enable: u8,
    /// Transmit delay, 0..100 ms.
    pub tx_delay_ms: u8,
    /// The mode to start in.
    pub init_state: ModeState,
    /// Receive input level adjust, 0..255.
    pub rx_level: u8,
    /// Transmit output level adjust, 0..255.
    pub tx_level: u8,
}

impl Config {
    fn parse(p: &[u8]) -> Result<Config> {
        if p.len() != CONFIG_LEN {
            return Err(Error::WrongLength);
        }
        Ok(Config {
            invert: p[0],
            mode_enable: p[1],
            tx_delay_ms: p[2],
            init_state: ModeState::from_value(p[3])?,
            rx_level: p[4],
            tx_level: p[5],
        })
    }

    fn payload(self) -> [u8; CONFIG_LEN] {
        [
            self.invert,
            self.mode_enable,
            self.tx_delay_ms,
            self.init_state.value(),
            self.rx_level,
            self.tx_level,
        ]
    }
}

/// The modem's current state, as a Get Status reply reports it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Status {
    /// Which modes are built-in and enabled (same bits as `mode_enable`).
    pub enabled_modes: u8,
    /// The current mode.
    pub state: ModeState,
    /// Internal flags: 0x01 means the transmitter is on.
    pub flags: u8,
    /// How many D-STAR frames the modem can still take.
    pub dstar_buf: u8,
    /// How many DMR slot-1 frames it can still take.
    pub dmr_slot1_buf: u8,
    /// How many DMR slot-2 frames it can still take.
    pub dmr_slot2_buf: u8,
    /// How many YSF frames it can still take.
    pub ysf_buf: u8,
}

impl Status {
    fn parse(p: &[u8]) -> Result<Status> {
        if p.len() != STATUS_LEN {
            return Err(Error::WrongLength);
        }
        Ok(Status {
            enabled_modes: p[0],
            state: ModeState::from_value(p[1])?,
            flags: p[2],
            dstar_buf: p[3],
            dmr_slot1_buf: p[4],
            dmr_slot2_buf: p[5],
            ysf_buf: p[6],
        })
    }

    fn payload(self) -> [u8; STATUS_LEN] {
        [
            self.enabled_modes,
            self.state.value(),
            self.flags,
            self.dstar_buf,
            self.dmr_slot1_buf,
            self.dmr_slot2_buf,
            self.ysf_buf,
        ]
    }
}

/// Copy a payload of exactly `N` bytes into a fixed array, or fail.
fn fixed<const N: usize>(p: &[u8]) -> Result<[u8; N]> {
    if p.len() != N {
        return Err(Error::WrongLength);
    }
    let mut a = [0u8; N];
    a.copy_from_slice(p);
    Ok(a)
}

/// A command from the host (Pi) to the modem (radio).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum HostCmd {
    /// Ask the modem for its version.
    GetVersion,
    /// Ask the modem for its status.
    GetStatus,
    /// Configure the modem.
    SetConfig(Config),
    /// Set the modem's mode.
    SetMode(ModeState),
    /// Calibration: turn the transmitter on (true) or off (false).
    CalTx(bool),
    /// A D-STAR header to transmit.
    DStarHeader([u8; DSTAR_HEADER_LEN]),
    /// A D-STAR voice/data frame to transmit.
    DStarData([u8; DSTAR_DATA_LEN]),
    /// D-STAR end of transmission.
    DStarEot,
    /// A DMR burst to transmit on a slot.
    DmrData {
        /// The slot (the sync bits are ignored on a host→modem frame).
        control: DmrControl,
        /// The 33-byte DMR burst.
        data: [u8; DMR_BURST_LEN],
    },
    /// Stop a DMR slot's transmission.
    DmrSetEot(DmrControl),
    /// The DMR CACH short LC data (9 bytes).
    DmrCachShortLc([u8; DMR_CACH_LEN]),
    /// The DMR idle burst to send in a quiet slot.
    DmrIdle([u8; DMR_BURST_LEN]),
    /// Put the modem into DMR mode and start transmitting.
    DmrTxStart,
    /// A System Fusion frame to transmit (120 bytes).
    YsfData([u8; YSF_DATA_LEN]),
    /// System Fusion end of transmission.
    YsfSetEot,
}

impl HostCmd {
    /// Parse a whole frame (header included) into a host command.
    pub fn parse(f: &[u8]) -> Result<HostCmd> {
        let ty = frame::frame_type(f).ok_or(Error::BadLength)?;
        let p = frame::payload(f).ok_or(Error::BadLength)?;
        match ty {
            GET_VERSION if p.is_empty() => Ok(HostCmd::GetVersion),
            GET_STATUS if p.is_empty() => Ok(HostCmd::GetStatus),
            SET_CONFIG => Ok(HostCmd::SetConfig(Config::parse(p)?)),
            SET_MODE if p.len() == 1 => Ok(HostCmd::SetMode(ModeState::from_value(p[0])?)),
            CAL if p.len() == 1 => Ok(HostCmd::CalTx(p[0] != 0)),
            DSTAR_HEADER => Ok(HostCmd::DStarHeader(fixed(p)?)),
            DSTAR_DATA => Ok(HostCmd::DStarData(fixed(p)?)),
            DSTAR_EOT if p.is_empty() => Ok(HostCmd::DStarEot),
            DMR_DATA if p.len() == DMR_BURST_LEN + 1 => Ok(HostCmd::DmrData {
                control: DmrControl::from_byte(p[0]),
                data: fixed(&p[1..])?,
            }),
            DMR_SET_EOT if p.len() == 1 => Ok(HostCmd::DmrSetEot(DmrControl::from_byte(p[0]))),
            DMR_CACH_SHORT_LC => Ok(HostCmd::DmrCachShortLc(fixed(p)?)),
            DMR_IDLE => Ok(HostCmd::DmrIdle(fixed(p)?)),
            DMR_TX_START if p.is_empty() => Ok(HostCmd::DmrTxStart),
            YSF_DATA => Ok(HostCmd::YsfData(fixed(p)?)),
            YSF_SET_EOT if p.is_empty() => Ok(HostCmd::YsfSetEot),
            GET_VERSION | GET_STATUS | SET_MODE | CAL | DSTAR_EOT | DMR_TX_START | YSF_SET_EOT => {
                Err(Error::WrongLength)
            }
            _ => Err(Error::UnknownType),
        }
    }

    /// Build the whole frame for this command into `out`, returning its
    /// length.
    pub fn write(&self, out: &mut [u8]) -> Result<usize> {
        match self {
            HostCmd::GetVersion => frame::build(GET_VERSION, &[], out),
            HostCmd::GetStatus => frame::build(GET_STATUS, &[], out),
            HostCmd::SetConfig(c) => frame::build(SET_CONFIG, &c.payload(), out),
            HostCmd::SetMode(m) => frame::build(SET_MODE, &[m.value()], out),
            HostCmd::CalTx(on) => frame::build(CAL, &[u8::from(*on)], out),
            HostCmd::DStarHeader(d) => frame::build(DSTAR_HEADER, d, out),
            HostCmd::DStarData(d) => frame::build(DSTAR_DATA, d, out),
            HostCmd::DStarEot => frame::build(DSTAR_EOT, &[], out),
            HostCmd::DmrData { control, data } => {
                let mut p = [0u8; DMR_BURST_LEN + 1];
                p[0] = control.byte();
                p[1..].copy_from_slice(data);
                frame::build(DMR_DATA, &p, out)
            }
            HostCmd::DmrSetEot(c) => frame::build(DMR_SET_EOT, &[c.byte()], out),
            HostCmd::DmrCachShortLc(d) => frame::build(DMR_CACH_SHORT_LC, d, out),
            HostCmd::DmrIdle(d) => frame::build(DMR_IDLE, d, out),
            HostCmd::DmrTxStart => frame::build(DMR_TX_START, &[], out),
            HostCmd::YsfData(d) => frame::build(YSF_DATA, d, out),
            HostCmd::YsfSetEot => frame::build(YSF_SET_EOT, &[], out),
        }
    }
}

/// A message from the modem (radio) to the host (Pi).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ModemMsg {
    /// The modem's version reply: a protocol version and firmware text.
    Version {
        /// The protocol version byte.
        proto: u8,
        /// The firmware text, up to [`MAX_VERSION_TEXT`] bytes.
        text: [u8; MAX_VERSION_TEXT],
        /// How many of `text` are real.
        text_len: usize,
    },
    /// The modem's status reply.
    Status(Status),
    /// A positive acknowledgement of the command byte it carries.
    Ack(u8),
    /// A negative acknowledgement: the command byte and the reason.
    Nak {
        /// The command that was rejected.
        cmd: u8,
        /// Why (see [`NakReason`]).
        reason: u8,
    },
    /// A calibration received-level report.
    CalLevel {
        /// Whether the input was inverted.
        inverted: bool,
        /// The maximum sample level seen.
        max: u16,
        /// The minimum sample level seen.
        min: u16,
    },
    /// A received D-STAR header.
    DStarHeader([u8; DSTAR_HEADER_LEN]),
    /// A received D-STAR voice/data frame.
    DStarData([u8; DSTAR_DATA_LEN]),
    /// A D-STAR transmission was lost.
    DStarLost,
    /// A received D-STAR end of transmission.
    DStarEot,
    /// A received DMR burst, with its control/sync byte.
    DmrData {
        /// The slot and which sync the modem saw.
        control: DmrControl,
        /// The 33-byte DMR burst.
        data: [u8; DMR_BURST_LEN],
    },
    /// A DMR transmission was lost on a slot.
    DmrLost(DmrControl),
    /// A received System Fusion frame.
    YsfData([u8; YSF_DATA_LEN]),
    /// A System Fusion transmission was lost.
    YsfLost,
}

impl ModemMsg {
    /// Build a Version reply from a firmware text (truncated to
    /// [`MAX_VERSION_TEXT`]).
    pub fn version(text: &[u8]) -> ModemMsg {
        let mut buf = [0u8; MAX_VERSION_TEXT];
        let n = core::cmp::min(text.len(), MAX_VERSION_TEXT);
        buf[..n].copy_from_slice(&text[..n]);
        ModemMsg::Version {
            proto: PROTOCOL_VERSION,
            text: buf,
            text_len: n,
        }
    }

    /// Parse a whole frame (header included) into a modem message.
    pub fn parse(f: &[u8]) -> Result<ModemMsg> {
        let ty = frame::frame_type(f).ok_or(Error::BadLength)?;
        let p = frame::payload(f).ok_or(Error::BadLength)?;
        match ty {
            GET_VERSION => {
                // proto byte then text.
                let proto = *p.first().ok_or(Error::WrongLength)?;
                let text = p.get(1..).unwrap_or(&[]);
                Ok(ModemMsg::version_with(proto, text))
            }
            GET_STATUS => Ok(ModemMsg::Status(Status::parse(p)?)),
            OP_ACK if p.len() == 1 => Ok(ModemMsg::Ack(p[0])),
            OP_NAK if p.len() == 2 => Ok(ModemMsg::Nak {
                cmd: p[0],
                reason: p[1],
            }),
            CAL if p.len() == CAL_LEVEL_LEN => Ok(ModemMsg::CalLevel {
                inverted: p[0] != 0,
                max: u16::from_be_bytes([p[1], p[2]]),
                min: u16::from_be_bytes([p[3], p[4]]),
            }),
            DSTAR_HEADER => Ok(ModemMsg::DStarHeader(fixed(p)?)),
            DSTAR_DATA => Ok(ModemMsg::DStarData(fixed(p)?)),
            DSTAR_LOST if p.is_empty() => Ok(ModemMsg::DStarLost),
            DSTAR_EOT if p.is_empty() => Ok(ModemMsg::DStarEot),
            DMR_DATA if p.len() == DMR_BURST_LEN + 1 => Ok(ModemMsg::DmrData {
                control: DmrControl::from_byte(p[0]),
                data: fixed(&p[1..])?,
            }),
            DMR_LOST if p.len() == 1 => Ok(ModemMsg::DmrLost(DmrControl::from_byte(p[0]))),
            YSF_DATA => Ok(ModemMsg::YsfData(fixed(p)?)),
            YSF_LOST if p.is_empty() => Ok(ModemMsg::YsfLost),
            OP_ACK | OP_NAK | CAL | DSTAR_LOST | DSTAR_EOT | DMR_LOST | YSF_LOST => {
                Err(Error::WrongLength)
            }
            _ => Err(Error::UnknownType),
        }
    }

    fn version_with(proto: u8, text: &[u8]) -> ModemMsg {
        let mut buf = [0u8; MAX_VERSION_TEXT];
        let n = core::cmp::min(text.len(), MAX_VERSION_TEXT);
        buf[..n].copy_from_slice(&text[..n]);
        ModemMsg::Version {
            proto,
            text: buf,
            text_len: n,
        }
    }

    /// Build the whole frame for this message into `out`, returning its
    /// length.
    pub fn write(&self, out: &mut [u8]) -> Result<usize> {
        match self {
            ModemMsg::Version {
                proto,
                text,
                text_len,
            } => {
                let n = core::cmp::min(*text_len, MAX_VERSION_TEXT);
                let mut p = [0u8; 1 + MAX_VERSION_TEXT];
                p[0] = *proto;
                p[1..1 + n].copy_from_slice(&text[..n]);
                frame::build(GET_VERSION, &p[..1 + n], out)
            }
            ModemMsg::Status(s) => frame::build(GET_STATUS, &s.payload(), out),
            ModemMsg::Ack(cmd) => frame::build(OP_ACK, &[*cmd], out),
            ModemMsg::Nak { cmd, reason } => frame::build(OP_NAK, &[*cmd, *reason], out),
            ModemMsg::CalLevel { inverted, max, min } => {
                let mut p = [0u8; CAL_LEVEL_LEN];
                p[0] = u8::from(*inverted) * 0x80;
                p[1..3].copy_from_slice(&max.to_be_bytes());
                p[3..5].copy_from_slice(&min.to_be_bytes());
                frame::build(CAL, &p, out)
            }
            ModemMsg::DStarHeader(d) => frame::build(DSTAR_HEADER, d, out),
            ModemMsg::DStarData(d) => frame::build(DSTAR_DATA, d, out),
            ModemMsg::DStarLost => frame::build(DSTAR_LOST, &[], out),
            ModemMsg::DStarEot => frame::build(DSTAR_EOT, &[], out),
            ModemMsg::DmrData { control, data } => {
                let mut p = [0u8; DMR_BURST_LEN + 1];
                p[0] = control.byte();
                p[1..].copy_from_slice(data);
                frame::build(DMR_DATA, &p, out)
            }
            ModemMsg::DmrLost(c) => frame::build(DMR_LOST, &[c.byte()], out),
            ModemMsg::YsfData(d) => frame::build(YSF_DATA, d, out),
            ModemMsg::YsfLost => frame::build(YSF_LOST, &[], out),
        }
    }
}

/// The length byte a whole frame of this payload size will carry, for tests
/// and callers that size a buffer. Returns `None` if the payload is too big
/// for a single-byte length.
pub const fn frame_len(payload_len: usize) -> Option<usize> {
    let total = HEADER + payload_len;
    if total > u8::MAX as usize {
        None
    } else {
        Some(total)
    }
}
