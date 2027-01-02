//! The ARQ session: connect, data with ACK/NAK, IDLE, BREAK, disconnect.
//!
//! Follows ardopcf's `ARQ.c` (MIT) for what goes on the air: the ConReq /
//! ConAck / ConAck / DataACK handshake with the session ID and leader
//! timing, even/odd data frames that the receiving station (IRS) ACKs or
//! NAKs with a quality figure, IDLE from a sending station (ISS) with
//! nothing to send, BREAK from the IRS to take over sending, DISC answered
//! by END, the 2 s repeat intervals and the `Gearshift_9` rules for
//! choosing the data mode.
//!
//! Half duplex and driven from outside: feed decoded frames to
//! [`Arq::on_frame`], call [`Arq::poll`] for a frame to send, and
//! [`Arq::sent`] when its audio has gone out. Times are milliseconds from
//! any fixed start. Nothing here keys a transmitter.
//!
//! Differences from ardopcf, none of them visible on the air: a NAKed
//! frame is sent again at once rather than at the next repeat time; data
//! not yet acknowledged when the other station BREAKs stays queued instead
//! of being handed back to the host; a data frame that does not fit in the
//! receive queue is not answered (the ISS repeats it); no ConRejBusy is
//! sent (a ConReq while connected is ignored); the ten-minute ID frame is
//! not sent (the station's own ID duty stays with the operator).

use crate::encode::Encoded;
use crate::frames::{self, Bandwidth, BandwidthSetting};
use crate::rx::RxFrame;
use crate::station::StationId;

/// Bytes queued each way.
pub const QUEUE: usize = 4096;

/// Where the session stands (ardopcf's protocol state and ARQ substate).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum State {
    /// Not connected.
    Disc,
    /// Calling: sending ConReq.
    ConReq,
    /// Caller, ConAck received, sending ours until the DataACK.
    IssConAck,
    /// Called, our ConAck sent, waiting for the caller's.
    IrsConAck,
    /// Connected, sending data.
    Iss,
    /// Connected, sending station with nothing to send (repeats IDLE).
    Idle,
    /// Connected, receiving.
    Irs,
    /// Receiving station asking to send (repeats BREAK).
    IrsToIss,
    /// DISC sent, waiting for END.
    Disconnecting,
}

impl State {
    pub fn connected(self) -> bool {
        matches!(
            self,
            State::Iss | State::Idle | State::Irs | State::IrsToIss
        )
    }
}

/// Things the host should hear about.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    Connected {
        remote: StationId,
        bandwidth: Bandwidth,
    },
    /// No answer to the ConReqs or the handshake did not finish.
    ConnectFailed,
    /// The called station refused (ConRejBW or ConRejBusy frame type).
    Rejected(u8),
    /// Session over (END received or sent, or DISC repeats used up).
    Disconnected,
    /// Nothing heard from the other station for the ARQ timeout.
    TimedOut,
    /// Now the sending station.
    NowIss,
    /// Now the receiving station.
    NowIrs,
}

#[derive(Clone, Copy, Debug)]
pub struct Config {
    pub mycall: StationId,
    pub bandwidth: BandwidthSetting,
    /// Answer connect requests and pings to `mycall`.
    pub listen: bool,
    /// ConReq transmissions before giving up (ardopcf: 5).
    pub conreq_repeats: u8,
    /// Disconnect after this long without a frame from the other station
    /// (ardopcf: 120 s).
    pub timeout_ms: u32,
    /// With data to send, answer the ISS's IDLE with BREAK to take the link
    /// (ardopcf's AUTOBREAK, on by default).
    pub auto_break: bool,
}

impl Config {
    pub fn new(mycall: StationId, bandwidth: BandwidthSetting) -> Config {
        Config {
            mycall,
            bandwidth,
            listen: true,
            conreq_repeats: 5,
            timeout_ms: 120_000,
            auto_break: true,
        }
    }
}

/// Counters.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ArqStats {
    pub frames_sent: u32,
    pub repeats: u32,
    pub data_sent: u32,
    pub acks: u32,
    pub naks: u32,
    pub shifts_up: u32,
    pub shifts_down: u32,
    pub turnovers: u32,
    pub bytes_sent: u32,
    pub bytes_received: u32,
}

/// Fixed-size byte FIFO.
struct Queue {
    buf: [u8; QUEUE],
    head: usize,
    len: usize,
}

