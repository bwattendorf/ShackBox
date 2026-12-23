//! A whole modem: receiver, ARQ session and transmit queue on one sample
//! clock, so a caller feeds receive audio in and takes transmit audio and
//! the PTT state out (ShackBox port).
//!
//! Ported from XARA's `xara/src/station/{mod,scheduler,hf,fm}.rs` (the
//! `xara` program crate, same repository, commit and licence as the rest:
//! MIT, "Copyright (c) 2026 x0rro"), cut down to the ARQ session: XARA's
//! broadcast (KISS/unproto) frames, CQ frames, the FM digipeater, the tune
//! tone, the busy-channel reports, trace lines and the host's
//! bandwidth commands are not here. Nothing here keys a radio: the caller
//! reads [`Report::Ptt`] (or [`Modem::ptt`]) and decides.
//!
//! Audio is 48 kHz floating point, as in XARA; time is counted in samples
//! ([`crate::time::SECOND`] a second).

pub mod fm;
pub mod hf;
pub mod scheduler;

use crate::host::{HostEvent, HostSettings};
use crate::prelude::*;
use crate::time::Time;
use alloc::collections::VecDeque;
use scheduler::TxScheduler;

/// XARA's default drive: transmit audio peaks this many dB below full scale.
pub const DEFAULT_DRIVE_DB: f64 = -5.0;
/// Most bytes queued to send.
pub const TX_RING_BYTES: usize = 600_000;
pub(crate) const MIN_GAP: Time = 4000;

#[derive(Clone, Debug)]
pub struct Options {
    pub drive_db: f64,
    /// Samples between handing a sample out and it reaching the air.
    pub tx_latency: Time,
    /// Samples between the air and a received sample reaching us.
    pub rx_lag: Time,
    /// PTT tail after the last sample, in samples.
    pub ptt_tail: Time,
}

impl Default for Options {
    fn default() -> Self {
        Self {
            drive_db: DEFAULT_DRIVE_DB,
            tx_latency: 0,
            rx_lag: 0,
            ptt_tail: 0,
        }
    }
}

#[derive(Clone, Debug, PartialEq)]
pub enum Report {
    Host(HostEvent),
    Ptt(bool),
    Bitrate { level: usize, bps: u32, tx: bool },
}

pub trait HostConfig: Clone {
    fn host(&self) -> &HostSettings;
}

impl HostConfig for crate::hf::Config {
    fn host(&self) -> &HostSettings {
        &self.host
    }
}

impl HostConfig for crate::fm::Config {
    fn host(&self) -> &HostSettings {
        &self.host
    }
}

pub trait Arq {
    type Config: HostConfig;
    type Listen: Clone;

    fn listening(&self) -> bool;
    fn buffered(&self) -> usize;
    fn send(&mut self, now: Time, data: &[u8]);
    fn disconnect(&mut self, now: Time);
    fn abort(&mut self, now: Time);
}

pub struct Common<S: Arq> {
    pub(crate) session: S,
    pub(crate) cfg: S::Config,
    pub(crate) opts: Options,
    pub(crate) listen_on: bool,
    pub(crate) listen: Option<S::Listen>,
    pub(crate) now: Time,
    pub(crate) tx: TxScheduler,
    pub(crate) reports: VecDeque<Report>,
    pub(crate) pending: Vec<u8>,
}

impl<S: Arq> Common<S> {
    pub(crate) fn new(session: S, cfg: S::Config, opts: Options) -> Self {
        Self {
            session,
            cfg,
            tx: TxScheduler::new(opts.tx_latency, opts.rx_lag),
            opts,
            listen_on: true,
            listen: None,
            now: 0,
            reports: VecDeque::new(),
            pending: Vec::new(),
        }
    }
}

pub trait Modem {
    type Config: HostConfig;
    type Session: Arq<Config = Self::Config>;

    fn common(&self) -> &Common<Self::Session>;
    fn common_mut(&mut self) -> &mut Common<Self::Session>;
    fn apply(&mut self, l: <Self::Session as Arq>::Listen);
    fn drain_at(&mut self, now: Time);

    /// Nothing going on: listening and nothing queued to send.
    fn idle(&self) -> bool;
    /// One block: `input` is what the receiver heard, `output` is filled
    /// with what to transmit (zero when not keyed). Same length.
    fn process(&mut self, input: &[f64], output: &mut [f64]);
    /// Calls `remote`. False when busy.
    fn connect(&mut self, mycall: &str, remote: &str) -> bool;

    fn drain(&mut self) {
        let now = self.now();
        self.drain_at(now);
    }

    fn now(&self) -> Time {
        self.common().now
    }

    fn ptt(&self) -> bool {
        self.common().tx.ptt()
    }

    fn buffered(&self) -> usize {
        let c = self.common();
        c.pending.len() + c.session.buffered()
    }

    fn config(&self) -> &Self::Config {
        &self.common().cfg
    }

    fn pop(&mut self) -> Option<Report> {
        let c = self.common_mut();
        c.tx.pop(&mut c.reports)
    }

    /// Queues data to send; returns how many bytes were taken (the rest
    /// would pass [`TX_RING_BYTES`]).
    fn send(&mut self, data: &[u8]) -> usize {
        let room = TX_RING_BYTES.saturating_sub(self.buffered());
        let take = data.len().min(room);
        if self.common().session.listening() {
            self.common_mut().pending.extend_from_slice(&data[..take]);
            return take;
        }
        let c = self.common_mut();
        c.session.send(c.now, &data[..take]);
        self.drain();
        take
    }

    fn disconnect(&mut self) {
        let c = self.common_mut();
        c.session.disconnect(c.now);
        self.drain();
    }

    fn abort(&mut self) {
        let c = self.common_mut();
        c.session.abort(c.now);
        self.drain();
    }

    /// Answer calls (on by default).
    fn set_listen(&mut self, on: bool) {
        let c = self.common_mut();
        c.listen_on = on;
        if let Some(l) = c.listen.clone() {
            self.apply(l);
        }
    }
}
