//! Outbound TSBK contents (TIA-102.AABC, standard manufacturer ID 0x00).
//! Byte 0: last block (bit 7), protected (bit 6), opcode (bits 5..0);
//! byte 1: manufacturer ID; bytes 2..9: the arguments; bytes 10..11: CRC.
//! Only the layouts listed in [`Tsbk`] are decoded; anything else
//! (other opcodes, other manufacturers, protected blocks) is returned
//! raw, never guessed.

/// Service options bit: emergency.
pub const SVC_EMERGENCY: u8 = 0x80;
/// Service options bit: protected (encrypted) call.
pub const SVC_PROTECTED: u8 = 0x40;

/// Opcodes decoded here.
pub mod op {
    /// Group voice channel grant.
    pub const GRP_V_CH_GRANT: u8 = 0x00;
    /// Group voice channel grant update (two channels).
    pub const GRP_V_CH_GRANT_UPDT: u8 = 0x02;
    /// Group voice channel grant update, explicit.
    pub const GRP_V_CH_GRANT_UPDT_EXP: u8 = 0x03;
    /// Identifier update for TDMA (Phase 2) channels.
    pub const IDEN_UP_TDMA: u8 = 0x33;
    /// Identifier update, VHF/UHF.
    pub const IDEN_UP_VU: u8 = 0x34;
    /// RFSS status broadcast.
    pub const RFSS_STS_BCST: u8 = 0x3A;
    /// Network status broadcast.
    pub const NET_STS_BCST: u8 = 0x3B;
    /// Adjacent site status broadcast.
    pub const ADJ_STS_BCST: u8 = 0x3C;
    /// Identifier update (general).
    pub const IDEN_UP: u8 = 0x3D;
}

/// A channel identifier: the identifier table entry (4 bits) and the
/// channel number (12 bits).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Channel(pub u16);

impl Channel {
    /// Identifier table entry, 0..15.
    pub fn iden(self) -> u8 {
        (self.0 >> 12) as u8
    }
    /// Channel number.
    pub fn number(self) -> u16 {
        self.0 & 0x0FFF
    }
}

/// One identifier table entry.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Iden {
    /// Entry number, 0..15.
    pub iden: u8,
    /// Base (channel 0) frequency in Hz.
    pub base_hz: u32,
    /// Channel spacing in Hz.
    pub spacing_hz: u32,
    /// Transmit offset as read (Hz, signed); not used for receive.
    pub tx_offset_hz: i32,
    /// Bandwidth field as sent (IDEN_UP: units of 125 Hz; VU/TDMA: the
    /// 4-bit code).
    pub bw_raw: u16,
    /// From IDEN_UP_TDMA: the channels are Phase 2 (TDMA).
    pub tdma: bool,
}

impl Iden {
    /// Frequency of channel number `n` in Hz, if it fits in 32 bits.
    pub fn freq(&self, n: u16) -> Option<u32> {
        let f = u64::from(self.base_hz) + u64::from(n) * u64::from(self.spacing_hz);
        u32::try_from(f).ok()
    }
}

/// Site identity (from RFSS or adjacent status).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Site {
    /// Location registration area.
    pub lra: u8,
    /// The four flag bits before the system ID, as sent.
    pub flags: u8,
    /// System ID (12 bits).
    pub sysid: u16,
    /// RFSS ID.
    pub rfss: u8,
    /// Site ID.
    pub site: u8,
    /// Control channel.
    pub channel: Channel,
    /// System service class.
    pub ssc: u8,
}

/// A decoded TSBK.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Tsbk {
    /// Group voice grant.
    Grant {
        /// Service options (see `SVC_*`).
        svc: u8,
        /// Voice channel.
        channel: Channel,
        /// Talkgroup.
        group: u16,
        /// Source unit.
        source: u32,
    },
    /// Grant update: up to two groups and their channels.
    GrantUpdate {
        /// First channel and group.
        a: (Channel, u16),
        /// Second channel and group.
        b: (Channel, u16),
    },
    /// Explicit grant update (separate transmit and receive channels).
    GrantUpdateExplicit {
        /// Service options.
        svc: u8,
        /// The site's transmit channel (what a receiver tunes to).
        tx: Channel,
        /// The site's receive channel.
        rx: Channel,
        /// Talkgroup.
        group: u16,
    },
    /// Identifier table update.
    Iden(Iden),
    /// Network status.
    Network {
        /// Location registration area.
        lra: u8,
        /// Wide area communications network ID (20 bits).
        wacn: u32,
        /// System ID.
        sysid: u16,
        /// Control channel.
        channel: Channel,
        /// System service class.
        ssc: u8,
    },
    /// This site's status.
    Rfss(Site),
    /// A neighbouring site.
    Adjacent(Site),
    /// Not decoded: shown raw.
    Raw,
}

