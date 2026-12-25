//! The rules for a radio with one receiver or two, as a small model.
//!
//! CLAUDE.md (Bruce, 2026-12-24): every app kit call that tunes, reads the
//! S-meter or takes audio names a receiver, 0 is the main one; the kit says
//! how many there are; transmit stays one path through tx_guard, and which
//! receiver transmits is the base radio's choice. This crate is those rules
//! as code that runs on a PC, so the kit can be checked against them. It is
//! a model: no firmware build uses it, and it drives no radio.
//!
//! The IC-7110's own limits (which bands its two receivers can hear at
//! once, one digital-voice decoder, transmit on Main only) are from Icom's
//! manuals; see docs/ports/IC7110.md section 4 and docs/PROVENANCE.md.
#![no_std]
#![forbid(unsafe_code)]

pub mod audio;
pub mod tune;

pub use audio::Router;
pub use tune::TuneRec;

/// Most receivers any radio we plan for has.
pub const MAX_RX: usize = 2;

/// Which receiver a call means.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct RxId(pub u8);

/// The main receiver: what an app gets when it does not care.
pub const RX_MAIN: RxId = RxId(0);
/// The second one, on a radio that has it.
pub const RX_SUB: RxId = RxId(1);

/// A part of the spectrum a receiver can be tuned in, both edges inside.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Span {
    pub lo: u32,
    pub hi: u32,
}

/// The two receive paths of a radio whose receivers cannot share one.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Side {
    Low,
    High,
}

/// What the kit knows about the radio it runs on.
#[derive(Clone, Copy, Debug)]
pub struct Desc {
    pub name: &'static str,
    /// 1..=[`MAX_RX`]; anything else counts as the nearest of those.
    pub receivers: u8,
    pub spans: &'static [Span],
    /// Two receivers hear at once only on different sides of this frequency
    /// (Hz, the first one of the high side). `None`: no such limit.
    pub split_at: Option<u32>,
    /// One digital-voice decoder for all receivers.
    pub one_dv: bool,
    /// Only the main receiver's frequency can be transmitted on.
    pub tx_main_only: bool,
    /// The other receivers are known to keep hearing while one transmits.
    /// `false` when it is not known.
    pub hears_in_tx: bool,
}

/// The IC-705: one receiver.
pub const IC705: Desc = Desc {
    name: "IC-705",
    receivers: 1,
    spans: &[
        Span {
            lo: 30_000,
            hi: 199_999_999,
        },
        Span {
            lo: 400_000_000,
            hi: 470_000_000,
        },
    ],
    split_at: None,
    one_dv: true,
    tx_main_only: true,
    hears_in_tx: false,
};

/// The IC-7110: Main and Sub. Icom allows one of HF/50/70 MHz with one of
/// 144/430 MHz. Where 74.8-144 MHz counts is not stated; it is put with the
/// high side here because it shares that side's mixer, to be checked on a
/// radio.
pub const IC7110: Desc = Desc {
    name: "IC-7110",
    receivers: 2,
    spans: &[
        Span {
            lo: 30_000,
            hi: 199_999_999,
        },
        Span {
            lo: 400_000_000,
            hi: 470_000_000,
        },
    ],
    split_at: Some(74_800_000),
    one_dv: true,
    tx_main_only: true,
    hears_in_tx: false,
};

impl Desc {
    pub fn count(&self) -> usize {
        usize::from(self.receivers).clamp(1, MAX_RX)
    }

    pub fn can_tune(&self, hz: u32) -> bool {
        self.spans.iter().any(|s| (s.lo..=s.hi).contains(&hz))
    }

    fn side(&self, hz: u32) -> Option<Side> {
        self.split_at
            .map(|at| if hz < at { Side::Low } else { Side::High })
    }
}

/// Why a call was refused. Nothing has changed when one of these comes back.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Refused {
    /// The radio has no such receiver. Never answered by using another one.
    NoSuchReceiver,
    /// Neither of the radio's receive ranges holds this frequency.
    OutOfRange,
    /// The transmitting receiver cannot be moved while it transmits.
    Transmitting,
    /// This receiver's frequency is not the one that would go on the air.
    NotTheTransmitter,
    /// The guard (tx_guard) said no; its own reason number.
    Guard(u32),
}

/// What a receiver is set to.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Tuning {
    pub hz: u32,
    /// The firmware's own mode, filter and data-mode numbers, carried as is.
    pub mode: u8,
    pub filter: u8,
    pub data: u8,
    /// A digital-voice mode: it needs the radio's decoder.
    pub dv: bool,
}

/// Why a receiver is silent.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Silent {
    /// Main is on the same side of the radio.
    SameSide,
    /// Main has the digital-voice decoder.
    DvBusy,
    /// The radio is transmitting.
    Transmitting,
}

#[derive(Clone, Copy, Debug)]
struct Rx {
    t: Tuning,
    s: Option<u16>,
}

/// The radio as the app kit shows it.
#[derive(Clone, Debug)]
pub struct Receivers {
    desc: Desc,
    rx: [Rx; MAX_RX],
    tx_rx: RxId,
    split_hz: Option<u32>,
    transmitting: bool,
}

impl Receivers {
    /// Every receiver starts on `start`.
    pub fn new(desc: Desc, start: Tuning) -> Result<Self, Refused> {
        if !desc.can_tune(start.hz) {
            return Err(Refused::OutOfRange);
        }
        Ok(Receivers {
            desc,
            rx: [Rx { t: start, s: None }; MAX_RX],
            tx_rx: RX_MAIN,
            split_hz: None,
            transmitting: false,
        })
    }

