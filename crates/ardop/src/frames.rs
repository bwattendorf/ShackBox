//! ARDOP frame types: codes, what each one carries and how it is sent, the
//! ten-symbol frame-type header, the CRCs and the session ID.
//!
//! Codes and parameters are those of the ARDOP specification (Appendix B,
//! rev 2.0, 2017-11-27) as implemented by ardopcf (`FrameInfo()` in
//! `ARDOPC.c`, MIT); the two agree for every type listed here.

/// DataNAK with a 5-bit quality: 0x00..=0x1F.
pub const DATA_NAK_MIN: u8 = 0x00;
pub const DATA_NAK_MAX: u8 = 0x1F;
pub const BREAK: u8 = 0x23;
pub const IDLE: u8 = 0x24;
pub const DISC: u8 = 0x29;
pub const END: u8 = 0x2C;
pub const CON_REJ_BUSY: u8 = 0x2D;
pub const CON_REJ_BW: u8 = 0x2E;
pub const ID_FRAME: u8 = 0x30;
/// ConReq200M..ConReq2000M are 0x31..=0x34, ConReq200F..ConReq2000F 0x35..=0x38.
pub const CON_REQ_MIN: u8 = 0x31;
pub const CON_REQ_MAX: u8 = 0x38;
/// ConAck200, 500, 1000, 2000.
pub const CON_ACK_MIN: u8 = 0x39;
pub const CON_ACK_MAX: u8 = 0x3C;
pub const PING_ACK: u8 = 0x3D;
pub const PING: u8 = 0x3E;
/// DataACK with a 5-bit quality: 0xE0..=0xFF.
pub const DATA_ACK_MIN: u8 = 0xE0;

/// Session ID used by unconnected frames (ConReq, Ping, ID, FEC data).
pub const SESSION_FEC: u8 = 0xFF;

/// How a frame's data is modulated.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Modulation {
    /// One carrier, four tones.
    Fsk4,
    /// Differential 4PSK, 100 baud, 1 to 8 carriers.
    Psk4,
    /// Differential 8PSK.
    Psk8,
    /// Differential 8PSK phase plus two amplitudes.
    Qam16,
}

impl Modulation {
    /// Bits a symbol carries.
    pub fn bits(self) -> usize {
        match self {
            Modulation::Fsk4 | Modulation::Psk4 => 2,
            Modulation::Psk8 => 3,
            Modulation::Qam16 => 4,
        }
    }
}

/// What a frame type carries and how.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FrameInfo {
    pub modulation: Modulation,
    /// Carriers: 1, 2, 4 or 8.
    pub carriers: u8,
    /// Symbol rate of the data part (the header is always 50 baud 4FSK).
    pub baud: u16,
    /// Data bytes per carrier (0 for control frames).
    pub data_len: u16,
    /// Reed-Solomon parity bytes per carrier.
    pub rs_len: u16,
    /// Quality below which ardopcf treats a decode as doubtful.
    pub quality_threshold: u8,
}

impl FrameInfo {
    const fn new(
        modulation: Modulation,
        carriers: u8,
        baud: u16,
        data_len: u16,
        rs_len: u16,
        q: u8,
    ) -> Self {
        FrameInfo {
            modulation,
            carriers,
            baud,
            data_len,
            rs_len,
            quality_threshold: q,
        }
    }

    /// Bytes sent on each carrier after the header. Data frames add a byte
    /// count and a 2-byte CRC to the data; ConReq, Ping and ID frames carry
    /// 12 bytes and 4 RS bytes; ConAck and PingAck 3 bytes.
    pub fn bytes_per_carrier(&self, frame_type: u8) -> usize {
        if is_data(frame_type) {
            if self.baud == 600 {
                // three RS blocks of (data/3 + 3 + rs/3)
                3 * (self.data_len as usize / 3 + 3 + self.rs_len as usize / 3)
            } else {
                self.data_len as usize + 3 + self.rs_len as usize
            }
        } else {
            self.data_len as usize + self.rs_len as usize
        }
    }

    /// Most user bytes the frame carries (all carriers).
    pub fn capacity(&self) -> usize {
        self.data_len as usize * self.carriers as usize
    }
}

