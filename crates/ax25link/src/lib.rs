//! AX.25 connected mode (version 2.0, modulo 8) for one link at a time:
//! the layer under a packet terminal or a BBS.
//!
//! Written from the AX.25 link access protocol description, not from any
//! existing implementation. The caller owns the radio and the clock:
//!
//! - [`Link::rx_frame`]: a received frame (FCS removed);
//! - [`Link::tick`]: time passing, for the T1 (retry) and T3 (keep-alive)
//!   timers;
//! - [`Link::poll_tx`]: the next frame to send, when the channel is free;
//! - [`Link::connect`], [`Link::disconnect`], [`Link::send`],
//!   [`Link::read`], [`Link::poll_event`]: the user side.
//!
//! What is done: SABM/UA/DISC/DM, I frames with a window of up to 7, RR, RNR
//! and REJ, flow control both ways (RNR when the receive buffer is full),
//! go-back-N retransmission, T1 retries up to N2, T3 keep-alive, digipeater
//! paths (reversed on an incoming connect), and FRMR. A frame the link
//! cannot accept (N(R) outside the window, an undefined control field, an
//! information field that is too long or not allowed) is answered with FRMR
//! and the link is held in the frame-reject condition: further I and S
//! frames are answered with FRMR again and not taken in, until the other
//! side resets the link with SABM or disconnects. A received FRMR resets the
//! link from our side (SABM), which loses any data not yet acknowledged.
//! Modulo 128 (SABME, falling back to SABM) is done when `Config::extended`
//! is on. Version 2.2 XID parameter negotiation and selective reject (SREJ)
//! are done when `Config::xid` / `Config::srej` are on (see the [`xid`]
//! module and the notes on [`Config`]); both default off, so a plain link
//! behaves exactly as version 2.0 / the earlier modulo-128 work did. The
//! modulo-128 FRMR layout is from memory of the standard and has not been
//! checked against it or another station. One [`Link`] is one connection;
//! [`switch::Switch`] runs several at once (a second caller gets a free link,
//! and DM only when all are busy).
//!
//! `no_std`, no allocation: about 4.5 kB of buffers in each [`Link`], plus a
//! small selective-reject reorder store when `srej` is on.
#![cfg_attr(not(test), no_std)]

pub mod switch;
pub mod xid;

use aprs::ax25::{encode_frame, Addr, CmdResp, Fields, Frame, MAX_DIGIS};

/// Largest information field in one I frame.
pub const MAX_PACLEN: usize = 256;
const TXQ: usize = 1024;
const RXQ: usize = 1024;
const CTLQ: usize = 8;
const EVQ: usize = 4;
const PID_NONE: u8 = 0xF0;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Config {
    /// Window: I frames sent before an acknowledgement is needed (1..=7).
    pub window: u8,
    /// Bytes in each I frame (1..=[`MAX_PACLEN`]).
    pub paclen: u16,
    /// Retries before giving up.
    pub n2: u8,
    /// Wait for an answer before retrying, ms (1200 baud: 4000 or more).
    pub t1_ms: u32,
    /// Idle time before a keep-alive poll, ms.
    pub t3_ms: u32,
    /// Modulo-128 sequence numbers (version 2.2): ask for them when calling
    /// (SABME, falling back to SABM if the peer will not) and accept them
    /// when called. Off, the link is version 2.0 and refuses SABME.
    pub extended: bool,
    /// XID parameter negotiation (version 2.2): when calling, send an XID
    /// command once the link is up and adjust the working window, I-field
    /// length, T1 and N2 to the peer's answer; when called, answer an XID
    /// command and adjust the same way. If the peer does not understand XID
    /// (it answers FRMR, or never answers), the defaults stand and the link
    /// is unaffected. Off, no XID is sent and an XID command is ignored, as
    /// before.
    pub xid: bool,
    /// Selective reject (version 2.2): when a gap is seen, ask the sender to
    /// resend only the missing frame(s), not everything after them, and
    /// honour SREJ from the peer the same way. Only used once XID has agreed
    /// that both sides do SREJ (so `xid` must also be on); otherwise the link
    /// keeps implicit reject (REJ, go-back-N) and still answers a peer's SREJ
    /// with FRMR, exactly as version 2.0 does. Off, REJ only.
    pub srej: bool,
}