impl Queue {
    const fn new() -> Queue {
        Queue {
            buf: [0; QUEUE],
            head: 0,
            len: 0,
        }
    }
    fn free(&self) -> usize {
        QUEUE - self.len
    }
    fn push(&mut self, data: &[u8]) -> usize {
        let n = data.len().min(self.free());
        for (i, &b) in data[..n].iter().enumerate() {
            self.buf[(self.head + self.len + i) % QUEUE] = b;
        }
        self.len += n;
        n
    }
    fn peek(&self, out: &mut [u8]) -> usize {
        let n = out.len().min(self.len);
        for (i, o) in out[..n].iter_mut().enumerate() {
            *o = self.buf[(self.head + i) % QUEUE];
        }
        n
    }
    fn drop_front(&mut self, n: usize) {
        let n = n.min(self.len);
        self.head = (self.head + n) % QUEUE;
        self.len -= n;
    }
    fn pop(&mut self, out: &mut [u8]) -> usize {
        let n = self.peek(out);
        self.drop_front(n);
        n
    }
}

const EVENTS: usize = 8;
/// IRS waiting for the caller's ConAck, ms.
const CONACK_WAIT_MS: u64 = 15_000;
const IDLE_REPEAT_MS: u32 = 2000;
const CONTROL_REPEATS: u8 = 5;

/// One ARQ station. About 10 kB, no heap.
pub struct Arq {
    cfg: Config,
    state: State,
    remote: Option<StationId>,
    session: u8,
    last_session: u8,
    bw: Bandwidth,
    txq: Queue,
    rxq: Queue,
    // the frame to send and its repeats
    tx: Encoded,
    tx_ready: bool,
    repeat_ms: u32,
    repeats_left: u8,
    repeat_at: Option<u64>,
    activity: u64,
    remote_leader_ms: u32,
    // ISS
    modes: &'static [u8],
    thresholds: &'static [u8],
    ptr: usize,
    odd: bool,
    in_flight: usize,
    last_sent_data: bool,
    ack_ctr: u32,
    nak_ctr: u32,
    avg_quality: u32,
    worked: [u16; 8],
    tried: [bool; 8],
    // IRS
    last_to_host: Option<u8>,
    last_acked: Option<u8>,
    break_cmd: bool,
    break_count: u32,
    events: [Option<Event>; EVENTS],
    ev_head: usize,
    ev_len: usize,
    stats: ArqStats,
}

impl Arq {
    pub const fn new(cfg: Config) -> Arq {
        Arq {
            cfg,
            state: State::Disc,
            remote: None,
            session: 0xFF,
            last_session: 0xFF,
            bw: Bandwidth::B500,
            txq: Queue::new(),
            rxq: Queue::new(),
            tx: Encoded::new(),
            tx_ready: false,
            repeat_ms: 0,
            repeats_left: 0,
            repeat_at: None,
            activity: 0,
            remote_leader_ms: 0,
            modes: &[],
            thresholds: &[],
            ptr: 0,
            odd: false,
            in_flight: 0,
            last_sent_data: false,
            ack_ctr: 0,
            nak_ctr: 0,
            avg_quality: 0,
            worked: [0; 8],
            tried: [false; 8],
            last_to_host: None,
            last_acked: None,
            break_cmd: false,
            break_count: 0,
            events: [None; EVENTS],
            ev_head: 0,
            ev_len: 0,
            stats: ArqStats {
                frames_sent: 0,
                repeats: 0,
                data_sent: 0,
                acks: 0,
                naks: 0,
                shifts_up: 0,
                shifts_down: 0,
                turnovers: 0,
                bytes_sent: 0,
                bytes_received: 0,
            },
        }
    }

    pub fn config(&self) -> &Config {
        &self.cfg
    }

    /// Change the settings (takes effect for the next connection).
    pub fn set_config(&mut self, cfg: Config) {
        self.cfg = cfg;
    }

    pub fn state(&self) -> State {
        self.state
    }

    pub fn stats(&self) -> ArqStats {
        self.stats
    }

    /// The other station, once a connection is under way.
    pub fn remote(&self) -> Option<StationId> {
        self.remote
    }

    /// The session's bandwidth (meaningful once connected).
    pub fn bandwidth(&self) -> Bandwidth {
        self.bw
    }

    /// The data frame type in use when sending.
    pub fn mode(&self) -> u8 {
        self.modes.get(self.ptr).copied().unwrap_or(0)
    }

    /// Session IDs the demodulator should accept besides 0xFF.
    pub fn sessions(&self) -> [u8; 2] {
        match self.state {
            State::Disc => [self.last_session, 0xFF],
            _ => [self.session, self.last_session],
        }
    }

    /// Bytes waiting to be sent (including any not yet acknowledged).
    pub fn tx_pending(&self) -> usize {
        self.txq.len
    }

    /// Room for more data to send.
    pub fn tx_free(&self) -> usize {
        self.txq.free()
    }

    /// Queue data to send; returns how much was taken.
    pub fn send(&mut self, data: &[u8]) -> usize {
        self.txq.push(data)
    }

    /// Received data, in order, without duplicates.
    pub fn read(&mut self, out: &mut [u8]) -> usize {
        self.rxq.pop(out)
    }

