//! The FM modem (ported from XARA's `xara/src/station/fm.rs`, ARQ only:
//! no digipeater, no broadcast frames).
use super::scheduler::{Kind, TxFront};
use super::{Arq, Common, MIN_GAP, Modem, Options, Report};
use crate::fm;
use crate::host::HostEvent;
use crate::prelude::*;
use crate::rng::XorShift;
use crate::time::Time;
use xara_phy::dsp::quantise;
use xara_phy::fm::ctrl::{Codebook, Side, frame_pieces};
use xara_phy::fm::level::{DataLevel, FmBandwidth, Record};
use xara_phy::fm::rx::receiver::{Event, Receiver, Transmission};
use xara_phy::fm::tx::{Modulator, TxOptions};
use xara_phy::fx::F64Ext;

const SILENT_TAIL: usize = 45 * 1152;
const WAVEOUT_QUEUE: usize = 200 * 256;
/// Silence kept keyed after a data frame, as VARA FM does.
pub const DATA_OVERHANG: usize = SILENT_TAIL - WAVEOUT_QUEUE;
const SEED_MIX: u64 = 0x9E37_79B9_7F4A_7C15;

pub struct Station {
    c: Common<fm::Session>,
    rx: Receiver,
    rx_base: Time,
    modm: Modulator,
    cb: Option<Codebook>,
    rng: XorShift,
}

fn bitrate(bw: FmBandwidth, record: Record, tx: bool) -> Report {
    let shown = record.data_level().map_or(1, DataLevel::get);
    Report::Bitrate {
        level: shown,
        bps: bw.level(record).net_bps().fround_ties_even() as u32,
        tx,
    }
}

impl Station {
    pub fn new(cfg: fm::Config, opts: Options) -> Self {
        xara_phy::fm::code::warm();
        let bw = cfg.bw;
        let mut s = Self {
            rng: XorShift::new(cfg.seed.wrapping_mul(SEED_MIX)),
            c: Common::new(fm::Session::new(cfg.clone()), cfg, opts),
            rx: Receiver::new(bw, 0, &[Record::Connect], 1),
            rx_base: 0,
            modm: Modulator::new(bw),
            cb: None,
        };
        s.drain();
        s
    }

    pub fn state(&self) -> fm::State {
        self.c.session.state()
    }

    pub fn session(&self) -> &fm::Session {
        &self.c.session
    }

    pub fn bandwidth(&self) -> FmBandwidth {
        self.c.session.bandwidth()
    }

    fn on_event(&mut self, ev: Event) {
        let now = self.c.now;
        let Some(t_end) = rx_end(&ev).map(|t| self.rx_base + t) else {
            self.drain();
            return;
        };
        self.c.tx.hold(t_end + MIN_GAP);
        match ev {
            Event::Ctrl(c) => {
                let d = &c.det;
                if c.side != Side::Source {
                    return;
                }
                self.c.session.on_ctrl(
                    now,
                    fm::CtrlIn {
                        code: d.code,
                        lead_row: d.lead_row,
                        t_end,
                    },
                );
            }
            // Broadcast (unproto) frames are not handled here.
            Event::Tx(t) if t.record == Record::Broadcast => {}
            Event::Tx(t) => self.c.session.on_data(now, data_in(&t, t_end)),
            Event::Frame(_) => {}
        }
        self.drain();
    }

    fn host(&mut self, h: HostEvent) {
        let r = match h {
            HostEvent::RxFrame(r) => bitrate(self.c.session.bandwidth(), r, false),
            h => Report::Host(h),
        };
        self.c.reports.push_back(r);
    }

    /// `None` for a control frame before any codebook (cannot happen in a
    /// session: XARA asserted it).
    /// ShackBox port: the burst is made as it is sent (each sample is
    /// XARA's, then quantised as XARA did to the whole burst).
    fn render(&mut self, t: &fm::Tx) -> Option<(xara_phy::stream::Audio, usize, Vec<Report>)> {
        let d = self.c.opts.drive_db;
        let mut keyed = Vec::new();
        let (x, tail): (alloc::boxed::Box<dyn xara_phy::stream::Pieces>, usize) = match t {
            fm::Tx::Ctrl { code, lead } => {
                let cb = self.cb.as_ref()?;
                (alloc::boxed::Box::new(frame_pieces(cb, *code, *lead, d)), 0)
            }
            fm::Tx::Data {
                record,
                frames,
                lead,
            } => {
                let bw = if *record == Record::Connect {
                    self.c.cfg.bw
                } else {
                    self.c.session.bandwidth()
                };
                if self.modm.bw != bw {
                    self.modm = Modulator::new(bw);
                }
                self.c.reports.push_back(bitrate(bw, *record, true));
                keyed.extend((1..frames.len()).map(|_| bitrate(bw, *record, true)));
                let refs: Vec<&[u8]> = frames.iter().map(Vec::as_slice).collect();
                let key = self.c.session.key();
                let opt = TxOptions {
                    drive_db: d,
                    pre_signal: false,
                };
                let rng = &mut self.rng;
                let mut r = |n: u32| rng.below(n);
                (
                    alloc::boxed::Box::new(
                        self.modm
                            .transmission_pieces(*record, key, &refs, *lead, opt, &mut r),
                    ),
                    DATA_OVERHANG,
                )
            }
        };
        Some((
            xara_phy::stream::Audio::new(x, alloc::boxed::Box::new(quantise)),
            tail,
            keyed,
        ))
    }
}

