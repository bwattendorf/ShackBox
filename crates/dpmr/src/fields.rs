//! Field layouts of the decoded MI, CCH and END information
//! (TS 102 658 tables 5.2, 5.4, 5.5-5.8 and 5.43).

use crate::coding::{get_bits, set_bits};

/// Message frame header (one MI copy, 72 bits).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Header {
    /// Message_Type (4 bits): 0 Communications_Start, 1 Connection_Request,
    /// 2 Disconnect_Request, 3 ACK, ... (table 5.3).
    pub mt: u8,
    /// The 72 information bits, packed 9 bytes, first bit = MSB of byte 0.
    pub raw: [u8; 9],
    /// True when `mt` is 0, 1 or 2, whose parameters share the layout
    /// below (table 5.4); the remaining fields are 0 otherwise.
    pub parsed: bool,
    /// Called station or gateway (24 bits).
    pub called: u32,
    /// Calling station or gateway (24 bits).
    pub calling: u32,
    /// Communications mode M (3 bits): 0 voice, 1 voice + slow data,
    /// 2/3 data type 1/2, 4 packet, 5 voice + attached data, 6 by MI_TYPE.
    pub mode: u8,
    pub version: u8,
    /// Comms format F (2 bits).
    pub format: u8,
    pub emergency: bool,
    pub mi_type: u8,
    pub mi_det: u8,
}

impl Header {
    pub fn from_bits(b: &[u8; 72]) -> Self {
        let mut h = Header {
            mt: get_bits(b, 0, 4) as u8,
            ..Default::default()
        };
        for (i, byte) in h.raw.iter_mut().enumerate() {
            *byte = get_bits(b, i * 8, 8) as u8;
        }
        if h.mt <= 2 {
            h.parsed = true;
            h.called = get_bits(b, 4, 24);
            h.calling = get_bits(b, 28, 24);
            h.mode = get_bits(b, 52, 3) as u8;
            h.version = get_bits(b, 55, 2) as u8;
            h.format = get_bits(b, 57, 2) as u8;
            h.emergency = get_bits(b, 59, 1) == 1;
            // bit 60: PM (not applicable for these messages).
            h.mi_type = get_bits(b, 61, 3) as u8;
            h.mi_det = get_bits(b, 64, 8) as u8;
        }
        h
    }

    /// The 72 bits of a header of type 0-2 (for the test encoder).
    pub fn to_bits(&self) -> [u8; 72] {
        let mut b = [0u8; 72];
        set_bits(&mut b, 0, u32::from(self.mt), 4);
        set_bits(&mut b, 4, self.called, 24);
        set_bits(&mut b, 28, self.calling, 24);
        set_bits(&mut b, 52, u32::from(self.mode), 3);
        set_bits(&mut b, 55, u32::from(self.version), 2);
        set_bits(&mut b, 57, u32::from(self.format), 2);
        set_bits(&mut b, 59, u32::from(self.emergency), 1);
        set_bits(&mut b, 61, u32::from(self.mi_type), 3);
        set_bits(&mut b, 64, u32::from(self.mi_det), 8);
        b
    }
}

/// Control channel of one payload frame (41 bits).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Cch {
    /// Frame number 0-3 (frame 1-4 of the superframe).
    pub frame: u8,
    /// 12 bits: frame 1 called ID high, 2 called low, 3 calling high,
    /// 4 calling low.
    pub id12: u16,
    pub mode: u8,
    pub version: u8,
    pub format: u8,
    pub emergency: bool,
    /// Slow data, 18 bits.
    pub sld: u32,
}

impl Cch {
    pub fn from_bits(b: &[u8; 41]) -> Self {
        Cch {
            frame: get_bits(b, 0, 2) as u8,
            id12: get_bits(b, 2, 12) as u16,
            mode: get_bits(b, 14, 3) as u8,
            version: get_bits(b, 17, 2) as u8,
            format: get_bits(b, 19, 2) as u8,
            emergency: get_bits(b, 21, 1) == 1,
            // bit 22 reserved
            sld: get_bits(b, 23, 18),
        }
    }

    pub fn to_bits(&self) -> [u8; 41] {
        let mut b = [0u8; 41];
        set_bits(&mut b, 0, u32::from(self.frame), 2);
        set_bits(&mut b, 2, u32::from(self.id12), 12);
        set_bits(&mut b, 14, u32::from(self.mode), 3);
        set_bits(&mut b, 17, u32::from(self.version), 2);
        set_bits(&mut b, 19, u32::from(self.format), 2);
        set_bits(&mut b, 21, u32::from(self.emergency), 1);
        set_bits(&mut b, 23, self.sld, 18);
        b
    }
}

/// End frame information (17 bits).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct End {
    /// End type: 0 normal, 1 with status message.
    pub end_type: u8,
    pub arq: u8,
    pub tx_wait: u8,
    pub status: u8,
}

impl End {
    pub fn from_bits(b: &[u8; 17]) -> Self {
        End {
            end_type: get_bits(b, 0, 2) as u8,
            arq: get_bits(b, 2, 2) as u8,
            tx_wait: get_bits(b, 4, 4) as u8,
            status: get_bits(b, 8, 5) as u8,
        }
    }

    pub fn to_bits(&self) -> [u8; 17] {
        let mut b = [0u8; 17];
        set_bits(&mut b, 0, u32::from(self.end_type), 2);
        set_bits(&mut b, 2, u32::from(self.arq), 2);
        set_bits(&mut b, 4, u32::from(self.tx_wait), 4);
        set_bits(&mut b, 8, u32::from(self.status), 5);
        b
    }
}