    pub fn rx_pending(&self) -> usize {
        self.rxq.len
    }

    /// Ask for the link when receiving even with nothing queued (ardopcf's
    /// BREAK command).
    pub fn request_break(&mut self) {
        self.break_cmd = true;
    }

    pub fn next_event(&mut self) -> Option<Event> {
        if self.ev_len == 0 {
            return None;
        }
        let e = self.events[self.ev_head].take();
        self.ev_head = (self.ev_head + 1) % EVENTS;
        self.ev_len -= 1;
        e
    }

    fn event(&mut self, e: Event) {
        if self.ev_len == EVENTS {
            self.ev_head = (self.ev_head + 1) % EVENTS;
            self.ev_len -= 1;
        }
        self.events[(self.ev_head + self.ev_len) % EVENTS] = Some(e);
        self.ev_len += 1;
    }

    // ---- host commands ----------------------------------------------

    /// Call `target`. Fails (false) unless disconnected.
    pub fn connect(&mut self, target: &StationId, now: u64) -> bool {
        if self.state != State::Disc {
            return false;
        }
        self.remote = Some(*target);
        self.session = session_of(&self.cfg.mycall, target);
        self.tx
            .con_req(self.cfg.bandwidth, &self.cfg.mycall, target);
        self.state = State::ConReq;
        self.remote_leader_ms = 0;
        self.activity = now;
        self.queue_tx(2000, self.cfg.conreq_repeats.saturating_sub(1));
        true
    }

    /// End the session: DISC until END (or the repeats run out); a call
    /// still being set up is just dropped, nothing more sent. Either way
    /// [`Event::Disconnected`] says when it is over.
    pub fn disconnect(&mut self, now: u64) {
        match self.state {
            State::Disc | State::Disconnecting => {}
            State::ConReq | State::IrsConAck => {
                self.tx_ready = false;
                self.go_disc(Some(Event::Disconnected));
            }
            _ => {
                self.activity = now;
                self.control(frames::DISC);
                self.state = State::Disconnecting;
                self.queue_tx(2000, CONTROL_REPEATS - 1);
            }
        }
    }

    /// Drop everything at once, without telling the other station.
    pub fn abort(&mut self) {
        self.tx_ready = false;
        self.repeat_at = None;
        if self.state != State::Disc {
            self.go_disc(Some(Event::Disconnected));
        }
    }

    // ---- transmit side ----------------------------------------------

    /// The frame to transmit now, if any. `channel_busy`: a frame is being
    /// received, so hold repeats back. Call [`Arq::sent`] when its audio is
    /// out.
    pub fn poll(&mut self, now: u64, channel_busy: bool) -> Option<&Encoded> {
        self.check_timers(now, channel_busy);
        if self.state == State::ConReq && channel_busy {
            // a call never starts over a frame being received
            return None;
        }
        if self.tx_ready {
            self.tx_ready = false;
            self.stats.frames_sent += 1;
            return Some(&self.tx);
        }
        None
    }

    /// The frame from the last [`Arq::poll`] has been transmitted; repeat
    /// timing starts now.
    pub fn sent(&mut self, now: u64) {
        if self.repeat_ms > 0 {
            self.repeat_at = Some(now + self.repeat_ms as u64);
        }
    }

    fn check_timers(&mut self, now: u64, busy: bool) {
        let silent = now.saturating_sub(self.activity);
        match self.state {
            State::Disc => return,
            State::IrsConAck if silent > CONACK_WAIT_MS => {
                self.go_disc(Some(Event::ConnectFailed));
                return;
            }
            s if s.connected() && silent > self.cfg.timeout_ms as u64 => {
                self.go_disc(Some(Event::TimedOut));
                return;
            }
            _ => {}
        }
        let Some(at) = self.repeat_at else { return };
        if now < at || busy {
            return;
        }
        self.repeat_at = None;
        if self.repeats_left == 0 {
            // Bounded repeats used up.
            match self.state {
                State::ConReq | State::IssConAck => self.go_disc(Some(Event::ConnectFailed)),
                State::Disconnecting => self.go_disc(Some(Event::Disconnected)),
                _ => {}
            }
            return;
        }
        if self.repeats_left != u8::MAX {
            self.repeats_left -= 1;
        }
        self.stats.repeats += 1;
        self.tx_ready = true;
    }

    /// Queue `self.tx` to go now; repeat every `interval` ms (0: never),
    /// `repeats` more times (`u8::MAX`: until answered or timed out).
    fn queue_tx(&mut self, interval: u32, repeats: u8) {
        self.tx_ready = true;
        self.repeat_at = None;
        self.repeat_ms = if interval == 0 {
            0
        } else {
            interval_ms(interval, self.remote_leader_ms)
        };
        self.repeats_left = repeats;
    }

    /// A one-off reply (no repeats).
    fn reply(&mut self) {
        self.queue_tx(0, 0);
    }