    pub fn desc(&self) -> &Desc {
        &self.desc
    }

    /// How many receivers the kit reports.
    pub fn count(&self) -> usize {
        self.desc.count()
    }

    fn get(&self, id: RxId) -> Result<&Rx, Refused> {
        let i = usize::from(id.0);
        if i >= self.count() {
            return Err(Refused::NoSuchReceiver);
        }
        self.rx.get(i).ok_or(Refused::NoSuchReceiver)
    }

    fn get_mut(&mut self, id: RxId) -> Result<&mut Rx, Refused> {
        let i = usize::from(id.0);
        if i >= self.count() {
            return Err(Refused::NoSuchReceiver);
        }
        self.rx.get_mut(i).ok_or(Refused::NoSuchReceiver)
    }

    pub fn tuning(&self, id: RxId) -> Result<Tuning, Refused> {
        self.get(id).map(|r| r.t)
    }

    /// Tune one receiver; the other keeps its place. The old S-meter reading
    /// is dropped: it belonged to another frequency.
    pub fn tune(&mut self, id: RxId, t: Tuning) -> Result<(), Refused> {
        self.get(id)?;
        if !self.desc.can_tune(t.hz) {
            return Err(Refused::OutOfRange);
        }
        if self.transmitting && id == self.tx_rx {
            return Err(Refused::Transmitting);
        }
        *self.get_mut(id)? = Rx { t, s: None };
        Ok(())
    }

    /// Exchange Main and Sub. Which receiver transmits does not move with
    /// them, so what goes on the air does: refused while transmitting.
    pub fn swap(&mut self) -> Result<(), Refused> {
        if self.count() < 2 {
            return Err(Refused::NoSuchReceiver);
        }
        if self.transmitting {
            return Err(Refused::Transmitting);
        }
        self.rx.swap(0, 1);
        Ok(())
    }

    /// Why this receiver is silent now; `Ok(None)` when it is heard. Main
    /// always wins: being on Main's side is not an error, Sub waits.
    pub fn silent(&self, id: RxId) -> Result<Option<Silent>, Refused> {
        let me = self.get(id)?;
        if self.transmitting && (id == self.tx_rx || !self.desc.hears_in_tx) {
            return Ok(Some(Silent::Transmitting));
        }
        if id == RX_MAIN {
            return Ok(None);
        }
        let main = self.get(RX_MAIN)?;
        let side = self.desc.side(me.t.hz);
        if side.is_some() && side == self.desc.side(main.t.hz) {
            return Ok(Some(Silent::SameSide));
        }
        if self.desc.one_dv && me.t.dv && main.t.dv {
            return Ok(Some(Silent::DvBusy));
        }
        Ok(None)
    }

    /// The base radio's S-meter reading for one receiver. A silent one's
    /// reading is not kept.
    pub fn put_s_meter(&mut self, id: RxId, level: u16) -> Result<(), Refused> {
        let silent = self.silent(id)?.is_some();
        self.get_mut(id)?.s = (!silent).then_some(level);
        Ok(())
    }

    /// The S-meter; `Ok(None)` when there is no reading that is true now. An
    /// app shows a dash, never the other receiver's number.
    pub fn s_meter(&self, id: RxId) -> Result<Option<u16>, Refused> {
        if self.silent(id)?.is_some() {
            return Ok(None);
        }
        Ok(self.get(id)?.s)
    }

    // -- transmit: one path

    /// The receiver whose frequency goes on the air.
    pub fn tx_receiver(&self) -> RxId {
        self.tx_rx
    }

    /// The base radio's own choice; the kit has no call for it.
    pub fn set_tx_receiver(&mut self, id: RxId) -> Result<(), Refused> {
        self.get(id)?;
        if self.transmitting {
            return Err(Refused::Transmitting);
        }
        if self.desc.tx_main_only && id != RX_MAIN {
            return Err(Refused::NotTheTransmitter);
        }
        self.tx_rx = id;
        Ok(())
    }

    /// Split: transmit here instead of where the transmitting receiver
    /// listens. `None` ends it. The guard judges the frequency at key-up.
    pub fn set_split(&mut self, hz: Option<u32>) -> Result<(), Refused> {
        if self.transmitting {
            return Err(Refused::Transmitting);
        }
        self.split_hz = hz;
        Ok(())
    }

    /// Where a key-up would go.
    pub fn tx_hz(&self) -> Result<u32, Refused> {
        match self.split_hz {
            Some(hz) => Ok(hz),
            None => Ok(self.get(self.tx_rx)?.t.hz),
        }
    }

    pub fn transmitting(&self) -> bool {
        self.transmitting
    }

    /// An app asks to transmit, naming the receiver it works on. If that is
    /// not the one that transmits the answer is no: a program decoding on
    /// Sub must never key the radio on Main's frequency. `guard` stands for
    /// tx_guard. It is always asked, about the transmit frequency.
    pub fn ask_tx<G>(&mut self, id: RxId, guard: G) -> Result<u32, Refused>
    where
        G: FnOnce(u32) -> Result<(), u32>,
    {
        self.get(id)?;
        if self.transmitting {
            return Err(Refused::Transmitting);
        }
        if id != self.tx_rx {
            return Err(Refused::NotTheTransmitter);
        }
        let hz = self.tx_hz()?;
        guard(hz).map_err(Refused::Guard)?;
        self.transmitting = true;
        for r in &mut self.rx {
            r.s = None;
        }
        Ok(hz)
    }

    /// End of transmission. Always works, whoever asks.
    pub fn end_tx(&mut self) {
        self.transmitting = false;
    }
}
