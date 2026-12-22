//! APRS for ShackBox, the open IC-705 firmware stack built on Open705.
//!
//! Everything here is `no_std`, allocation-free and portable: it takes the
//! FM discriminator at 24 kHz (Open705's `LINK_RATE`, 5 units a Hz) and
//! gives back the transmitter's instantaneous frequency at the same rate.
//! The crate has no idea it runs on a radio, so `cargo test` exercises all
//! of it on a PC.
//!
//! Layers, bottom up:
//! - [`crc`]: the AX.25 frame check sequence (CRC-16/X.25).
//! - [`afsk`]: Bell 202 AFSK 1200 baud demodulator and modulator.
//! - [`afsk_line`]: the same tones for packets already framed (FX.25, IL2P).
//! - [`hdlc`]: flags, bit stuffing, frame delimiting, FCS check.
//! - [`ax25`]: address fields, UI frames, TNC2 text.
//! - [`parse`]: APRS positions (plain, compressed, Mic-E), messages,
//!   objects and status.
//! - [`msg`]: building and fully parsing messages, acks, rejs,
//!   reply-acks, bulletins and announcements.
//! - [`msgbox`]: the message inbox/outbox state machine (retries,
//!   duplicates); it returns frames, never transmits.
//! - [`stations`]: a fixed-size table of stations heard, for the map.
//! - [`beacon`]: settings blocks (fixed position, SmartBeaconing, WSPR TX).
//! - [`Aprs`]: the whole receive and transmit chain in one struct.
#![cfg_attr(not(test), no_std)]

pub mod afsk;
pub mod afsk_line;
pub mod ax25;
pub mod beacon;
pub mod crc;
pub mod digi;
pub mod freq;
pub mod hdlc;
pub mod json;
pub mod map;
pub mod msg;
pub mod msgbox;
pub mod parse;
pub mod radar;
pub mod smartbeacon;
pub mod stations;

/// Discriminator and transmit sample rate, Hz (Open705 `LINK_RATE`).
pub const SAMPLE_RATE: u32 = 24_000;
/// Discriminator units per Hz of deviation (Open705 `LINK_DISC_PER_HZ`).
pub const DISC_PER_HZ: f32 = 5.0;
/// Transmit frequency full scale, Hz (Open705 `LINK_DEV_FULL`).
pub const DEV_FULL_HZ: f32 = 4000.0;

/// The receive and transmit chain for one radio.
pub struct Aprs {
    pub demod: afsk::Demod,
    pub hdlc: hdlc::Receiver,
    pub modulator: afsk::Modulator,
    pub stations: stations::Table,
    samples: u64,
    frames_ok: u32,
}

impl Aprs {
    pub const fn new() -> Self {
        Aprs {
            demod: afsk::Demod::new(),
            hdlc: hdlc::Receiver::new(),
            modulator: afsk::Modulator::new(),
            stations: stations::Table::new(),
            samples: 0,
            frames_ok: 0,
        }
    }

    /// Fill the tone tables and reset the receiver. Call before use.
    pub fn init(&mut self) {
        self.demod.init();
        self.hdlc.reset();
        self.modulator.init();
    }

    /// Seconds of discriminator processed since `init`.
    pub fn seconds(&self) -> u32 {
        (self.samples / SAMPLE_RATE as u64) as u32
    }

    /// Frames received with a good FCS.
    pub fn frames_ok(&self) -> u32 {
        self.frames_ok
    }

    /// Feed discriminator samples. Each good frame (FCS stripped) goes to
    /// `on_frame`, and stations with a position update the table.
    pub fn rx_samples(&mut self, x: &[i16], on_frame: &mut dyn FnMut(&[u8])) {
        for &s in x {
            self.samples += 1;
            if let Some(bit) = self.demod.push(s) {
                if let Some(n) = self.hdlc.push(bit) {
                    self.frames_ok += 1;
                    let frame = &self.hdlc.frame()[..n];
                    let now = (self.samples / SAMPLE_RATE as u64) as u32;
                    if let Some(f) = ax25::Frame::decode(frame) {
                        self.stations.heard(&f, now);
                    }
                    on_frame(frame);
                }
            }
        }
    }
}

impl Default for Aprs {
    fn default() -> Self {
        Self::new()
    }
}