/// The parameters of `frame_type`, or `None` for an unused code.
pub fn info(frame_type: u8) -> Option<FrameInfo> {
    use Modulation::*;
    let t = frame_type;
    let i = match t {
        DATA_NAK_MIN..=DATA_NAK_MAX | DATA_ACK_MIN..=0xFF => FrameInfo::new(Fsk4, 1, 50, 0, 0, 60),
        BREAK | IDLE | DISC | END | CON_REJ_BUSY | CON_REJ_BW => {
            FrameInfo::new(Fsk4, 1, 50, 0, 0, 60)
        }
        ID_FRAME | CON_REQ_MIN..=CON_REQ_MAX | PING => FrameInfo::new(Fsk4, 1, 50, 12, 4, 50),
        CON_ACK_MIN..=CON_ACK_MAX | PING_ACK => FrameInfo::new(Fsk4, 1, 50, 3, 0, 50),
        0x40 | 0x41 => FrameInfo::new(Psk4, 1, 100, 64, 32, 30),
        0x42 | 0x43 => FrameInfo::new(Psk4, 1, 100, 16, 8, 30),
        0x44 | 0x45 => FrameInfo::new(Psk8, 1, 100, 108, 36, 30),
        0x46 | 0x47 => FrameInfo::new(Qam16, 1, 100, 128, 64, 30),
        0x48 | 0x49 => FrameInfo::new(Fsk4, 1, 50, 16, 4, 30),
        0x4A | 0x4B => FrameInfo::new(Fsk4, 1, 100, 64, 16, 30),
        0x4C | 0x4D => FrameInfo::new(Fsk4, 1, 100, 32, 8, 30),
        0x50 | 0x51 => FrameInfo::new(Psk4, 2, 100, 64, 32, 50),
        0x52 | 0x53 => FrameInfo::new(Psk8, 2, 100, 108, 36, 50),
        0x54 | 0x55 => FrameInfo::new(Qam16, 2, 100, 128, 64, 50),
        0x60 | 0x61 => FrameInfo::new(Psk4, 4, 100, 64, 32, 50),
        0x62 | 0x63 => FrameInfo::new(Psk8, 4, 100, 108, 36, 50),
        0x64 | 0x65 => FrameInfo::new(Qam16, 4, 100, 128, 64, 50),
        0x70 | 0x71 => FrameInfo::new(Psk4, 8, 100, 64, 32, 50),
        0x72 | 0x73 => FrameInfo::new(Psk8, 8, 100, 108, 36, 50),
        0x74 | 0x75 => FrameInfo::new(Qam16, 8, 100, 128, 64, 50),
        0x7A | 0x7B => FrameInfo::new(Fsk4, 1, 600, 600, 150, 30),
        0x7C | 0x7D => FrameInfo::new(Fsk4, 1, 600, 200, 50, 30),
        _ => return None,
    };
    Some(i)
}

/// True for the data frames (even and odd types 0x40..=0x7D in use).
pub fn is_data(frame_type: u8) -> bool {
    (0x40..=0x7D).contains(&frame_type) && info(frame_type).is_some()
}

/// True for the data frames this crate can modulate and demodulate: all
/// but the 600 baud FM-only 4FSK frames (0x7A..=0x7D).
pub fn is_supported(frame_type: u8) -> bool {
    info(frame_type).is_some_and(|i| i.baud != 600)
}

/// True for short control frames (header only).
pub fn is_short_control(frame_type: u8) -> bool {
    frame_type <= DATA_NAK_MAX
        || frame_type >= DATA_ACK_MIN
        || matches!(
            frame_type,
            BREAK | IDLE | DISC | END | CON_REJ_BUSY | CON_REJ_BW
        )
}

pub fn is_ack(frame_type: u8) -> bool {
    frame_type >= DATA_ACK_MIN
}

pub fn is_nak(frame_type: u8) -> bool {
    frame_type <= DATA_NAK_MAX
}

pub fn is_con_req(frame_type: u8) -> bool {
    (CON_REQ_MIN..=CON_REQ_MAX).contains(&frame_type)
}