    fn control(&mut self, t: u8) {
        // Every control type passed here is a valid one.
        let _ = self.tx.control(t, self.session);
    }

    fn go_disc(&mut self, e: Option<Event>) {
        if self.state.connected()
            || self.state == State::Disconnecting
            || self.state == State::IssConAck
        {
            self.last_session = self.session;
        }
        self.state = State::Disc;
        self.repeat_at = None;
        self.repeat_ms = 0;
        self.session = 0xFF;
        self.in_flight = 0;
        if let Some(e) = e {
            self.event(e);
        }
    }

    fn connected(&mut self, now: u64) {
        self.activity = now;
        self.modes = frames::arq_modes(self.bw);
        self.thresholds = frames::shift_up_thresholds(self.bw);
        // ardopcf's fastStart: begin in the middle of the list.
        self.ptr = self.modes.len() / 2;
        self.odd = false;
        self.avg_quality = 0;
        self.ack_ctr = 0;
        self.nak_ctr = 0;
        self.worked = [0; 8];
        self.tried = [false; 8];
        self.last_to_host = None;
        self.last_acked = None;
        self.in_flight = 0;
        if let Some(remote) = self.remote {
            self.event(Event::Connected {
                remote,
                bandwidth: self.bw,
            });
        }
    }

    /// As ISS: the next data frame, or IDLE.
    fn send_data(&mut self) {
        if self.txq.len == 0 {
            self.control(frames::IDLE);
            self.last_sent_data = false;
            self.in_flight = 0;
            self.state = State::Idle;
            self.queue_tx(IDLE_REPEAT_MS, u8::MAX);
            return;
        }
        let t = self.mode() + self.odd as u8;
        let cap = frames::info(t).map_or(0, |i| i.capacity());
        let mut chunk = [0u8; crate::encode::MAX_DATA];
        let n = self
            .txq
            .peek(&mut chunk[..cap.min(crate::encode::MAX_DATA)]);
        if self.tx.data(t, self.session, &chunk[..n]).is_err() {
            // Not expected (types come from the mode list); send IDLE.
            self.control(frames::IDLE);
            self.last_sent_data = false;
            self.state = State::Idle;
            self.queue_tx(IDLE_REPEAT_MS, u8::MAX);
            return;
        }
        self.in_flight = n;
        self.last_sent_data = true;
        self.state = State::Iss;
        self.stats.data_sent += 1;
        let carriers = frames::info(t).map_or(1, |i| i.carriers);
        let base = match carriers {
            1 => 1500,
            2 => 1700,
            4 => 1900,
            _ => 2100,
        };
        self.queue_tx(base, u8::MAX);
    }

    fn quality_avg(&mut self, q: u32) {
        self.avg_quality = if self.avg_quality == 0 {
            q
        } else {
            (self.avg_quality + q).div_ceil(2)
        };
    }

    /// ardopcf's `Gearshift_9`. Returns -1, 0 or 1.
    fn gearshift(&mut self) -> i8 {
        let p = self.ptr;
        if p >= self.modes.len() {
            return 0;
        }
        let down_naks = if self.worked[p] == 0 { 1 } else { 2 };
        if self.ack_ctr > 0 {
            self.worked[p] = self.worked[p].saturating_add(1);
        }
        if p > 0 && self.nak_ctr >= down_naks {
            self.ptr -= 1;
            self.avg_quality = 0;
            self.nak_ctr = 0;
            self.ack_ctr = 0;
            self.stats.shifts_down += 1;
            return -1;
        }
        let thr = self.thresholds.get(p).copied().unwrap_or(0) as u32;
        if self.avg_quality > thr && p + 1 < self.modes.len() && self.ack_ctr >= 2 {
            let cap = frames::info(self.modes[p]).map_or(0, |i| i.capacity());
            if self.txq.len <= cap {
                return 0;
            }
            if self.tried[p + 1] && self.worked[p + 1] == 0 && self.ack_ctr < 5 {
                return 0;
            }
            self.ptr += 1;
            self.tried[self.ptr] = true;
            self.avg_quality = 0;
            self.nak_ctr = 0;
            self.ack_ctr = 0;
            self.stats.shifts_up += 1;
            return 1;
        }
        0
    }

    // ---- receive side -----------------------------------------------