impl TxFront for Station {
    fn burst_done(&mut self, kind: Kind, start: Time, end: Time) {
        let heard = end + self.c.tx.latency();
        self.rx.mute(start - self.rx_base, heard - self.rx_base);
        self.rx.mark_tx_end(heard - self.rx_base);
        let mark = self.c.reports.len();
        match kind {
            Kind::Session => {
                self.c.session.on_tx_done(heard + self.c.opts.ptt_tail);
                self.drain_at(end);
            }
        }
        self.c.tx.release(end, &mut self.c.reports, mark);
    }
}

impl Modem for Station {
    type Config = fm::Config;
    type Session = fm::Session;

    fn common(&self) -> &Common<fm::Session> {
        &self.c
    }

    fn common_mut(&mut self) -> &mut Common<fm::Session> {
        &mut self.c
    }

    fn apply(&mut self, l: fm::Listen) {
        self.rx.set_bandwidth(l.bw);
        self.rx.set_key(l.key);
        let answering = self.c.listen_on || l.linked || self.c.session.state() != fm::State::Listen;
        let records: Vec<Record> = if answering {
            l.records.clone()
        } else {
            Vec::new()
        };
        self.rx.expect(&records, Some(l.nframes));
        self.cb = l.ctrl.map(|(d, u)| Codebook::new(d, u));
        match &self.cb {
            Some(cb) if !l.codes.is_empty() => {
                self.rx.set_ctrl(Side::Source, Some(cb.clone()), &l.codes)
            }
            _ => self.rx.set_ctrl(Side::Source, None, &[]),
        }
        self.c.listen = Some(l);
    }

    fn drain_at(&mut self, now: Time) {
        if !self.c.pending.is_empty() && self.c.session.state() != fm::State::Listen {
            let d = core::mem::take(&mut self.c.pending);
            self.c.session.send(now, &d);
        }
        let mut txs = Vec::new();
        while let Some(o) = self.c.session.pop() {
            match o {
                fm::Output::Tx(t) => txs.push(t),
                fm::Output::Listen(l) => self.apply(l),
                fm::Output::Host(h) => self.host(h),
            }
        }
        for t in txs {
            let earliest = self.c.tx.next_start(now);
            if let Some((samples, tail, keyed)) = self.render(&t) {
                self.c
                    .tx
                    .push(samples, tail, earliest, keyed, Kind::Session);
            }
        }
    }

    fn idle(&self) -> bool {
        self.c.session.state() == fm::State::Listen && self.c.tx.is_empty()
    }

    fn process(&mut self, input: &[f64], output: &mut [f64]) {
        let (t0, n) = (self.c.now, input.len());
        let fed = self.key_block(t0, input, output);
        self.c.now = t0 + n as Time;
        for ev in self.rx.feed(&fed) {
            self.on_event(ev);
        }
        if self
            .c
            .session
            .next_deadline()
            .is_some_and(|d| d <= self.c.now)
        {
            self.c.session.poll(self.c.now);
        }
        self.drain();
    }

    fn connect(&mut self, mycall: &str, remote: &str) -> bool {
        let linked = self.c.listen.as_ref().is_some_and(|l| l.linked);
        if self.c.session.state() == fm::State::AwaitGo
            && !self.c.tx.ptt()
            && self.c.tx.is_empty()
            && !linked
        {
            self.c.session = fm::Session::new(self.c.cfg.clone());
        }
        if self.c.session.state() != fm::State::Listen {
            return false;
        }
        let ok = self
            .c
            .session
            .connect(self.c.now, Some(mycall), remote, &[]);
        self.drain();
        ok
    }
}

impl Arq for fm::Session {
    type Config = fm::Config;
    type Listen = fm::Listen;

    fn listening(&self) -> bool {
        self.state() == fm::State::Listen
    }

    fn buffered(&self) -> usize {
        fm::Session::buffered(self)
    }

    fn send(&mut self, now: Time, data: &[u8]) {
        fm::Session::send(self, now, data)
    }

    fn disconnect(&mut self, now: Time) {
        fm::Session::disconnect(self, now)
    }

    fn abort(&mut self, now: Time) {
        fm::Session::abort(self, now)
    }
}

fn rx_end(ev: &Event) -> Option<Time> {
    match ev {
        Event::Ctrl(c) => Some(c.t_end48()),
        Event::Tx(t) => Some(t.t_end48()),
        Event::Frame(_) => None,
    }
}

fn data_in(t: &Transmission, t_end: Time) -> fm::DataIn {
    let frames = t
        .frames
        .iter()
        .map(|f| fm::FrameIn {
            ok: f.ok && !f.missing,
            bytes: if f.ok { f.bytes.clone() } else { Vec::new() },
            snr_db: f.snr_db,
        })
        .collect();
    fm::DataIn {
        record: t.record,
        frames,
        t_end,
    }
}