pub fn is_con_ack(frame_type: u8) -> bool {
    (CON_ACK_MIN..=CON_ACK_MAX).contains(&frame_type)
}

/// Odd member of an even/odd data pair (or any odd code).
pub fn is_odd(frame_type: u8) -> bool {
    frame_type & 1 == 1
}

/// Every frame type with a code (control and data), for a receiver that
/// accepts anything.
pub fn all_types() -> impl Iterator<Item = u8> {
    (0u8..=255).filter(|&t| info(t).is_some())
}

/// Quality (0..100) to the 5-bit field of an ACK or NAK: `max(0, q/2 - 19)`,
/// so 38 and below all read as 38.
pub fn quality_to_field(quality: u8) -> u8 {
    let q = quality.min(100) as i32;
    (q / 2 - 19).clamp(0, 31) as u8
}

/// The 5-bit field back to a quality, 38..=100.
pub fn field_to_quality(field: u8) -> u8 {
    38 + 2 * (field & 0x1F)
}

/// DataACK frame type for a quality.
pub fn ack_type(quality: u8) -> u8 {
    DATA_ACK_MIN + quality_to_field(quality)
}

/// DataNAK frame type for a quality.
pub fn nak_type(quality: u8) -> u8 {
    quality_to_field(quality)
}

/// Bandwidth of a session or a connect request.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Bandwidth {
    B200,
    B500,
    B1000,
    B2000,
}

impl Bandwidth {
    pub fn hz(self) -> u16 {
        match self {
            Bandwidth::B200 => 200,
            Bandwidth::B500 => 500,
            Bandwidth::B1000 => 1000,
            Bandwidth::B2000 => 2000,
        }
    }

    pub fn from_hz(hz: u16) -> Option<Bandwidth> {
        match hz {
            200 => Some(Bandwidth::B200),
            500 => Some(Bandwidth::B500),
            1000 => Some(Bandwidth::B1000),
            2000 => Some(Bandwidth::B2000),
            _ => None,
        }
    }

    fn index(self) -> u8 {
        match self {
            Bandwidth::B200 => 0,
            Bandwidth::B500 => 1,
            Bandwidth::B1000 => 2,
            Bandwidth::B2000 => 3,
        }
    }

    fn from_index(i: u8) -> Bandwidth {
        match i & 3 {
            0 => Bandwidth::B200,
            1 => Bandwidth::B500,
            2 => Bandwidth::B1000,
            _ => Bandwidth::B2000,
        }
    }

    /// ConAck frame type confirming this bandwidth.
    pub fn con_ack(self) -> u8 {
        CON_ACK_MIN + self.index()
    }

    /// The bandwidth a ConAck confirms.
    pub fn from_con_ack(frame_type: u8) -> Option<Bandwidth> {
        is_con_ack(frame_type).then(|| Bandwidth::from_index(frame_type - CON_ACK_MIN))
    }
}

/// A station's bandwidth setting: a maximum to negotiate down from, or a
/// forced value.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct BandwidthSetting {
    pub bandwidth: Bandwidth,
    pub forced: bool,
}

impl BandwidthSetting {
    /// ConReq frame type asking for this setting.
    pub fn con_req(self) -> u8 {
        CON_REQ_MIN + self.bandwidth.index() + if self.forced { 4 } else { 0 }
    }

    /// The setting a ConReq asks for.
    pub fn from_con_req(frame_type: u8) -> Option<BandwidthSetting> {
        is_con_req(frame_type).then(|| {
            let k = frame_type - CON_REQ_MIN;
            BandwidthSetting {
                bandwidth: Bandwidth::from_index(k & 3),
                forced: k >= 4,
            }
        })
    }

