//! The HF modem (ported from XARA's `xara/src/station/hf.rs`, ARQ only).
use super::scheduler::{Kind, TxFront};
use super::{Arq, Common, MIN_GAP, Modem, Options, Report};
use crate::hf::session::{
    Config, CtrlIn, DataIn, FrameIn, Keys, Listen, Output, Session, State, Tx,
};
use crate::prelude::*;
use crate::time::Time;
use alloc::boxed::Box;
use xara_phy::cwid;
use xara_phy::dsp::quantise;
use xara_phy::fx::F64Ext;
use xara_phy::hf::ctrl::code::BREAK;
use xara_phy::hf::ctrl::{self, Codebook, Symbol, frame_pieces, leadin_grids};
use xara_phy::hf::level::{Bandwidth, Record};
use xara_phy::hf::rx::ctrl::{CtrlEntry, rx_entries};
use xara_phy::hf::rx::receiver::{Event, Receiver, Transmission};
use xara_phy::hf::tx::{CWID_BACKOFF_DB, Modulator};
use xara_phy::rnd::VbRnd;
use xara_phy::stream::{Audio, Chain, Pieces, Whole};

pub struct Station {
    c: Common<Session>,
    rx: Receiver,
    rx_base: Time,
    modm: Modulator,
    grids: [Vec<Symbol>; 3],
    keys: Option<Keys>,
    entries: Vec<CtrlEntry>,
    cb: Option<Codebook>,
    tx_rnd: VbRnd,
}

impl Station {
    pub fn new(cfg: Config, opts: Options) -> Self {
        xara_phy::hf::warm(cfg.bw);
        let bw = cfg.bw;
        let mut s = Self {
            c: Common::new(Session::new(cfg.clone()), cfg, opts),
            rx: Receiver::idle(bw),
            rx_base: 0,
            modm: Modulator::new(bw),
            grids: leadin_grids(),
            keys: None,
            entries: Vec::new(),
            cb: None,
            tx_rnd: VbRnd::new(),
        };
        s.drain();
        s
    }

    pub fn state(&self) -> State {
        self.c.session.state()
    }

    pub fn session(&self) -> &Session {
        &self.c.session
    }

    pub fn bandwidth(&self) -> Bandwidth {
        self.rx.bw
    }