    /// A frame came in (call for every frame the demodulator reports).
    pub fn on_frame(&mut self, f: &RxFrame, now: u64) {
        let t = f.frame_type;
        // Unconnected frames (session 0xFF) only matter when idle.
        let ours = f.session == self.session && self.session != 0xFF;
        match self.state {
            State::Disc => self.in_disc(f, now),
            State::ConReq => {
                if !ours || !f.ok {
                    return;
                }
                if let Some(bw) = Bandwidth::from_con_ack(t) {
                    let theirs = BandwidthSetting {
                        bandwidth: bw,
                        forced: true,
                    };
                    if self.cfg.bandwidth.negotiate(theirs).is_none() {
                        return; // wider than we asked for: never sent
                    }
                    self.bw = bw;
                    self.remote_leader_ms = f.data[0] as u32 * 10;
                    self.activity = now;
                    self.tx.con_ack(bw, f.leader_ms as u32, self.session);
                    self.state = State::IssConAck;
                    self.queue_tx(2000, CONTROL_REPEATS - 1);
                } else if t == frames::CON_REJ_BW || t == frames::CON_REJ_BUSY {
                    self.go_disc(Some(Event::Rejected(t)));
                }
            }
            State::IssConAck => {
                if !ours {
                    return;
                }
                if (f.ok && frames::is_ack(t)) || t == frames::BREAK {
                    self.state = State::Iss;
                    self.connected(now);
                    if t == frames::BREAK {
                        self.become_irs(now);
                    } else {
                        self.send_data();
                    }
                } else if t == frames::DISC {
                    self.end_on_disc();
                }
            }
            State::IrsConAck => {
                if f.session == 0xFF && f.ok && frames::is_con_req(t) {
                    // The caller missed our ConAck.
                    self.in_disc(f, now);
                    return;
                }
                if ours && f.ok && frames::is_con_ack(t) {
                    self.remote_leader_ms = f.data[0] as u32 * 10;
                    self.state = State::Irs;
                    self.connected(now);
                    self.tx.ack(100, self.session);
                    self.reply();
                }
            }
            // ardopcf answers DISC with an END carrying session 0xFF (it
            // clears its session ID first), so take that END too.
            State::Disconnecting if t == frames::END && f.session == frames::SESSION_FEC => {
                self.repeat_at = None;
                self.go_disc(Some(Event::Disconnected));
            }
            _ if !ours => {}
            State::Iss | State::Idle => self.as_iss(f, now),
            State::Irs => self.as_irs(f, now),
            State::IrsToIss => {
                self.activity = now;
                if frames::is_ack(t) {
                    self.state = State::Iss;
                    self.stats.turnovers += 1;
                    self.event(Event::NowIss);
                    self.send_data();
                } else if t == frames::DISC {
                    self.end_on_disc();
                } else if frames::is_data(t) || t == frames::IDLE {
                    self.control(frames::BREAK);
                    self.queue_tx(1000 + 500 * (self.break_count % 4), u8::MAX);
                }
            }
            State::Disconnecting => {
                if t == frames::END || t == frames::DISC {
                    if t == frames::DISC {
                        self.control(frames::END);
                        self.reply();
                    } else {
                        self.repeat_at = None;
                    }
                    self.go_disc(Some(Event::Disconnected));
                }
            }
        }
    }

    fn in_disc(&mut self, f: &RxFrame, now: u64) {
        let t = f.frame_type;
        if t == frames::DISC && f.session == self.last_session && self.last_session != 0xFF {
            // Our END was missed.
            let s = self.session;
            self.session = self.last_session;
            self.control(frames::END);
            self.session = s;
            self.reply();
            return;
        }
        if !self.cfg.listen || !f.ok || f.len < 12 {
            return;
        }
        let mut a = [0u8; 6];
        let mut b = [0u8; 6];
        a.copy_from_slice(&f.data[..6]);
        b.copy_from_slice(&f.data[6..12]);
        let (Ok(caller), Ok(target)) = (StationId::from_packed(&a), StationId::from_packed(&b))
        else {
            return;
        };
        if target != self.cfg.mycall {
            return;
        }
        if t == frames::PING && self.state == State::Disc {
            self.tx.ping_ack(f.snr_db as i32, f.quality);
            self.reply();
            return;
        }
        let Some(req) = BandwidthSetting::from_con_req(t) else {
            return;
        };
        self.session = session_of(&caller, &target);
        match self.cfg.bandwidth.negotiate(req) {
            Some(bw) => {
                self.bw = bw;
                self.remote = Some(caller);
                self.activity = now;
                self.tx.con_ack(bw, f.leader_ms as u32, self.session);
                self.state = State::IrsConAck;
                self.reply();
            }
            None => {
                self.control(frames::CON_REJ_BW);
                self.session = 0xFF;
                self.reply();
            }
        }
    }