    /// The answering station's choice (rules 1.2 and 1.3 of Appendix D, as
    /// ardopcf's `IRSNegotiateBW()` does it): the ConAck bandwidth, or
    /// `None` for ConRejBW.
    pub fn negotiate(self, request: BandwidthSetting) -> Option<Bandwidth> {
        let mine = self.bandwidth;
        let theirs = request.bandwidth;
        if self.forced {
            // Ours is fixed: they must allow it (their max at or above ours)
            // or force exactly ours.
            let ok = if request.forced {
                theirs == mine
            } else {
                theirs.index() >= mine.index()
            };
            return ok.then_some(mine);
        }
        if mine == Bandwidth::B200 {
            // ardopcf accepts every MAX request and 200 FORCED here.
            let ok = !request.forced || theirs == Bandwidth::B200;
            return ok.then_some(Bandwidth::B200);
        }
        if request.forced {
            // Their fixed value must be within our maximum.
            return (theirs.index() <= mine.index()).then_some(theirs);
        }
        // Both maxima: the lower.
        Some(Bandwidth::from_index(theirs.index().min(mine.index())))
    }
}

/// The parity symbol of the frame-type header: 1 XOR the four 2-bit
/// symbols of the type byte.
pub fn type_parity(frame_type: u8) -> u8 {
    let mut p = 1u8;
    for k in 0..4 {
        p ^= (frame_type >> (6 - 2 * k)) & 3;
    }
    p & 3
}

/// The ten 4FSK symbols (0..=3) of the frame-type header: the type, its
/// parity, the type XOR the session ID, and the type's parity again (both
/// parity symbols come from the plain type byte, as ardopcf sends them).
pub fn header_symbols(frame_type: u8, session: u8) -> [u8; 10] {
    let mut s = [0u8; 10];
    let p = type_parity(frame_type);
    let second = frame_type ^ session;
    for k in 0..4 {
        s[k] = (frame_type >> (6 - 2 * k)) & 3;
        s[5 + k] = (second >> (6 - 2 * k)) & 3;
    }
    s[4] = p;
    s[9] = p;
    s
}

/// The CRC-16 ardopcf calls CCITT (x^16 + x^12 + x^5 + 1): register starts
/// at 0xFFFF, data bits are shifted in most significant first, and 0x8810
/// is XORed in when the bit shifted out was set. Ported from ardopcf's
/// `GenCRC16()`; it must match bit for bit to interoperate.
pub fn crc16(data: &[u8]) -> u16 {
    let mut reg: u32 = 0xFFFF;
    for &b in data {
        for i in (0..8).rev() {
            let bit = ((b >> i) & 1) as u32;
            let top = reg & 0x8000 != 0;
            reg = ((reg << 1) | bit) & 0xFFFF;
            if top {
                reg ^= 0x8810;
            }
        }
    }
    reg as u16
}

/// The two CRC bytes appended to a carrier's count and data: high byte,
/// then low byte XOR the frame type.
pub fn crc16_frame(data: &[u8], frame_type: u8) -> [u8; 2] {
    let c = crc16(data);
    [(c >> 8) as u8, (c as u8) ^ frame_type]
}

/// ardopcf's CRC-8 (x^8 + x^7 + x^3 + x^2 + 1 written as 0xC6, register
/// from 0xFF, same shift-in form as [`crc16`]).
pub fn crc8(data: &[u8]) -> u8 {
    let mut reg: u32 = 0xFF;
    for &b in data {
        for i in (0..8).rev() {
            let bit = ((b >> i) & 1) as u32;
            let top = reg & 0x80 != 0;
            reg = ((reg << 1) | bit) & 0xFF;
            if top {
                reg ^= 0xC6;
            }
        }
    }
    reg as u8
}

/// Session ID of a connection: CRC-8 of the caller's and the target's
/// canonical call signs ("CALL" or "CALL-SSID") one after the other, 0xFF
/// remapped to 0 (0xFF is kept for unconnected frames).
pub fn session_id(caller: &[u8], target: &[u8]) -> u8 {
    let mut buf = [0u8; 24];
    let n = caller.len().min(12);
    let m = target.len().min(12);
    buf[..n].copy_from_slice(&caller[..n]);
    buf[n..n + m].copy_from_slice(&target[..m]);
    match crc8(&buf[..n + m]) {
        0xFF => 0,
        id => id,
    }
}