impl Config {
    pub const DEFAULT: Config = Config {
        window: 4,
        paclen: 128,
        n2: 10,
        t1_ms: 4000,
        t3_ms: 180_000,
        extended: false,
        xid: false,
        srej: false,
    };
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum State {
    Disconnected,
    /// SABM sent, waiting for UA.
    Connecting,
    Connected,
    /// DISC sent, waiting for UA.
    Disconnecting,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reason {
    /// We asked for it.
    Local,
    /// The other side disconnected.
    Remote,
    /// The other side answered DM to our connect.
    Refused,
    /// No answer after N2 tries.
    Timeout,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    Connected { incoming: bool },
    Disconnected(Reason),
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Kind {
    Rr,
    Rnr,
    Rej,
    Srej,
    Sabm,
    Sabme,
    Disc,
    Ua,
    Frmr,
    Xid,
}

#[derive(Clone, Copy)]
struct Ctl {
    kind: Kind,
    cmd: bool,
    pf: bool,
    /// N(R) for an SREJ (the frame to resend); unused by the others, which
    /// carry V(R).
    nr: u8,
}

/// How many out-of-order frames the selective-reject reorder store holds; a
/// gap wider than this falls back to waiting for the sender's timeout.
const SREJ_HELD: usize = 8;

/// FRMR flag bits (third information byte).
const REJ_W: u8 = 1; // control field undefined or not implemented
const REJ_X: u8 = 2; // information field not permitted
const REJ_Y: u8 = 4; // information field too long
const REJ_Z: u8 = 8; // N(R) invalid

/// An empty address, for const initialisation.
pub const BLANK: Addr = Addr {
    call: [b' '; 6],
    ssid: 0,
    flag: false,
};

const NO_CTL: Ctl = Ctl {
    kind: Kind::Rr,
    cmd: false,
    pf: false,
    nr: 0,
};

fn sub(a: u8, b: u8, mask: u8) -> u8 {
    a.wrapping_sub(b) & mask
}

pub struct Link {
    cfg: Config,
    local: Addr,
    listening: bool,
    state: State,
    peer: Addr,
    digis: [Addr; MAX_DIGIS],
    n_digis: usize,
    // Sequence variables.
    vs: u8,
    va: u8,
    vr: u8,
    nxt: u8,
    rc: u8,
    recovery: bool,
    peer_busy: bool,
    own_busy: bool,
    reject_sent: bool,
    ack_pending: bool,
    /// In the frame-reject condition; `frmr` is what we told the peer.
    in_reject: bool,
    frmr: [u8; 5],
    frmr_len: usize,
    /// Modulo 128 in force on this link (else 8).
    ext: bool,
    /// We sent SABME and have not been answered yet.
    trying_ext: bool,
    /// Selective reject agreed by XID: send and honour SREJ.
    srej_ok: bool,
    /// Working parameters, from [`Config`] and then from XID negotiation.
    eff_window: u8,
    eff_paclen: u16,
    eff_t1: u32,
    eff_n2: u8,
    /// XID (version 2.2): a command is out and we await the response.
    xid_pending: bool,
    /// XID negotiation is finished (done, given up, or not wanted).
    xid_done: bool,
    xid_rc: u8,
    xid_t: Option<u32>,
    /// Selective-reject reorder store, indexed by offset from V(R): slot `i`
    /// holds the frame `V(R) + i`. Slot 0 is the next expected (only filled
    /// by the shift when a gap closes). `srej_asked[i]` marks a frame we have
    /// already asked the sender to resend.
    oos: [[u8; MAX_PACLEN]; SREJ_HELD],
    oos_len: [u16; SREJ_HELD],
    oos_have: [bool; SREJ_HELD],
    srej_asked: [bool; SREJ_HELD],
    /// Sequence numbers the peer's SREJ asked us to resend.
    resend: [u8; SREJ_HELD],
    resend_n: usize,
    t1: Option<u32>,
    t3: Option<u32>,
    // Buffers.
    win: [[u8; MAX_PACLEN]; 8],
    win_len: [u16; 8],
    txq: [u8; TXQ],
    tx_head: usize,
    tx_len: usize,
    rxq: [u8; RXQ],
    rx_head: usize,
    rx_len: usize,
    ctl: [Ctl; CTLQ],
    ctl_n: usize,
    /// A DM for a station that is not our peer, kept apart from the link.
    refusal: [u8; 96],
    refusal_len: usize,
    ev: [Option<Event>; EVQ],
}

impl Link {
    /// A link for station `local`, not listening.
    pub const fn new(local: Addr, cfg: Config) -> Link {
        Link {
            cfg,
            local,
            listening: false,
            state: State::Disconnected,
            peer: BLANK,
            digis: [BLANK; MAX_DIGIS],
            n_digis: 0,
            vs: 0,
            va: 0,
            vr: 0,
            nxt: 0,
            rc: 0,
            recovery: false,
            peer_busy: false,
            own_busy: false,
            reject_sent: false,
            ack_pending: false,
            in_reject: false,
            frmr: [0; 5],
            frmr_len: 3,
            ext: false,
            trying_ext: false,
            srej_ok: false,
            eff_window: cfg.window,
            eff_paclen: cfg.paclen,
            eff_t1: cfg.t1_ms,
            eff_n2: cfg.n2,
            xid_pending: false,
            xid_done: false,
            xid_rc: 0,
            xid_t: None,
            oos: [[0; MAX_PACLEN]; SREJ_HELD],
            oos_len: [0; SREJ_HELD],
            oos_have: [false; SREJ_HELD],
            srej_asked: [false; SREJ_HELD],
            resend: [0; SREJ_HELD],
            resend_n: 0,
            t1: None,
            t3: None,
            win: [[0; MAX_PACLEN]; 8],
            win_len: [0; 8],
            txq: [0; TXQ],
            tx_head: 0,
            tx_len: 0,
            rxq: [0; RXQ],
            rx_head: 0,
            rx_len: 0,
            ctl: [NO_CTL; CTLQ],
            ctl_n: 0,
            refusal: [0; 96],
            refusal_len: 0,
            ev: [None; EVQ],
        }
    }

    /// Change our callsign (only while disconnected). False otherwise.
    pub fn set_call(&mut self, local: Addr) -> bool {
        if self.state != State::Disconnected {
            return false;
        }
        self.local = local;
        true
    }

    /// Change the parameters (only while disconnected). False otherwise.
    pub fn set_config(&mut self, cfg: Config) -> bool {
        if self.state != State::Disconnected {
            return false;
        }
        self.cfg = cfg;
        true
    }

    /// Accept incoming connections to our call (a BBS does).
    pub fn listen(&mut self, on: bool) {
        self.listening = on;
    }

    pub fn state(&self) -> State {
        self.state
    }

    /// Our own address.
    pub fn local(&self) -> &Addr {
        &self.local
    }

    /// The station on the other end (meaningful unless disconnected).
    pub fn peer(&self) -> &Addr {
        &self.peer
    }

    // ---- user side -------------------------------------------------------

    /// Start a connection to `peer` through `digis` (none for direct).
    /// False if a link exists or the path is too long.
    pub fn connect(&mut self, peer: Addr, digis: &[Addr]) -> bool {
        if self.state != State::Disconnected || digis.len() > MAX_DIGIS {
            return false;
        }
        self.reset();
        self.peer = peer;
        self.n_digis = digis.len();
        for (d, s) in self.digis.iter_mut().zip(digis) {
            *d = *s;
            d.flag = false; // not yet repeated
        }
        self.state = State::Connecting;
        self.rc = 0;
        self.trying_ext = self.cfg.extended;
        self.ext = false;
        self.queue(
            if self.trying_ext {
                Kind::Sabme
            } else {
                Kind::Sabm
            },
            true,
            true,
        );
        self.t1 = Some(self.t1v());
        true
    }

    /// True while the link runs with modulo-128 sequence numbers.
    pub fn is_extended(&self) -> bool {
        self.ext
    }

    /// True once XID has agreed that both ends use selective reject.
    pub fn uses_srej(&self) -> bool {
        self.srej_ok
    }

    /// The working transmit window after any XID negotiation (at most 7).
    pub fn effective_window(&self) -> u8 {
        self.window_lim()
    }

    /// The working transmit I-field length in bytes after any XID negotiation.
    pub fn effective_paclen(&self) -> usize {
        self.paclen_lim()
    }

    /// End the link. A connected link says DISC and waits for the answer.
    pub fn disconnect(&mut self) {
        match self.state {
            State::Connected => {
                self.state = State::Disconnecting;
                self.rc = 0;
                self.t3 = None;
                self.queue(Kind::Disc, true, true);
                self.t1 = Some(self.t1v());
            }
            State::Connecting => {
                self.finish(Reason::Local);
            }
            _ => {}
        }
    }

    /// Queue bytes to send. Returns how many were accepted (room is
    /// limited); 0 if not connected.
    pub fn send(&mut self, data: &[u8]) -> usize {
        if self.state != State::Connected {
            return 0;
        }
        let n = data.len().min(TXQ - self.tx_len);
        for &b in &data[..n] {
            self.txq[(self.tx_head + self.tx_len) % TXQ] = b;
            self.tx_len += 1;
        }
        n
    }

    /// Room for more bytes in [`send`](Self::send).
    pub fn send_room(&self) -> usize {
        TXQ - self.tx_len
    }

    /// Bytes received, in order. Reading frees room and ends our "busy".
    pub fn read(&mut self, out: &mut [u8]) -> usize {
        let n = out.len().min(self.rx_len);
        for o in out[..n].iter_mut() {
            *o = self.rxq[self.rx_head];
            self.rx_head = (self.rx_head + 1) % RXQ;
        }
        self.rx_len -= n;
        if self.own_busy && RXQ - self.rx_len >= MAX_PACLEN {
            self.own_busy = false;
            if self.state == State::Connected {
                self.queue(Kind::Rr, false, false); // tell the sender to go on
            }
        }
        n
    }

    /// Bytes waiting to be read.
    pub fn available(&self) -> usize {
        self.rx_len
    }

    /// Everything sent has been acknowledged.
    pub fn idle(&self) -> bool {
        self.tx_len == 0 && self.va == self.vs
    }

    pub fn poll_event(&mut self) -> Option<Event> {
        let e = self.ev[0]?;
        self.ev.copy_within(1.., 0);
        self.ev[EVQ - 1] = None;
        Some(e)
    }

    // ---- internals -------------------------------------------------------

    fn event(&mut self, e: Event) {
        if let Some(slot) = self.ev.iter_mut().find(|s| s.is_none()) {
            *slot = Some(e);
        }
    }

    fn reset(&mut self) {
        self.vs = 0;
        self.va = 0;
        self.vr = 0;
        self.nxt = 0;
        self.rc = 0;
        self.recovery = false;
        self.peer_busy = false;
        self.own_busy = false;
        self.reject_sent = false;
        self.ack_pending = false;
        self.in_reject = false;
        self.t1 = None;
        self.t3 = None;
        self.tx_head = 0;
        self.tx_len = 0;
        self.ctl_n = 0;
        // Version 2.2 state back to the configured defaults.
        self.srej_ok = false;
        self.eff_window = self.cfg.window;
        self.eff_paclen = self.cfg.paclen;
        self.eff_t1 = self.cfg.t1_ms;
        self.eff_n2 = self.cfg.n2;
        self.xid_pending = false;
        self.xid_done = false;
        self.xid_rc = 0;
        self.xid_t = None;
        self.oos_have = [false; SREJ_HELD];
        self.oos_len = [0; SREJ_HELD];
        self.srej_asked = [false; SREJ_HELD];
        self.resend_n = 0;
    }

    // ---- working parameters (from Config, then XID negotiation) ----------

    fn t1v(&self) -> u32 {
        self.eff_t1.max(1)
    }

    fn n2v(&self) -> u8 {
        self.eff_n2
    }

    /// Transmit window, never above 7 (only 7 frames are ever outstanding).
    /// With selective reject the modulo-8 window is held to 4 (half the
    /// modulo), so a resent frame and a future frame can never share an
    /// offset at the receiver; modulo 128 has room for the full 7.
    fn window_lim(&self) -> u8 {
        let hi = if self.srej_ok && !self.ext { 4 } else { 7 };
        self.eff_window.clamp(1, hi)
    }

    /// Transmit I-field length in bytes.
    fn paclen_lim(&self) -> usize {
        self.eff_paclen.clamp(1, MAX_PACLEN as u16) as usize
    }

    fn finish(&mut self, why: Reason) {
        self.state = State::Disconnected;
        self.reset();
        self.event(Event::Disconnected(why));
    }

    fn queue(&mut self, kind: Kind, cmd: bool, pf: bool) {
        if self.ctl_n < CTLQ {
            self.ctl[self.ctl_n] = Ctl {
                kind,
                cmd,
                pf,
                nr: 0,
            };
            self.ctl_n += 1;
        }
    }

    /// Queue a selective reject naming the frame `nr` to be resent (P = 0).
    fn queue_srej(&mut self, nr: u8) {
        if self.ctl_n < CTLQ {
            self.ctl[self.ctl_n] = Ctl {
                kind: Kind::Srej,
                cmd: false,
                pf: false,
                nr,
            };
            self.ctl_n += 1;
        }
    }

    fn outstanding(&self) -> u8 {
        sub(self.vs, self.va, self.mask())
    }

    /// Sequence number mask: 7 or 127.
    fn mask(&self) -> u8 {
        if self.ext {
            127
        } else {
            7
        }
    }

    /// Acknowledge up to `nr`. False if it is outside the window.
    fn ack(&mut self, nr: u8) -> bool {
        let acked = sub(nr, self.va, self.mask());
        if acked > self.outstanding() {
            return false;
        }
        let sent = sub(self.nxt, self.va, self.mask());
        self.va = nr;
        if sent < acked {
            self.nxt = nr;
        }
        if acked > 0 {
            self.rc = 0;
            self.prune_resend();
        }
        if self.va == self.vs {
            if !self.recovery {
                self.t1 = None;
                if !self.peer_busy {
                    self.t3 = Some(self.cfg.t3_ms);
                }
            }
        } else if acked > 0 {
            self.t1 = Some(self.t1v());
        }
        true
    }

    /// Drop selectively-resent frames that have now been acknowledged.
    fn prune_resend(&mut self) {
        let mut w = 0;
        for r in 0..self.resend_n {
            let seq = self.resend[r];
            if sub(seq, self.va, self.mask()) < self.outstanding() {
                self.resend[w] = seq;
                w += 1;
            }
        }
        self.resend_n = w;
    }

    fn matches_us(&self, f: &Frame) -> bool {
        f.dst.call == self.local.call
            && f.dst.ssid == self.local.ssid
            // Every digipeater in the path has repeated it.
            && f.digis[..f.n_digis].iter().all(|d| d.flag)
    }

    // ---- frames in -------------------------------------------------------

    /// A received frame (FCS removed). Frames not for us are ignored.
    pub fn rx_frame(&mut self, bytes: &[u8]) {
        let Some(f) = Frame::decode(bytes) else {
            return;
        };
        if !self.matches_us(&f) {
            return;
        }
        let is_cmd = f.cmd_resp() != Some(CmdResp::Response);
        let u_pf = f.control & 0x10 != 0;
        let from_peer = f.src.call == self.peer.call && f.src.ssid == self.peer.ssid;

        // Connection management (U frames) first.
        match f.control & !0x10 {
            0x2F => return self.on_sabm(&f, u_pf, false), // SABM
            0x6F => return self.on_sabm(&f, u_pf, true),  // SABME
            0x43 => return self.on_disc(&f, u_pf, from_peer), // DISC
            0x63 | 0x0F => return self.on_ua_dm(f.control & !0x10 == 0x63, u_pf, from_peer), // UA, DM
            0x87 => return self.on_frmr(from_peer, f.info.first().copied()),                 // FRMR
            _ => {}
        }
        if !from_peer || self.state == State::Disconnected {
            // A poll from a station we are not linked to: say DM.
            if is_cmd && u_pf && f.control & 0xEF != 0x03 {
                self.refuse(&f, true);
            }
            return;
        }
        if self.state != State::Connected {
            return;
        }
        // I and S frames: with modulo 128 the control field is two bytes, of
        // which the decoder gave us the second as the PID (I frames) or as
        // the first information byte (S frames).
        let u_frame = f.control & 3 == 3;
        let (pf, nr, info): (bool, u8, &[u8]) = if u_frame {
            (u_pf, 0, f.info)
        } else if self.ext {
            if f.control & 1 == 0 {
                // I: control, control 2 (in `pid`), PID (first info byte).
                let (Some(c2), Some((_, data))) = (f.pid, f.info.split_first()) else {
                    return;
                };
                (c2 & 1 != 0, c2 >> 1, data)
            } else {
                let Some((&c2, rest)) = f.info.split_first() else {
                    return;
                };
                (c2 & 1 != 0, c2 >> 1, rest)
            }
        } else {
            (u_pf, (f.control >> 5) & 7, f.info)
        };
        if self.in_reject {
            // Frame-reject condition: say so again, take nothing in.
            if !u_frame {
                self.queue(Kind::Frmr, false, pf);
            }
            return;
        }
        if f.control & 1 == 0 {
            if info.len() > MAX_PACLEN {
                self.reject(&f, pf, REJ_Y);
            } else {
                let ns = if self.ext {
                    (f.control >> 1) & 0x7F
                } else {
                    (f.control >> 1) & 7
                };
                self.on_i(&f, ns, nr, pf, info);
            }
        } else if f.control & 3 == 1 {
            let srej = (f.control >> 2) & 3 == 3;
            if !info.is_empty() {
                self.reject(&f, pf, REJ_X);
            } else if srej && !self.srej_ok {
                self.reject(&f, pf, REJ_W); // SREJ: not negotiated on this link
            } else {
                self.on_s(&f, is_cmd, pf, nr);
            }
        } else {
            // U frames. The connection ones were handled above; UI and TEST
            // are not for this layer; XID is version 2.2 parameter
            // negotiation (only when turned on); anything else is undefined.
            match f.control & !0x10 {
                0x03 | 0xE3 => {}
                xid::XID_CONTROL => {
                    if self.cfg.xid {
                        self.on_xid(&f, is_cmd, u_pf);
                    }
                }
                _ => self.reject(&f, pf, REJ_W),
            }
        }
    }

    /// Answer a frame we cannot accept with FRMR and enter the frame-reject
    /// condition. `why` is the W, X, Y, Z flag bits.
    fn reject(&mut self, f: &Frame, pf: bool, why: u8) {
        let cmd = f.cmd_resp() != Some(CmdResp::Response);
        if self.ext {
            // Modulo 128: the rejected control field is two bytes (the second
            // as the decoder gave it: the PID of an I frame, the first
            // information byte of an S frame), then V(S) and C/R, V(R), flags.
            let c2 = if f.control & 1 == 0 {
                f.pid.unwrap_or(0)
            } else if f.control & 3 == 1 {
                f.info.first().copied().unwrap_or(0)
            } else {
                0
            };
            self.frmr = [f.control, c2, (self.vs << 1) | cmd as u8, self.vr << 1, why];
            self.frmr_len = 5;
        } else {
            self.frmr = [
                f.control,
                (self.vr << 5) | if cmd { 0x10 } else { 0 } | (self.vs << 1),
                why,
                0,
                0,
            ];
            self.frmr_len = 3;
        }
        self.in_reject = true;
        self.queue(Kind::Frmr, false, pf);
    }

    /// The peer rejected a frame of ours. `rejected` is the control byte it
    /// names (the first FRMR information byte), used to tell an XID refusal
    /// apart: a station that does not understand XID answers it with FRMR, so
    /// that is a safe fall-back (keep the defaults), not a link error.
    fn on_frmr(&mut self, from_peer: bool, rejected: Option<u8>) {
        if !from_peer {
            return;
        }
        if self.xid_pending && rejected.map(|c| c & !0x10) == Some(xid::XID_CONTROL) {
            // The peer cannot do XID: the configured defaults stand.
            self.xid_pending = false;
            self.xid_done = true;
            self.xid_t = None;
            return;
        }
        if self.state == State::Connecting && self.trying_ext {
            // A version 2.0 station does not know SABME: ask the old way.
            self.fall_back();
            return;
        }
        if self.state != State::Connected {
            return;
        }
        self.reset();
        self.state = State::Connecting;
        self.rc = 0;
        self.trying_ext = self.ext; // a reset keeps what was agreed
        let kind = if self.trying_ext {
            Kind::Sabme
        } else {
            Kind::Sabm
        };
        self.queue(kind, true, true);
        self.t1 = Some(self.t1v());
    }

    /// SABME was not understood: call again with SABM.
    fn fall_back(&mut self) {
        self.trying_ext = false;
        self.ext = false;
        self.ctl_n = 0;
        self.rc = 0;
        self.queue(Kind::Sabm, true, true);
        self.t1 = Some(self.t1v());
    }

    // ---- XID parameter negotiation (version 2.2) -------------------------

    /// The parameters we offer: what we are willing to receive, our T1 and
    /// N2, whether we do SREJ, and our modulo (already fixed by SABM/SABME).
    fn our_xid(&self) -> xid::XidParams {
        xid::XidParams {
            srej: self.cfg.srej,
            rej: true,
            modulo128: self.ext,
            rx_window: self.cfg.window,
            rx_paclen: self.cfg.paclen,
            t1_ms: self.cfg.t1_ms,
            n2: self.cfg.n2,
        }
    }

    /// Adopt the negotiated working parameters. Modulo is not touched here;
    /// it was set by SABM/SABME.
    fn apply_xid(&mut self, peer: &xid::XidParams) {
        let neg = xid::negotiate(&self.our_xid(), peer);
        self.srej_ok = neg.srej;
        self.eff_window = neg.tx_window.max(1);
        self.eff_paclen = neg.tx_paclen.max(1);
        self.eff_t1 = neg.t1_ms.max(1);
        self.eff_n2 = neg.n2;
    }

    /// Once connected as the caller, start the XID exchange if it is on.
    fn maybe_start_xid(&mut self) {
        if self.cfg.xid && !self.xid_done {
            self.xid_pending = true;
            self.xid_rc = 0;
            self.queue(Kind::Xid, true, true);
            self.xid_t = Some(self.t1v());
        } else {
            self.xid_done = true;
        }
    }

    /// An XID frame arrived (only when `cfg.xid`): negotiate, and answer a
    /// command with a response.
    fn on_xid(&mut self, f: &Frame, is_cmd: bool, pf: bool) {
        let Some(peer) = xid::XidParams::decode(f.info) else {
            return;
        };
        self.apply_xid(&peer);
        if is_cmd {
            self.queue(Kind::Xid, false, pf); // response, F = received P
        } else {
            self.xid_pending = false;
            self.xid_done = true;
            self.xid_t = None;
        }
    }

    /// The XID command went unanswered: retry up to N2, then give up (the
    /// defaults stand; the link is fine).
    fn xid_timeout(&mut self) {
        if !self.xid_pending {
            return;
        }
        self.xid_rc += 1;
        if self.xid_rc > self.n2v() {
            self.xid_pending = false;
            self.xid_done = true;
        } else {
            self.queue(Kind::Xid, true, true);
            self.xid_t = Some(self.t1v());
        }
    }

    /// Point replies at the sender of `f` (before it is our peer).
    fn reply_to(&mut self, f: &Frame) {
        self.peer = f.src;
        self.peer.flag = false;
        self.n_digis = f.n_digis;
        for i in 0..f.n_digis {
            // Reverse the path; the replies have not yet been repeated.
            self.digis[i] = f.digis[f.n_digis - 1 - i];
            self.digis[i].flag = false;
        }
    }

    fn on_sabm(&mut self, f: &Frame, pf: bool, ext: bool) {
        // SABME is only for a link that has modulo 128 switched on.
        if ext && !self.cfg.extended {
            self.refuse(f, pf);
            return;
        }
        match self.state {
            State::Disconnected if self.listening => {
                self.reset();
                self.reply_to(f);
                self.ext = ext;
                self.trying_ext = false;
                self.state = State::Connected;
                self.t3 = Some(self.cfg.t3_ms);
                self.queue(Kind::Ua, false, pf);
                self.event(Event::Connected { incoming: true });
            }
            State::Connected if f.src.call == self.peer.call && f.src.ssid == self.peer.ssid => {
                // The other side restarts the link: begin again.
                self.reset();
                self.ext = ext;
                self.state = State::Connected;
                self.t3 = Some(self.cfg.t3_ms);
                self.queue(Kind::Ua, false, pf);
                self.event(Event::Connected { incoming: true });
            }
            _ => {
                // Not listening, or busy with someone else: refuse. The
                // reply goes straight back, so build it without touching
                // the current link.
                self.refuse(f, pf);
            }
        }
    }

    /// Answer `f`'s sender with DM, leaving the current link alone.
    fn refuse(&mut self, f: &Frame, pf: bool) {
        let mut buf = [0u8; 96];
        let mut path = [Addr::default(); MAX_DIGIS];
        for (i, p) in path.iter_mut().take(f.n_digis).enumerate() {
            *p = f.digis[f.n_digis - 1 - i];
            p.flag = false;
        }
        let mut src = self.local;
        src.flag = false;
        let mut dst = f.src;
        dst.flag = false;
        let fields = Fields {
            dst: &dst,
            src: &src,
            digis: &path[..f.n_digis],
            cr: CmdResp::Response,
            control: 0x0F | if pf { 0x10 } else { 0 },
            pid: None,
            info: &[],
        };
        if let Some(n) = encode_frame(&fields, &mut buf) {
            self.stash_refusal(&buf[..n]);
        }
    }

    fn on_disc(&mut self, f: &Frame, pf: bool, from_peer: bool) {
        if self.state != State::Disconnected && from_peer {
            let reason = if self.state == State::Disconnecting {
                Reason::Local
            } else {
                Reason::Remote
            };
            self.finish(reason); // clears the queue, keeps the peer
            self.queue(Kind::Ua, false, pf);
        } else {
            self.refuse(f, pf);
        }
    }

    fn on_ua_dm(&mut self, is_ua: bool, pf: bool, from_peer: bool) {
        if !from_peer {
            return;
        }
        match (self.state, is_ua) {
            (State::Connecting, true) if pf => {
                self.ext = self.trying_ext;
                self.trying_ext = false;
                self.state = State::Connected;
                self.rc = 0;
                self.t1 = None;
                self.t3 = Some(self.cfg.t3_ms);
                self.event(Event::Connected { incoming: false });
                self.maybe_start_xid(); // the caller negotiates parameters
            }
            (State::Connecting, false) if self.trying_ext => self.fall_back(),
            (State::Connecting, false) => self.finish(Reason::Refused),
            (State::Disconnecting, _) => self.finish(Reason::Local),
            (State::Connected, false) => self.finish(Reason::Remote), // DM: it is gone
            _ => {}
        }
    }

    fn stash_refusal(&mut self, b: &[u8]) {
        self.refusal[..b.len()].copy_from_slice(b);
        self.refusal_len = b.len();
    }

    fn rx_space(&self) -> usize {
        RXQ - self.rx_len
    }

    fn on_i(&mut self, f: &Frame, ns: u8, nr: u8, pf: bool, info: &[u8]) {
        if !self.ack(nr) {
            self.reject(f, pf, REJ_Z);
            return;
        }
        self.peer_busy = false; // it is sending, so it can hear us
        if self.srej_ok {
            self.on_i_srej(ns, pf, info);
            return;
        }
        if ns == self.vr {
            if self.own_busy || info.len() > self.rx_space() {
                // No room: refuse it, the sender will try again.
                self.own_busy = true;
                self.queue(Kind::Rnr, false, pf);
                return;
            }
            for &b in info {
                self.rxq[(self.rx_head + self.rx_len) % RXQ] = b;
                self.rx_len += 1;
            }
            self.vr = (self.vr + 1) & self.mask();
            self.reject_sent = false;
            if pf {
                self.queue(Kind::Rr, false, true);
                self.ack_pending = false;
            } else {
                self.ack_pending = true;
            }
        } else if !self.reject_sent {
            self.reject_sent = true;
            self.queue(Kind::Rej, false, pf);
        } else if pf {
            self.queue(Kind::Rr, false, true);
        }
    }

    /// Put `info` on the receive queue (no room check; caller has made sure).
    fn deliver(&mut self, info: &[u8]) {
        for &b in info {
            self.rxq[(self.rx_head + self.rx_len) % RXQ] = b;
            self.rx_len += 1;
        }
    }

    /// Selective-reject receive: hold frames that arrive out of order and ask
    /// only for the ones actually missing.
    ///
    /// The reorder store is indexed by offset from V(R): `oos[i]` holds the
    /// frame `V(R) + i` (slot 0 is the next expected, only ever filled by the
    /// shift when a gap closes). Every advance of V(R) shifts the store down
    /// by one, so the index always means the current offset.
    fn on_i_srej(&mut self, ns: u8, pf: bool, info: &[u8]) {
        let mask = self.mask();
        let off = sub(ns, self.vr, mask) as usize;
        if off == 0 {
            // In sequence. Deliver it, then any held frames the gap uncovers.
            if self.own_busy || info.len() > self.rx_space() {
                self.own_busy = true;
                self.queue(Kind::Rnr, false, pf);
                return;
            }
            self.deliver(info);
            self.advance_vr();
            self.drain_oos();
            if pf {
                self.queue(Kind::Rr, false, true);
                self.ack_pending = false;
            } else {
                self.ack_pending = true;
            }
        } else if off < SREJ_HELD && off < self.window_lim() as usize {
            // A frame within the window but ahead of the gap: hold it and ask
            // for every frame still missing between V(R) and it.
            if !self.oos_have[off] && info.len() <= MAX_PACLEN {
                self.oos[off][..info.len()].copy_from_slice(info);
                self.oos_len[off] = info.len() as u16;
                self.oos_have[off] = true;
            }
            for g in 0..off {
                if !self.oos_have[g] && !self.srej_asked[g] {
                    self.queue_srej((self.vr + g as u8) & mask);
                    self.srej_asked[g] = true;
                }
            }
        } else if pf {
            // Out of range, or an old duplicate: just reaffirm where we are.
            self.queue(Kind::Rr, false, true);
        }
    }

    /// Advance V(R) by one and shift the reorder store down to match.
    fn advance_vr(&mut self) {
        self.vr = (self.vr + 1) & self.mask();
        for i in 0..SREJ_HELD - 1 {
            self.oos_have[i] = self.oos_have[i + 1];
            self.oos_len[i] = self.oos_len[i + 1];
            self.srej_asked[i] = self.srej_asked[i + 1];
            self.oos[i] = self.oos[i + 1];
        }
        let last = SREJ_HELD - 1;
        self.oos_have[last] = false;
        self.oos_len[last] = 0;
        self.srej_asked[last] = false;
    }

    /// Deliver held frames now that the gap has closed (slot 0 is the next
    /// expected after a shift), advancing V(R) as each goes out.
    fn drain_oos(&mut self) {
        while self.oos_have[0] {
            let len = self.oos_len[0] as usize;
            if len > self.rx_space() {
                // No room yet: hold it, tell the sender to wait.
                self.own_busy = true;
                self.queue(Kind::Rnr, false, false);
                return;
            }
            for i in 0..len {
                self.rxq[(self.rx_head + self.rx_len) % RXQ] = self.oos[0][i];
                self.rx_len += 1;
            }
            self.advance_vr();
        }
    }

    fn on_s(&mut self, f: &Frame, is_cmd: bool, pf: bool, nr: u8) {
        let kind = (f.control >> 2) & 3;
        if kind == 3 && self.srej_ok {
            // Selective reject: resend only the named frame.
            return self.on_srej(f, pf, nr);
        }
        if !self.ack(nr) {
            self.reject(f, pf, REJ_Z);
            return;
        }
        match kind {
            0 => self.peer_busy = false,
            1 => {
                self.peer_busy = true;
                self.t3 = None;
                if self.t1.is_none() {
                    self.t1 = Some(self.t1v()); // keep asking until it is ready
                }
            }
            _ => {
                self.peer_busy = false;
                self.nxt = self.va; // REJ: go back and send them again
            }
        }
        if is_cmd && pf {
            self.queue(Kind::Rr, false, true);
        } else if !is_cmd && pf && self.recovery {
            self.recovery = false;
            self.rc = 0;
            if self.outstanding() > 0 {
                self.nxt = self.va; // whatever is still unacknowledged goes again
                self.t1 = Some(self.t1v());
            } else if self.peer_busy {
                self.t1 = Some(self.t1v());
            } else {
                self.t1 = None;
                self.t3 = Some(self.cfg.t3_ms);
            }
        }
    }

    /// A selective reject from the peer: with the F bit, it also acknowledges
    /// everything below N(R); either way, resend only frame N(R).
    fn on_srej(&mut self, f: &Frame, pf: bool, nr: u8) {
        self.peer_busy = false;
        if pf && !self.ack(nr) {
            self.reject(f, pf, REJ_Z);
            return;
        }
        let off = sub(nr, self.va, self.mask());
        if off < self.outstanding() {
            self.push_resend(nr);
            if self.t1.is_none() {
                self.t1 = Some(self.t1v());
            }
        } else if !pf {
            // N(R) is not outstanding and the F bit implied no acknowledgement.
            self.reject(f, pf, REJ_Z);
        }
    }

    // ---- time ------------------------------------------------------------

    /// `dt_ms` of time has passed.
    pub fn tick(&mut self, dt_ms: u32) {
        if let Some(t) = self.t3 {
            if t <= dt_ms {
                self.t3 = None;
                if self.state == State::Connected && self.t1.is_none() {
                    self.poll();
                }
            } else {
                self.t3 = Some(t - dt_ms);
            }
        }
        if let Some(t) = self.t1 {
            if t <= dt_ms {
                self.t1 = None;
                self.t1_expired();
            } else {
                self.t1 = Some(t - dt_ms);
            }
        }
        if let Some(t) = self.xid_t {
            if t <= dt_ms {
                self.xid_t = None;
                self.xid_timeout();
            } else {
                self.xid_t = Some(t - dt_ms);
            }
        }
    }

    fn poll(&mut self) {
        self.recovery = true;
        self.queue(Kind::Rr, true, true);
        self.t1 = Some(self.t1v());
    }

    fn t1_expired(&mut self) {
        self.rc += 1;
        if self.rc > self.n2v() {
            self.finish(Reason::Timeout);
            return;
        }
        match self.state {
            State::Connecting => {
                self.queue(
                    if self.trying_ext {
                        Kind::Sabme
                    } else {
                        Kind::Sabm
                    },
                    true,
                    true,
                );
                self.t1 = Some(self.t1v());
            }
            State::Disconnecting => {
                self.queue(Kind::Disc, true, true);
                self.t1 = Some(self.t1v());
            }
            State::Connected => self.poll(),
            State::Disconnected => {}
        }
    }

    // ---- frames out ------------------------------------------------------

    /// True if [`poll_tx`](Self::poll_tx) has a frame.
    pub fn has_tx(&self) -> bool {
        self.refusal_len > 0
            || self.ctl_n > 0
            || self.ack_pending
            || self.resend_pending()
            || self.next_i().is_some()
    }

    /// The next I frame to send: its sequence number, if there is one.
    fn next_i(&self) -> Option<u8> {
        if self.state != State::Connected || self.peer_busy || self.recovery {
            return None;
        }
        if self.nxt != self.vs {
            return Some(self.nxt);
        }
        if self.outstanding() < self.window_lim() && self.tx_len > 0 {
            return Some(self.vs);
        }
        None
    }

    /// True if a selectively-rejected frame is waiting to be resent.
    fn resend_pending(&self) -> bool {
        self.resend_n > 0 && self.state == State::Connected && !self.peer_busy
    }

    /// The next frame a peer's SREJ asked for (dropping any since acked).
    fn next_resend(&mut self) -> Option<u8> {
        if self.state != State::Connected || self.peer_busy {
            return None;
        }
        while self.resend_n > 0 {
            let seq = self.resend[0];
            self.resend.copy_within(1.., 0);
            self.resend_n -= 1;
            if sub(seq, self.va, self.mask()) < self.outstanding() {
                return Some(seq); // still outstanding
            }
        }
        None
    }

    /// Note a frame the peer wants resent (ignoring repeats and anything not
    /// outstanding).
    fn push_resend(&mut self, nr: u8) {
        if sub(nr, self.va, self.mask()) >= self.outstanding() {
            return;
        }
        if self.resend[..self.resend_n].contains(&nr) {
            return;
        }
        if self.resend_n < self.resend.len() {
            self.resend[self.resend_n] = nr;
            self.resend_n += 1;
        }
    }

    /// The next frame to send, built into `out`; its length. None when
    /// there is nothing to send (call again after each transmission).
    pub fn poll_tx(&mut self, out: &mut [u8]) -> Option<usize> {
        if self.refusal_len > 0 {
            let n = self.refusal_len;
            if n > out.len() {
                return None;
            }
            out[..n].copy_from_slice(&self.refusal[..n]);
            self.refusal_len = 0;
            return Some(n);
        }
        if self.ctl_n > 0 {
            let c = self.ctl[0];
            self.ctl.copy_within(1.., 0);
            self.ctl_n -= 1;
            return self.build_ctl(c, out);
        }
        // A frame a peer's SREJ asked for goes out before any new one.
        if let Some(seq) = self.next_resend() {
            return self.build_i_at(seq, false, out);
        }
        if let Some(seq) = self.next_i() {
            return self.build_i_at(seq, true, out);
        }
        if self.ack_pending {
            self.ack_pending = false;
            return self.build_ctl(
                Ctl {
                    kind: Kind::Rr,
                    cmd: false,
                    pf: false,
                    nr: 0,
                },
                out,
            );
        }
        None
    }

    fn path(&self) -> &[Addr] {
        &self.digis[..self.n_digis]
    }

    fn build_ctl(&mut self, c: Ctl, out: &mut [u8]) -> Option<usize> {
        let pf = if c.pf { 0x10 } else { 0 };
        let busy = self.own_busy;
        let frmr = self.frmr;
        let frmr_len = self.frmr_len;
        // RR/RNR/REJ carry V(R); an SREJ carries the frame it wants resent.
        let nr = if c.kind == Kind::Srej { c.nr } else { self.vr };
        // Modulo 128: an S frame's second control byte rides as information.
        let c2 = [(nr << 1) | c.pf as u8];
        let kind_bits = match c.kind {
            Kind::Rr if busy => Some(0x05),
            Kind::Rr => Some(0x01),
            Kind::Rnr => Some(0x05),
            Kind::Rej => Some(0x09),
            Kind::Srej => Some(0x0D),
            _ => None,
        };
        // An XID carries its parameter field, built here.
        let mut xid_buf = [0u8; xid::XID_MAX];
        let mut xid_len = 0usize;
        if c.kind == Kind::Xid {
            xid_len = self.our_xid().encode(&mut xid_buf).unwrap_or(0);
        }
        let control = match (kind_bits, c.kind) {
            (Some(b), _) if self.ext => b,
            (Some(b), _) => b | pf | (nr << 5),
            (None, Kind::Sabm) => 0x2F | pf,
            (None, Kind::Sabme) => 0x6F | pf,
            (None, Kind::Disc) => 0x43 | pf,
            (None, Kind::Ua) => 0x63 | pf,
            (None, Kind::Xid) => xid::XID_CONTROL | pf,
            (None, _) => 0x87 | pf, // FRMR
        };
        // An SREJ (P = 0) does not acknowledge, so it leaves a pending RR be.
        if kind_bits.is_some() && c.kind != Kind::Srej {
            self.ack_pending = false; // this carries N(R)
        }
        let mut src = self.local;
        src.flag = false;
        let mut dst = self.peer;
        dst.flag = false;
        let info: &[u8] = if c.kind == Kind::Frmr {
            &frmr[..frmr_len]
        } else if c.kind == Kind::Xid {
            &xid_buf[..xid_len]
        } else if kind_bits.is_some() && self.ext {
            &c2
        } else {
            &[]
        };
        let fields = Fields {
            dst: &dst,
            src: &src,
            digis: self.path(),
            cr: if c.cmd {
                CmdResp::Command
            } else {
                CmdResp::Response
            },
            control,
            pid: None,
            info,
        };
        encode_frame(&fields, out)
    }

    /// Build the I frame for sequence `seq`. `advance_nxt` moves the
    /// send pointer past it (a normal send or go-back-N); a selective resend
    /// leaves it, so the normal flow is not disturbed.
    fn build_i_at(&mut self, seq: u8, advance_nxt: bool, out: &mut [u8]) -> Option<usize> {
        let mask = self.mask();
        let slot = (seq & 7) as usize; // at most 7 are ever outstanding
        if seq == self.vs {
            // A new frame: take its bytes from the queue.
            let n = self.tx_len.min(self.paclen_lim());
            for i in 0..n {
                self.win[slot][i] = self.txq[(self.tx_head + i) % TXQ];
            }
            self.tx_head = (self.tx_head + n) % TXQ;
            self.tx_len -= n;
            self.win_len[slot] = n as u16;
            self.vs = (self.vs + 1) & mask;
        }
        let len = self.win_len[slot] as usize;
        let mut src = self.local;
        src.flag = false;
        let mut dst = self.peer;
        dst.flag = false;
        let n = if self.ext {
            // Control byte 1 is N(S); byte 2 (N(R), P) rides where the PID
            // goes, and the PID leads the information.
            let mut body = [0u8; MAX_PACLEN + 1];
            body[0] = PID_NONE;
            body[1..=len].copy_from_slice(&self.win[slot][..len]);
            let fields = Fields {
                dst: &dst,
                src: &src,
                digis: self.path(),
                cr: CmdResp::Command,
                control: (seq & 0x7F) << 1,
                pid: Some(self.vr << 1),
                info: &body[..=len],
            };
            encode_frame(&fields, out)?
        } else {
            let fields = Fields {
                dst: &dst,
                src: &src,
                digis: self.path(),
                cr: CmdResp::Command,
                control: ((seq & 7) << 1) | (self.vr << 5),
                pid: Some(PID_NONE),
                info: &self.win[slot][..len],
            };
            encode_frame(&fields, out)?
        };
        if advance_nxt {
            self.nxt = (seq + 1) & mask;
        }
        self.ack_pending = false; // N(R) went with it
        self.t3 = None;
        if self.t1.is_none() {
            self.t1 = Some(self.t1v());
        }
        Some(n)
    }
}