    fn as_iss(&mut self, f: &RxFrame, now: u64) {
        let t = f.frame_type;
        if frames::is_ack(t) {
            self.activity = now;
            if self.last_sent_data {
                self.stats.acks += 1;
                self.ack_ctr += 1;
                self.txq.drop_front(self.in_flight);
                self.stats.bytes_sent += self.in_flight as u32;
                self.in_flight = 0;
                self.odd = !self.odd;
                self.quality_avg(frames::field_to_quality(t - frames::DATA_ACK_MIN) as u32);
                self.gearshift();
                self.nak_ctr = 0;
                self.send_data();
            } else if self.txq.len > 0 {
                self.send_data();
            }
            // ACK of IDLE with nothing to send: keep repeating IDLE.
        } else if frames::is_nak(t) {
            self.activity = now;
            if !self.last_sent_data {
                return;
            }
            self.stats.naks += 1;
            self.nak_ctr += 1;
            self.quality_avg(frames::field_to_quality(t) as u32);
            if self.gearshift() != 0 {
                self.nak_ctr = 0;
            }
            self.ack_ctr = 0;
            self.send_data();
        } else if t == frames::BREAK {
            self.activity = now;
            self.become_irs(now);
        } else if t == frames::DISC {
            self.end_on_disc();
        }
    }

    fn become_irs(&mut self, now: u64) {
        self.in_flight = 0;
        self.tx.ack(100, self.session);
        self.reply();
        self.state = State::Irs;
        self.last_to_host = None;
        self.last_acked = None;
        self.activity = now;
        self.stats.turnovers += 1;
        self.event(Event::NowIrs);
    }

    fn end_on_disc(&mut self) {
        self.control(frames::END);
        self.reply();
        self.go_disc(Some(Event::Disconnected));
    }

    fn as_irs(&mut self, f: &RxFrame, now: u64) {
        let t = f.frame_type;
        // As ardopcf: a data frame is answered with BREAK only on the host's
        // BREAK command; AUTOBREAK waits for the ISS's IDLE. (ardopcf's ISS
        // drops its send queue when BREAKed, so breaking in on its data
        // would lose that data.)
        let want_break = self.break_cmd || (self.cfg.auto_break && self.txq.len > 0);
        if frames::is_data(t) {
            self.activity = now;
            if f.ok {
                if self.break_cmd && Some(t) != self.last_acked {
                    self.start_break();
                    return;
                }
                if Some(t) != self.last_to_host {
                    if self.rxq.free() < f.len {
                        // No room: no answer, the ISS will repeat.
                        return;
                    }
                    self.rxq.push(f.payload());
                    self.stats.bytes_received += f.len as u32;
                    self.last_to_host = Some(t);
                }
                self.tx.ack(f.quality, self.session);
                self.last_acked = Some(t);
            } else if Some(t) == self.last_acked {
                self.tx.ack(f.quality, self.session);
            } else {
                self.tx.nak(f.quality, self.session);
            }
            self.reply();
        } else if t == frames::IDLE {
            self.activity = now;
            if want_break {
                self.start_break();
            } else {
                self.tx.ack(100, self.session);
                self.reply();
            }
        } else if t == frames::BREAK {
            // The other station missed our ACK to its BREAK.
            self.activity = now;
            self.tx.ack(100, self.session);
            self.reply();
        } else if frames::is_con_ack(t) {
            // The caller missed our DataACK.
            self.activity = now;
            self.tx.ack(100, self.session);
            self.reply();
        } else if t == frames::DISC {
            self.end_on_disc();
        }
    }

    fn start_break(&mut self) {
        self.break_cmd = false;
        self.break_count = self.break_count.wrapping_add(1);
        self.control(frames::BREAK);
        self.state = State::IrsToIss;
        // ardopcf: 1 to 3 s, random.
        self.queue_tx(1000 + 500 * (self.break_count % 4), u8::MAX);
    }
}

fn session_of(caller: &StationId, target: &StationId) -> u8 {
    let mut a = [0u8; 10];
    let mut b = [0u8; 10];
    let n = caller.write(&mut a);
    let m = target.write(&mut b);
    frames::session_id(&a[..n], &b[..m])
}