/// A short name for a frame type, as ardopcf logs them (data types end in
/// `.E` or `.O`).
pub fn name(frame_type: u8) -> &'static str {
    match frame_type {
        DATA_NAK_MIN..=DATA_NAK_MAX => "DataNAK",
        DATA_ACK_MIN..=0xFF => "DataACK",
        BREAK => "BREAK",
        IDLE => "IDLE",
        DISC => "DISC",
        END => "END",
        CON_REJ_BUSY => "ConRejBusy",
        CON_REJ_BW => "ConRejBW",
        ID_FRAME => "IDFrame",
        0x31 => "ConReq200M",
        0x32 => "ConReq500M",
        0x33 => "ConReq1000M",
        0x34 => "ConReq2000M",
        0x35 => "ConReq200F",
        0x36 => "ConReq500F",
        0x37 => "ConReq1000F",
        0x38 => "ConReq2000F",
        0x39 => "ConAck200",
        0x3A => "ConAck500",
        0x3B => "ConAck1000",
        0x3C => "ConAck2000",
        PING_ACK => "PingAck",
        PING => "Ping",
        0x40 => "4PSK.200.100.E",
        0x41 => "4PSK.200.100.O",
        0x42 => "4PSK.200.100S.E",
        0x43 => "4PSK.200.100S.O",
        0x44 => "8PSK.200.100.E",
        0x45 => "8PSK.200.100.O",
        0x46 => "16QAM.200.100.E",
        0x47 => "16QAM.200.100.O",
        0x48 => "4FSK.200.50S.E",
        0x49 => "4FSK.200.50S.O",
        0x4A => "4FSK.500.100.E",
        0x4B => "4FSK.500.100.O",
        0x4C => "4FSK.500.100S.E",
        0x4D => "4FSK.500.100S.O",
        0x50 => "4PSK.500.100.E",
        0x51 => "4PSK.500.100.O",
        0x52 => "8PSK.500.100.E",
        0x53 => "8PSK.500.100.O",
        0x54 => "16QAM.500.100.E",
        0x55 => "16QAM.500.100.O",
        0x60 => "4PSK.1000.100.E",
        0x61 => "4PSK.1000.100.O",
        0x62 => "8PSK.1000.100.E",
        0x63 => "8PSK.1000.100.O",
        0x64 => "16QAM.1000.100.E",
        0x65 => "16QAM.1000.100.O",
        0x70 => "4PSK.2000.100.E",
        0x71 => "4PSK.2000.100.O",
        0x72 => "8PSK.2000.100.E",
        0x73 => "8PSK.2000.100.O",
        0x74 => "16QAM.2000.100.E",
        0x75 => "16QAM.2000.100.O",
        0x7A => "4FSK.2000.600.E",
        0x7B => "4FSK.2000.600.O",
        0x7C => "4FSK.2000.600S.E",
        0x7D => "4FSK.2000.600S.O",
        _ => "",
    }
}

/// Data frame types ARQ uses at each session bandwidth, most robust first
/// (ardopcf's `DataModes200` .. `DataModes2000`, SSB lists; the 600 baud FM
/// list is not used). Even members; the odd one is the code plus one.
pub fn arq_modes(bw: Bandwidth) -> &'static [u8] {
    match bw {
        Bandwidth::B200 => &[0x48, 0x42, 0x40, 0x44, 0x46],
        Bandwidth::B500 => &[0x48, 0x42, 0x40, 0x50, 0x52, 0x54],
        Bandwidth::B1000 => &[0x4C, 0x4A, 0x50, 0x60, 0x62, 0x64],
        Bandwidth::B2000 => &[0x4C, 0x4A, 0x50, 0x60, 0x70, 0x72, 0x74],
    }
}

/// Average quality above which ardopcf shifts up from each mode of
/// [`arq_modes`] (`GetShiftUpThresholds()`); the last is never used.
pub fn shift_up_thresholds(bw: Bandwidth) -> &'static [u8] {
    match bw {
        Bandwidth::B200 => &[82, 84, 84, 85, 0],
        Bandwidth::B500 => &[80, 84, 84, 75, 79, 0],
        Bandwidth::B1000 => &[80, 80, 80, 80, 75, 0],
        Bandwidth::B2000 => &[80, 80, 80, 76, 85, 75, 0],
    }
}