    /// The receiver's frequency correction, Hz.
    pub fn afc_hz(&self) -> f64 {
        self.rx.afc_hz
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
                let d = c.det;
                self.c.session.on_ctrl(
                    now,
                    CtrlIn {
                        code: d.code,
                        fmt: d.fmt,
                        hits: d.hits,
                        snr_norm: d.snr_norm,
                        t_end,
                    },
                );
            }
            Event::Tx(t) => {
                let was = self.c.session.state();
                let decoded = t.ok();
                if was == State::Receiving && decoded.len() == 2 && decoded[0] {
                    self.report_bitrate(t.record, false);
                }
                self.c.session.on_data(now, data_in(&t, t_end));
                self.drain();
                if was == State::Receiving
                    && decoded.last() == Some(&true)
                    && self.c.session.state() != State::Qrt
                {
                    self.report_bitrate(t.record, false);
                }
            }
            Event::Frame(_) => {}
        }
        self.drain();
    }

    /// The audio of one thing to send, and the reports due when it keys.
    /// `None` for a control frame before any codebook (cannot happen in a
    /// session: XARA asserted it).
    /// ShackBox port: the burst is made as it is sent (each sample is
    /// XARA's, then `quantise(v * g)` as XARA did to the whole burst).
    fn render(&mut self, t: &Tx) -> Option<(Audio, Vec<Report>)> {
        let d = self.c.opts.drive_db;
        let mut keyed = Vec::new();
        let (x, g): (Box<dyn Pieces>, f64) = match t {
            Tx::Ctrl { code, fmt, extra } => {
                if *code == BREAK {
                    let r = self.tx_rnd.rand_int(2);
                    self.c.session.set_break_draw(r);
                }
                let cb = self.cb.as_ref()?;
                (
                    Box::new(frame_pieces(&self.grids, cb, *fmt, *code, *extra)),
                    ctrl::gain(*fmt, d),
                )
            }
            Tx::Data { level, frames } => {
                self.report_bitrate(*level, true);
                keyed.extend((1..frames.len()).map(|_| self.bitrate(*level, true)));
                let refs: Vec<&[u8]> = frames.iter().map(Vec::as_slice).collect();
                let rnd = &mut self.tx_rnd;
                (
                    Box::new(
                        self.modm
                            .transmission_pieces(*level, &refs, &mut |m| rnd.draw(m)),
                    ),
                    self.modm.gain(*level, d),
                )
            }
            Tx::CwId { call, blanks } => {
                let gap: Box<dyn Pieces> = Box::new(Whole::new(if *blanks == 0 {
                    vec![0.0; cwid::UNIT]
                } else {
                    Vec::new()
                }));
                (
                    Box::new(Chain::new(vec![
                        gap,
                        Box::new(cwid::pieces(call, *blanks, false)),
                    ])),
                    10f64.fpowf((d - CWID_BACKOFF_DB) / 20.0),
                )
            }
        };
        Some((Audio::new(x, Box::new(move |v| quantise(v * g))), keyed))
    }

    fn bitrate(&self, level: Record, tx: bool) -> Report {
        let bps = self.c.session.bandwidth().level(level).net_bps().fround() as u32;
        Report::Bitrate {
            level: level.get(),
            bps,
            tx,
        }
    }

    fn report_bitrate(&mut self, level: Record, tx: bool) {
        let r = self.bitrate(level, tx);
        self.c.reports.push_back(r);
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
    type Config = Config;
    type Session = Session;

    fn common(&self) -> &Common<Session> {
        &self.c
    }

    fn common_mut(&mut self) -> &mut Common<Session> {
        &mut self.c
    }

    fn apply(&mut self, l: Listen) {
        if self.keys.as_ref() != Some(&l.keys) {
            let k = &l.keys;
            let mut cb = Codebook::new(k.seed, k.mycalls, k.role, l.bw);
            if let Some((h, r)) = k.connect {
                self.tx_rnd = cb.set_connect_codes_tx_rnd(h, r);
            }
            self.entries = rx_entries(&cb, 0);
            self.cb = Some(cb);
            self.keys = Some(l.keys.clone());
        }
        let answering = self.c.listen_on || self.c.session.state() != State::Listen;
        let entries: Vec<CtrlEntry> = self
            .entries
            .iter()
            .filter(|e| answering && l.codes.contains(&e.code))
            .cloned()
            .collect();
        self.rx
            .set_ctrl_entries((!entries.is_empty()).then_some(&entries[..]));
        self.rx.expect(&l.levels, Some(l.nframes));
        self.rx.linked = l.linked;
        self.c.listen = Some(l);
    }

    fn drain_at(&mut self, now: Time) {
        if !self.c.pending.is_empty() && self.c.session.state() != State::Listen {
            let d = core::mem::take(&mut self.c.pending);
            self.c.session.send(now, &d);
        }
        let mut txs = Vec::new();
        while let Some(o) = self.c.session.pop() {
            match o {
                Output::Tx(t) => txs.push(t),
                Output::Listen(l) => self.apply(l),
                Output::Host(h) => self.c.reports.push_back(Report::Host(h)),
            }
        }
        for t in txs {
            let earliest = if matches!(t, Tx::CwId { .. }) {
                now
            } else {
                self.c.tx.next_start(now)
            };
            if let Some((samples, keyed)) = self.render(&t) {
                self.c.tx.push(samples, 0, earliest, keyed, Kind::Session);
            }
        }
    }

    fn idle(&self) -> bool {
        self.c.session.state() == State::Listen && self.c.tx.is_empty()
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
        if self.c.session.state() == State::Answering && !self.c.tx.ptt() && self.c.tx.is_empty() {
            self.c.session = Session::new(self.c.cfg.clone());
            self.keys = None;
            self.drain();
        }
        if self.c.session.state() != State::Listen {
            return false;
        }
        self.c.session.connect(self.c.now, Some(mycall), remote);
        self.drain();
        true
    }
}

impl Arq for Session {
    type Config = Config;
    type Listen = Listen;

    fn listening(&self) -> bool {
        self.state() == State::Listen
    }

    fn buffered(&self) -> usize {
        Session::buffered(self)
    }

    fn send(&mut self, now: Time, data: &[u8]) {
        Session::send(self, now, data)
    }

    fn disconnect(&mut self, now: Time) {
        Session::disconnect(self, now)
    }

    fn abort(&mut self, now: Time) {
        Session::abort(self, now)
    }
}

fn rx_end(ev: &Event) -> Option<Time> {
    match ev {
        Event::Ctrl(c) => Some(c.t_end48()),
        Event::Tx(t) => Some(t.t_end48()),
        Event::Frame(_) => None,
    }
}

fn data_in(t: &Transmission, t_end: Time) -> DataIn {
    let frames = t
        .frames
        .iter()
        .map(|f| FrameIn {
            ok: f.frame.ok && !f.missing,
            bytes: if f.frame.ok {
                f.frame.bytes.clone()
            } else {
                Vec::new()
            },
            snr_db: f.frame.snr_avg_db.unwrap_or(f.frame.snr_db),
        })
        .collect();
    DataIn {
        level: t.record,
        frames,
        t_end,
    }
}