fn be16(a: u8, b: u8) -> u16 {
    u16::from(a) << 8 | u16::from(b)
}

fn site(b: &[u8; 12]) -> Site {
    Site {
        lra: b[2],
        flags: b[3] >> 4,
        sysid: be16(b[3] & 0x0F, b[4]),
        rfss: b[5],
        site: b[6],
        channel: Channel(be16(b[7], b[8])),
        ssc: b[9],
    }
}

/// Last-block flag.
pub fn last(b: &[u8; 12]) -> bool {
    b[0] & 0x80 != 0
}

/// Protected flag (contents encrypted).
pub fn protected(b: &[u8; 12]) -> bool {
    b[0] & 0x40 != 0
}

/// Opcode.
pub fn opcode(b: &[u8; 12]) -> u8 {
    b[0] & 0x3F
}

/// Manufacturer ID.
pub fn mfid(b: &[u8; 12]) -> u8 {
    b[1]
}

/// Decode a 12-byte block whose CRC has been checked.
pub fn parse(b: &[u8; 12]) -> Tsbk {
    if protected(b) || mfid(b) != 0 {
        return Tsbk::Raw;
    }
    match opcode(b) {
        op::GRP_V_CH_GRANT => Tsbk::Grant {
            svc: b[2],
            channel: Channel(be16(b[3], b[4])),
            group: be16(b[5], b[6]),
            source: u32::from(b[7]) << 16 | u32::from(b[8]) << 8 | u32::from(b[9]),
        },
        op::GRP_V_CH_GRANT_UPDT => Tsbk::GrantUpdate {
            a: (Channel(be16(b[2], b[3])), be16(b[4], b[5])),
            b: (Channel(be16(b[6], b[7])), be16(b[8], b[9])),
        },
        op::GRP_V_CH_GRANT_UPDT_EXP => Tsbk::GrantUpdateExplicit {
            svc: b[2],
            tx: Channel(be16(b[4], b[5])),
            rx: Channel(be16(b[6], b[7])),
            group: be16(b[8], b[9]),
        },
        op::IDEN_UP => {
            // iden 4, bandwidth 9, tx offset 9 (sign + 8, x 250 kHz),
            // spacing 10 (x 125 Hz), base 32 (x 5 Hz)
            let w = u32::from(be16(b[2], b[3])) << 8 | u32::from(b[4]);
            let w = w << 8 | u32::from(b[5]); // 32 bits: 4+9+9+10
            let iden = (w >> 28) as u8;
            let bw = ((w >> 19) & 0x1FF) as u16;
            let off = (w >> 10) & 0x1FF;
            let spacing = w & 0x3FF;
            let mag = (off & 0xFF) as i32 * 250_000;
            let base = u32::from(be16(b[6], b[7])) << 16 | u32::from(be16(b[8], b[9]));
            Tsbk::Iden(Iden {
                iden,
                base_hz: base.saturating_mul(5),
                spacing_hz: spacing * 125,
                tx_offset_hz: if off & 0x100 != 0 { mag } else { -mag },
                bw_raw: bw,
                tdma: false,
            })
        }
        op::IDEN_UP_VU | op::IDEN_UP_TDMA => {
            // iden 4, bandwidth / channel type 4, tx offset 14 (sign + 13,
            // in channel spacings), spacing 10, base 32
            let w = u32::from(be16(b[2], b[3])) << 16 | u32::from(be16(b[4], b[5]));
            let iden = (w >> 28) as u8;
            let bw = ((w >> 24) & 0xF) as u16;
            let off = (w >> 10) & 0x3FFF;
            let spacing = (w & 0x3FF) * 125;
            let mag = (off & 0x1FFF) as i32 * spacing as i32;
            let base = u32::from(be16(b[6], b[7])) << 16 | u32::from(be16(b[8], b[9]));
            Tsbk::Iden(Iden {
                iden,
                base_hz: base.saturating_mul(5),
                spacing_hz: spacing,
                tx_offset_hz: if off & 0x2000 != 0 { mag } else { -mag },
                bw_raw: bw,
                tdma: opcode(b) == op::IDEN_UP_TDMA,
            })
        }
        op::NET_STS_BCST => Tsbk::Network {
            lra: b[2],
            wacn: u32::from(b[3]) << 12 | u32::from(b[4]) << 4 | u32::from(b[5] >> 4),
            sysid: be16(b[5] & 0x0F, b[6]),
            channel: Channel(be16(b[7], b[8])),
            ssc: b[9],
        },
        op::RFSS_STS_BCST => Tsbk::Rfss(site(b)),
        op::ADJ_STS_BCST => Tsbk::Adjacent(site(b)),
        _ => Tsbk::Raw,
    }
}
