//! Frames as bytes: the two header bytes, then per carrier the byte count,
//! data, CRC-16 and Reed-Solomon parity (data frames), or the fixed fields
//! of the control frames. This is what the modulator sends and what the
//! demodulator recovers. Layouts follow ardopcf's `EncodePSKData()`,
//! `EncodeFSKData()`, `EncodeARQConRequest()`, `EncodePing()`,
//! `Encode4FSKIDFrame()`, `EncodeConACKwTiming()`, `EncodePingAck()`,
//! `EncodeDATAACK()` and `EncodeDATANAK()` (MIT).

use crate::frames::{self, crc16_frame, Bandwidth, BandwidthSetting, FrameInfo, SESSION_FEC};
use crate::rs;
use crate::station::{Grid, StationId};

/// Largest encoded frame: 2 header bytes plus 8 carriers of 195 bytes.
pub const MAX_ENCODED: usize = 2 + 8 * 195;
/// Most user data in one frame (16QAM.2000: 8 x 128).
pub const MAX_DATA: usize = 1024;

/// Why a frame could not be built or read.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum EncodeError {
    /// Not a frame type, or the wrong kind for this call.
    FrameType,
    /// More data than the frame holds, or an output buffer too small.
    Length,
    /// The 600 baud FM-only frames are not built.
    Unsupported,
}

/// An encoded frame ready for the modulator.
#[derive(Clone)]
pub struct Encoded {
    pub bytes: [u8; MAX_ENCODED],
    pub len: usize,
}

impl Encoded {
    pub const fn new() -> Self {
        Encoded {
            bytes: [0; MAX_ENCODED],
            len: 0,
        }
    }

    pub fn as_slice(&self) -> &[u8] {
        &self.bytes[..self.len]
    }

    pub fn frame_type(&self) -> u8 {
        self.bytes[0]
    }

    fn header(&mut self, frame_type: u8, session: u8) {
        self.bytes[0] = frame_type;
        self.bytes[1] = frame_type ^ session;
        self.len = 2;
    }

    /// A short control frame (BREAK, IDLE, DISC, END, ConRejBusy, ConRejBW,
    /// DataACK, DataNAK): header only.
    pub fn control(&mut self, frame_type: u8, session: u8) -> Result<(), EncodeError> {
        if !frames::is_short_control(frame_type) {
            return Err(EncodeError::FrameType);
        }
        self.header(frame_type, session);
        Ok(())
    }

    /// DataACK carrying `quality` (0..100).
    pub fn ack(&mut self, quality: u8, session: u8) {
        self.header(frames::ack_type(quality), session);
    }

    /// DataNAK carrying `quality`.
    pub fn nak(&mut self, quality: u8, session: u8) {
        self.header(frames::nak_type(quality), session);
    }

    /// Connect request from `caller` to `target`; always session 0xFF.
    pub fn con_req(&mut self, bw: BandwidthSetting, caller: &StationId, target: &StationId) {
        self.header(bw.con_req(), SESSION_FEC);
        self.two_fields(&caller.packed(), &target.packed());
    }

    /// PING from `caller` to `target`.
    pub fn ping(&mut self, caller: &StationId, target: &StationId) {
        self.header(frames::PING, SESSION_FEC);
        self.two_fields(&caller.packed(), &target.packed());
    }

    /// ID frame: call sign and grid square.
    pub fn id(&mut self, call: &StationId, grid: &Grid) {
        self.header(frames::ID_FRAME, SESSION_FEC);
        self.two_fields(&call.packed(), &grid.packed());
    }

    fn two_fields(&mut self, a: &[u8; 6], b: &[u8; 6]) {
        self.bytes[2..8].copy_from_slice(a);
        self.bytes[8..14].copy_from_slice(b);
        let (d, p) = self.bytes[2..18].split_at_mut(12);
        // 12 data + 4 parity is always a valid length.
        let _ = rs::encode(d, p);
        self.len = 18;
    }

