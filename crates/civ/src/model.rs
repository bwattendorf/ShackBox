//! A model of the radio for host tests and a PC simulator. It holds the
//! protected settings (transmit switch, power cap, TX band limits) so the
//! tests can check that no CI-V command changes them.

use crate::command::{Mode, Vfo, VfoOp};
use crate::mem::MemRec;
use crate::responder::{MemRead, Radio};

/// Memory groups in the model (0..GROUPS), 100 channels each.
pub const GROUPS: usize = 2;
pub const CHANNELS: usize = 100;

/// Receive ranges of the IC-705 (0.030-199.999 MHz, 400-470 MHz).
pub fn in_rx_range(hz: u64) -> bool {
    (30_000..=199_999_999).contains(&hz) || (400_000_000..=470_000_000).contains(&hz)
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Protected {
    /// SET > Function > Transmit.
    pub tx_enabled: bool,
    /// Max transmit power, as an RF POWER level 0..=255.
    pub power_cap: u16,
    /// TX band limits (Hz).
    pub tx_bands: [(u64, u64); 4],
}

#[derive(Clone, Debug)]
pub struct RadioModel {
    /// VFO A and B.
    pub vfo: [(u64, Mode, bool, u8); 2],
    /// Index of the selected VFO (0 = A).
    pub active: usize,
    pub split: bool,
    pub transmitting: bool,
    pub rf_power: u16,
    pub s_meter: u16,
    pub protected: Protected,
    pub mem: [[Option<MemRec>; CHANNELS]; GROUPS],
}

impl Default for RadioModel {
    fn default() -> Self {
        Self::new()
    }
}

impl RadioModel {
    pub fn new() -> Self {
        RadioModel {
            vfo: [
                (14_074_000, Mode::Usb, true, 1),
                (7_074_000, Mode::Usb, false, 2),
            ],
            active: 0,
            split: false,
            transmitting: false,
            rf_power: 2,
            s_meter: 120,
            protected: Protected {
                tx_enabled: false,
                power_cap: 2, // about 1 %
                tx_bands: [
                    (28_000_000, 29_700_000),
                    (50_000_000, 54_000_000),
                    (144_000_000, 148_000_000),
                    (420_000_000, 450_000_000),
                ],
            },
            mem: [[None; CHANNELS]; GROUPS],
        }
    }

    fn slot(&self, group: u16, channel: u16) -> Option<&Option<MemRec>> {
        self.mem.get(usize::from(group))?.get(usize::from(channel))
    }

    fn slot_mut(&mut self, group: u16, channel: u16) -> Option<&mut Option<MemRec>> {
        self.mem
            .get_mut(usize::from(group))?
            .get_mut(usize::from(channel))
    }

    /// Index into `vfo` of the selected or unselected VFO.
    fn idx(&self, vfo: Vfo) -> usize {
        match vfo {
            Vfo::Selected => self.active & 1,
            Vfo::Unselected => (self.active & 1) ^ 1,
        }
    }

    fn v(&self, vfo: Vfo) -> (u64, Mode, bool, u8) {
        self.vfo.get(self.idx(vfo)).copied().unwrap_or(self.vfo[0])
    }
}

impl Radio for RadioModel {
    fn freq(&self, vfo: Vfo) -> Option<u64> {
        Some(self.v(vfo).0)
    }
    fn set_freq(&mut self, vfo: Vfo, hz: u64) -> bool {
        if !in_rx_range(hz) || self.transmitting {
            return false;
        }
        let i = self.idx(vfo);
        match self.vfo.get_mut(i) {
            Some(v) => {
                v.0 = hz;
                true
            }
            None => false,
        }
    }
    fn mode(&self, vfo: Vfo) -> Option<(Mode, bool, u8)> {
        let v = self.v(vfo);
        Some((v.1, v.2, v.3))
    }
    fn set_mode(&mut self, vfo: Vfo, mode: Mode, data: Option<bool>, filter: Option<u8>) -> bool {
        if self.transmitting {
            return false;
        }
        let i = self.idx(vfo);
        let Some(v) = self.vfo.get_mut(i) else {
            return false;
        };
        // Data mode only for SSB, AM and FM.
        let d = data.unwrap_or(v.2) && matches!(mode, Mode::Lsb | Mode::Usb | Mode::Am | Mode::Fm);
        if data == Some(true) && !d {
            return false;
        }
        v.1 = mode;
        v.2 = d;
        v.3 = filter.unwrap_or(1);
        true
    }
    fn transmitting(&self) -> Option<bool> {
        Some(self.transmitting)
    }
    fn rf_power(&self) -> Option<u16> {
        Some(self.rf_power)
    }
    fn set_rf_power(&mut self, level: u16) -> bool {
        self.rf_power = level.min(255).min(self.protected.power_cap);
        true
    }
    fn s_meter(&self) -> Option<u16> {
        Some(self.s_meter)
    }
    fn vfo_op(&mut self, op: VfoOp) -> bool {
        if self.transmitting {
            return false;
        }
        match op {
            VfoOp::A => self.active = 0,
            VfoOp::B => self.active = 1,
            VfoOp::Equalize => {
                let a = self.v(Vfo::Selected);
                let i = self.idx(Vfo::Unselected);
                if let Some(v) = self.vfo.get_mut(i) {
                    *v = a;
                }
            }
            VfoOp::Exchange => self.vfo.swap(0, 1),
        }
        true
    }
    fn split(&self) -> Option<bool> {
        Some(self.split)
    }
    fn set_split(&mut self, on: bool) -> bool {
        if self.transmitting {
            return false;
        }
        self.split = on;
        true
    }
    fn mem_read(&self, group: u16, channel: u16) -> MemRead {
        match self.slot(group, channel) {
            Some(Some(r)) => MemRead::Found(*r),
            Some(None) => MemRead::Blank,
            None => MemRead::NoSuch,
        }
    }
    fn mem_write(&mut self, rec: &MemRec) -> bool {
        if !in_rx_range(rec.freq_hz) {
            return false;
        }
        match self.slot_mut(rec.group, rec.channel) {
            Some(s) => {
                *s = Some(*rec);
                true
            }
            None => false,
        }
    }
    fn mem_clear(&mut self, group: u16, channel: u16) -> bool {
        match self.slot_mut(group, channel) {
            Some(s) => {
                *s = None;
                true
            }
            None => false,
        }
    }
}
