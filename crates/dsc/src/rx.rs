//! The whole DSC receiver: audio in, decoded calls out. Receive only.

use crate::demod::{Channel, Demod};
use crate::frame::Framer;
use crate::message::Call;

pub struct Receiver {
    demod: Demod,
    framer: Framer,
    was_phased: bool,
}

impl Receiver {
    /// `ch` the channel (MF/HF or VHF), `rate` 8000/12000/16000 Hz,
    /// `center_hz` the audio frequency half-way between the tones (1700 for
    /// a standard DSC sub-carrier). `None` for values the demodulator
    /// refuses (see [`Demod::new`]).
    pub fn new(ch: Channel, rate: u32, center_hz: u32) -> Option<Receiver> {
        Some(Receiver {
            demod: Demod::new(ch, rate, center_hz)?,
            framer: Framer::new(),
            was_phased: false,
        })
    }

    pub fn phased(&self) -> bool {
        self.framer.phased()
    }

    pub fn syncs(&self) -> u32 {
        self.framer.syncs()
    }

    pub fn calls(&self) -> u32 {
        self.framer.calls()
    }

    pub fn afc_hz(&self) -> f32 {
        self.demod.afc_hz()
    }

    pub fn level(&self) -> f32 {
        self.demod.level()
    }

    /// Audio in; `out` is called once per decoded call (error check passed).
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(Call)) {
        for &v in x {
            let Some(elem) = self.demod.sample(v) else {
                continue;
            };
            if let Some(call) = self.framer.bit(elem.bit()) {
                out(call);
            }
            let phased = self.framer.phased();
            if phased != self.was_phased {
                self.demod.set_locked(phased);
                self.was_phased = phased;
            }
        }
    }

    /// Forget the current partial call (e.g. the signal is gone); the sync
    /// and call counts are kept.
    pub fn flush(&mut self) {
        self.framer.reset();
        self.demod.set_locked(false);
        self.was_phased = false;
    }
}