    /// ConAck for `bw` reporting the received leader length (ms, sent in
    /// tens of ms, three copies).
    pub fn con_ack(&mut self, bw: Bandwidth, leader_ms: u32, session: u8) {
        self.header(bw.con_ack(), session);
        let t = if leader_ms > 2550 {
            0
        } else {
            (leader_ms / 10) as u8
        };
        self.bytes[2..5].fill(t);
        self.len = 5;
    }

    /// PingAck with S:N (dB, -10..=21) and quality (30..100).
    pub fn ping_ack(&mut self, sn_db: i32, quality: u8) {
        self.header(frames::PING_ACK, SESSION_FEC);
        let sn = if sn_db >= 21 {
            0xF8
        } else {
            (((sn_db + 10) & 0x1F) << 3) as u8
        };
        let q = ((quality as i32 - 30).max(0) / 10) as u8 & 7;
        self.bytes[2..5].fill(sn + q);
        self.len = 5;
    }

    /// A data frame: `data` split over the carriers, each carrier with its
    /// byte count, CRC and RS parity. Carriers past the data carry a count
    /// of zero.
    pub fn data(&mut self, frame_type: u8, session: u8, data: &[u8]) -> Result<usize, EncodeError> {
        let info = frames::info(frame_type).ok_or(EncodeError::FrameType)?;
        if !frames::is_data(frame_type) {
            return Err(EncodeError::FrameType);
        }
        if info.baud == 600 {
            return Err(EncodeError::Unsupported);
        }
        let dl = info.data_len as usize;
        let rl = info.rs_len as usize;
        let per = dl + 3 + rl;
        let take = data.len().min(info.capacity());
        self.header(frame_type, session);
        let mut src = 0;
        for c in 0..info.carriers as usize {
            let blk = &mut self.bytes[2 + c * per..2 + (c + 1) * per];
            blk.fill(0);
            let n = (take - src).min(dl);
            blk[0] = n as u8;
            blk[1..1 + n].copy_from_slice(&data[src..src + n]);
            src += n;
            let crc = crc16_frame(&blk[..dl + 1], frame_type);
            blk[dl + 1..dl + 3].copy_from_slice(&crc);
            let (d, p) = blk.split_at_mut(dl + 3);
            rs::encode(d, p).map_err(|_| EncodeError::Length)?;
        }
        self.len = 2 + info.carriers as usize * per;
        Ok(take)
    }
}

impl Default for Encoded {
    fn default() -> Self {
        Self::new()
    }
}

/// Check and correct one carrier's block of a data frame (count, data,
/// CRC, parity) in place. Returns the user bytes `blk[1..1 + n]` count, or
/// `None` if the RS decoder gave up, the CRC failed or the count is
/// impossible. ardopcf also runs the RS decoder before the CRC.
pub fn check_carrier(frame_type: u8, info: &FrameInfo, blk: &mut [u8]) -> Option<(usize, usize)> {
    let dl = info.data_len as usize;
    let rl = info.rs_len as usize;
    if blk.len() != dl + 3 + rl {
        return None;
    }
    let fixed = rs::decode(blk, rl).ok()?;
    let n = blk[0] as usize;
    if n > dl || crc16_frame(&blk[..dl + 1], frame_type) != [blk[dl + 1], blk[dl + 2]] {
        return None;
    }
    Some((n, fixed))
}

/// Correct the 16 bytes of a ConReq, Ping or ID frame and split them into
/// the two six-byte fields.
pub fn check_fields(blk: &mut [u8; 16]) -> Option<([u8; 6], [u8; 6], usize)> {
    let fixed = rs::decode(blk, 4).ok()?;
    let mut a = [0u8; 6];
    let mut b = [0u8; 6];
    a.copy_from_slice(&blk[..6]);
    b.copy_from_slice(&blk[6..12]);
    Some((a, b, fixed))
}

/// The value two of the three copies agree on (ConAck, PingAck).
pub fn vote3(b: &[u8]) -> Option<u8> {
    if b.len() < 3 {
        return None;
    }
    if b[0] == b[1] || b[0] == b[2] {
        Some(b[0])
    } else if b[1] == b[2] {
        Some(b[1])
    } else {
        None
    }
}