/// ardopcf's `ComputeInterFrameInterval`.
fn interval_ms(requested: u32, remote_leader_ms: u32) -> u32 {
    (requested + remote_leader_ms).max(1000)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn queue_wraps() {
        let mut q = Queue::new();
        let data: Vec<u8> = (0..=255u8).cycle().take(QUEUE - 10).collect();
        assert_eq!(q.push(&data), QUEUE - 10);
        let mut out = vec![0u8; 3000];
        assert_eq!(q.pop(&mut out), 3000);
        assert_eq!(out[..], data[..3000]);
        assert_eq!(q.push(&data[..2000]), 2000);
        assert_eq!(q.push(&data[..3000]), 1010);
        assert_eq!(q.free(), 0);
    }

    #[test]
    fn repeat_interval() {
        assert_eq!(interval_ms(1500, 0), 1500);
        assert_eq!(interval_ms(500, 200), 1000);
        assert_eq!(interval_ms(2000, 300), 2300);
    }

    /// What a demodulator would make of `e` heard cleanly.
    fn heard(e: &Encoded) -> RxFrame {
        let b = e.as_slice();
        let t = b[0];
        let mut f = RxFrame {
            frame_type: t,
            session: t ^ b[1],
            ok: true,
            data: [0; crate::encode::MAX_DATA],
            len: 0,
            quality: 90,
            snr_db: 20,
            offset_dhz: 0,
            leader_ms: 240,
            rs_fixed: 0,
            carriers_ok: 0,
        };
        if frames::is_data(t) {
            let info = frames::info(t).unwrap();
            let per = info.bytes_per_carrier(t);
            for blk in b[2..].chunks(per) {
                let n = blk[0] as usize;
                f.data[f.len..f.len + n].copy_from_slice(&blk[1..1 + n]);
                f.len += n;
            }
        } else if b.len() == 18 {
            f.data[..12].copy_from_slice(&b[2..14]);
            f.len = 12;
        } else if b.len() == 5 {
            f.data[0] = b[2];
            f.len = 1;
        }
        f
    }

    #[test]
    fn irs_with_data_acks_data_and_breaks_on_idle() {
        // ardopcf's IRS, AUTOBREAK on, ACKs and keeps every good data frame
        // and BREAKs only when the ISS sends IDLE; a BREAK in answer to a
        // data frame makes ardopcf's ISS clear its send queue.
        let a_id = StationId::parse(b"W1BAW").unwrap();
        let b_id = StationId::parse(b"N0CALL").unwrap();
        let bw = BandwidthSetting {
            bandwidth: Bandwidth::B500,
            forced: false,
        };
        let mut a = Arq::new(Config::new(a_id, bw));
        let mut b = Arq::new(Config::new(b_id, bw));
        let a_data: Vec<u8> = (0..300).map(|i| (i * 7) as u8).collect();
        let b_data: Vec<u8> = (0..100).map(|i| (i * 11 + 3) as u8).collect();
        a.send(&a_data);
        b.send(&b_data);
        assert!(a.connect(&b_id, 0));
        let (mut a_got, mut b_got) = (vec![], vec![]);
        let mut b_sent = vec![];
        let mut a_last_data = false;
        let mut first_reply_to_data = None;
        let mut buf = [0u8; 1024];
        let mut now = 0;
        while now < 300_000 && (a_got.len() < b_data.len() || b_got.len() < a_data.len()) {
            if let Some(e) = a.poll(now, false) {
                let f = heard(e);
                a_last_data = frames::is_data(f.frame_type);
                a.sent(now + 1000);
                b.on_frame(&f, now + 1000);
            }
            if let Some(e) = b.poll(now, false) {
                let f = heard(e);
                b_sent.push(f.frame_type);
                if a_last_data && first_reply_to_data.is_none() {
                    first_reply_to_data = Some(f.frame_type);
                }
                b.sent(now + 500);
                a.on_frame(&f, now + 500);
            }
            let n = b.read(&mut buf);
            b_got.extend_from_slice(&buf[..n]);
            let n = a.read(&mut buf);
            a_got.extend_from_slice(&buf[..n]);
            now += 100;
        }
        assert!(
            frames::is_ack(first_reply_to_data.unwrap()),
            "answered data with {:02x}",
            first_reply_to_data.unwrap()
        );
        assert_eq!(b_got, a_data);
        assert_eq!(a_got, b_data);
        // b's BREAK came only after a's data was all through (on IDLE)
        assert!(b_sent.contains(&frames::BREAK));
    }

    #[test]
    fn end_with_session_ff_completes_our_disconnect() {
        // ardopcf answers DISC with END after resetting its session ID, so
        // that END carries session 0xFF (ARQ.c, DISC received as IRS).
        let a_id = StationId::parse(b"W1BAW").unwrap();
        let b_id = StationId::parse(b"N0CALL").unwrap();
        let bw = BandwidthSetting {
            bandwidth: Bandwidth::B500,
            forced: false,
        };
        let mut a = Arq::new(Config::new(a_id, bw));
        let mut b = Arq::new(Config::new(b_id, bw));
        assert!(a.connect(&b_id, 0));
        let mut now = 0;
        while !(a.state().connected() && b.state().connected()) && now < 60_000 {
            if let Some(e) = a.poll(now, false) {
                let f = heard(e);
                a.sent(now + 1000);
                b.on_frame(&f, now + 1000);
            }
            if let Some(e) = b.poll(now, false) {
                let f = heard(e);
                b.sent(now + 500);
                a.on_frame(&f, now + 500);
            }
            now += 100;
        }
        while a.next_event().is_some() {}
        a.disconnect(now);
        assert_eq!(
            a.poll(now, false).map(|e| e.frame_type()),
            Some(frames::DISC)
        );
        a.sent(now + 500);
        let mut end = Encoded::new();
        end.control(frames::END, frames::SESSION_FEC).unwrap();
        a.on_frame(&heard(&end), now + 1500);
        assert_eq!(a.state(), State::Disc);
        assert_eq!(a.next_event(), Some(Event::Disconnected));
        assert!(
            a.poll(now + 10_000, false).is_none(),
            "no DISC repeat after END"
        );
    }

    fn station(call: &[u8], bandwidth: Bandwidth) -> Arq {
        Arq::new(Config::new(
            StationId::parse(call).unwrap(),
            BandwidthSetting {
                bandwidth,
                forced: false,
            },
        ))
    }

    /// A frame of the session a station with this ID has with us.
    fn of(a: &Arq, make: impl Fn(&mut Encoded, u8)) -> RxFrame {
        let mut e = Encoded::new();
        make(&mut e, a.session);
        heard(&e)
    }

    /// `a` has called and heard a ConAck of 500 Hz.
    fn half_connected() -> Arq {
        let mut a = station(b"W1BAW", Bandwidth::B500);
        assert!(a.connect(&StationId::parse(b"N0CALL").unwrap(), 0));
        assert!(a.poll(0, false).is_some());
        a.sent(600);
        let f = of(&a, |e, s| e.con_ack(Bandwidth::B500, 240, s));
        a.on_frame(&f, 1500);
        assert_eq!(a.state(), State::IssConAck);
        a
    }

    #[test]
    fn disconnect_while_calling_says_so_and_sends_nothing_more() {
        let mut a = station(b"W1BAW", Bandwidth::B500);
        let them = StationId::parse(b"N0CALL").unwrap();
        // before the first ConReq went out, and after it
        for first in [false, true] {
            assert!(a.connect(&them, 0));
            if first {
                assert!(a.poll(0, false).is_some());
                a.sent(600);
            }
            a.disconnect(700);
            assert_eq!(a.state(), State::Disc);
            assert_eq!(a.next_event(), Some(Event::Disconnected));
            assert_eq!(a.next_event(), None);
            assert!(a.poll(10_000, false).is_none());
        }
    }

    #[test]
    fn a_gateway_that_ends_the_handshake_gets_its_end() {
        let mut a = half_connected();
        assert!(a.poll(1500, false).is_some());
        a.sent(2000);
        let f = of(&a, |e, s| {
            e.control(frames::DISC, s).unwrap();
        });
        a.on_frame(&f, 3000);
        assert_eq!(a.state(), State::Disc);
        assert_eq!(a.next_event(), Some(Event::Disconnected));
        assert_eq!(
            a.poll(3000, false).map(|e| e.frame_type()),
            Some(frames::END)
        );
    }

    #[test]
    fn a_wider_answer_than_asked_is_not_taken() {
        // we asked for 500 Hz at most: nothing of ours may go out wider
        let mut a = station(b"W1BAW", Bandwidth::B500);
        assert!(a.connect(&StationId::parse(b"N0CALL").unwrap(), 0));
        assert!(a.poll(0, false).is_some());
        a.sent(600);
        for bw in [Bandwidth::B1000, Bandwidth::B2000] {
            let f = of(&a, |e, s| e.con_ack(bw, 240, s));
            a.on_frame(&f, 1500);
            assert_eq!(a.state(), State::ConReq);
        }
        // narrower is the gateway's right
        let f = of(&a, |e, s| e.con_ack(Bandwidth::B200, 240, s));
        a.on_frame(&f, 1600);
        assert_eq!(a.state(), State::IssConAck);
        assert_eq!(a.bandwidth(), Bandwidth::B200);
    }

    #[test]
    fn the_first_call_waits_for_a_frame_being_received() {
        let mut a = station(b"W1BAW", Bandwidth::B500);
        assert!(a.connect(&StationId::parse(b"N0CALL").unwrap(), 0));
        assert!(a.poll(0, true).is_none());
        assert!(a.poll(900, true).is_none());
        assert!(a.poll(1000, false).is_some());
    }

    #[test]
    fn connect_only_when_disconnected() {
        let me = StationId::parse(b"W1BAW").unwrap();
        let them = StationId::parse(b"N0CALL").unwrap();
        let mut a = Arq::new(Config::new(
            me,
            BandwidthSetting {
                bandwidth: Bandwidth::B500,
                forced: false,
            },
        ));
        assert!(a.connect(&them, 0));
        assert!(!a.connect(&them, 0));
        let f = a.poll(0, false).unwrap();
        assert_eq!(f.frame_type(), 0x32);
        a.sent(500);
        assert!(a.poll(2000, false).is_none());
        // repeats every 2 s from the end of the last one, 5 in all
        let mut n = 1;
        let mut t = 2500;
        while a.state() == State::ConReq {
            if a.poll(t, false).is_some() {
                n += 1;
                a.sent(t + 500);
            }
            t += 100;
        }
        assert_eq!(n, 5);
        assert_eq!(a.next_event(), Some(Event::ConnectFailed));
    }
}