/// S:N (dB) and quality from a PingAck's byte.
pub fn ping_ack_values(v: u8) -> (i32, u8) {
    (((v & 0xF8) >> 3) as i32 - 10, (v & 7) * 10 + 30)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn data_frame_layout_and_check() {
        let mut e = Encoded::new();
        let msg: Vec<u8> = (0..100u8).collect();
        // 4PSK.500.100.E: 2 carriers of 64
        assert_eq!(e.data(0x50, 0x3C, &msg), Ok(100));
        assert_eq!(e.len, 2 + 2 * (64 + 3 + 32));
        assert_eq!(e.bytes[0], 0x50);
        assert_eq!(e.bytes[1], 0x50 ^ 0x3C);
        assert_eq!(e.bytes[2], 64);
        assert_eq!(e.bytes[2 + 99], 36);
        let info = frames::info(0x50).unwrap();
        for c in 0..2 {
            let mut blk = e.bytes[2 + c * 99..2 + (c + 1) * 99].to_vec();
            blk[5] ^= 0x55;
            blk[40] ^= 0x01;
            let (n, fixed) = check_carrier(0x50, &info, &mut blk).unwrap();
            assert_eq!(fixed, 2);
            assert_eq!(&blk[1..1 + n], &msg[c * 64..c * 64 + n]);
        }
        // The CRC carries the frame type: the same block read as 0x51 fails.
        let mut blk = e.bytes[2..101].to_vec();
        assert!(check_carrier(0x51, &info, &mut blk).is_none());
    }

    #[test]
    fn empty_carriers_and_overflow() {
        let mut e = Encoded::new();
        assert_eq!(e.data(0x70, 1, &[7u8; 10]), Ok(10));
        assert_eq!(e.bytes[2 + 99], 0, "second carrier carries nothing");
        assert_eq!(e.data(0x42, 1, &[7u8; 40]), Ok(16), "short 4PSK holds 16");
        assert_eq!(e.data(0x7A, 1, &[1]), Err(EncodeError::Unsupported));
        assert_eq!(e.data(0x23, 1, &[1]), Err(EncodeError::FrameType));
    }

    #[test]
    fn control_frames() {
        let mut e = Encoded::new();
        e.ack(100, 0x21);
        assert_eq!(e.as_slice(), &[0xFF, 0xFF ^ 0x21]);
        e.ack(38, 0x21);
        assert_eq!(e.bytes[0], 0xE0);
        e.nak(70, 0x21);
        assert_eq!(e.bytes[0], 70 / 2 - 19);
        e.con_ack(Bandwidth::B500, 250, 0x21);
        assert_eq!(e.as_slice(), &[0x3A, 0x3A ^ 0x21, 25, 25, 25]);
        e.ping_ack(5, 80);
        assert_eq!(ping_ack_values(vote3(&e.bytes[2..5]).unwrap()), (5, 80));
        assert!(e.control(0x50, 1).is_err());
    }

    #[test]
    fn con_req_fields_survive_two_errors() {
        let a = StationId::parse(b"W1BAW-7").unwrap();
        let b = StationId::parse(b"N0CALL").unwrap();
        let mut e = Encoded::new();
        e.con_req(
            BandwidthSetting {
                bandwidth: Bandwidth::B2000,
                forced: false,
            },
            &a,
            &b,
        );
        assert_eq!(e.len, 18);
        assert_eq!(e.bytes[0], 0x34);
        assert_eq!(e.bytes[1], 0x34 ^ 0xFF);
        let mut blk = [0u8; 16];
        blk.copy_from_slice(&e.bytes[2..18]);
        blk[0] ^= 0xFF;
        blk[15] ^= 0x10;
        let (x, y, fixed) = check_fields(&mut blk).unwrap();
        assert_eq!(fixed, 2);
        assert_eq!(StationId::from_packed(&x).unwrap(), a);
        assert_eq!(StationId::from_packed(&y).unwrap(), b);
    }
}
