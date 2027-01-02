//! The B2F forwarding session as a state machine. Feed it the bytes the
//! link received ([`Session::on_rx`]), take the bytes it wants sent
//! ([`Session::poll_tx`]), call [`Session::tick`] now and then, and read
//! its [`Event`]s. It does not know what the link is: the firmware moves
//! bytes between it and `ardop::arq::Arq::send`/`read` or
//! `ax25link::Link::send`/`read`, and connects and disconnects the link
//! itself (after [`State::Done`] or [`State::Failed`], once the last bytes
//! are out).
//!
//! The client's side (we called a gateway):
//!
//! ```text
//! gateway: [WL2K-5.0-B2FWIHJM$]      its SID: must offer B2F
//!          ;PQ: 23753528             secure-login challenge (optional)
//!          CMS>                      prompt: the handshake is over
//! us:      ;FW: N0CALL               whose mail we collect
//!          [ShackBox-0.1-B2FHM$]     our SID
//!          ;PR: 72768415             login answer (when challenged)
//!          ; GATEWAY DE N0CALL (FN31)
//!          FC EM <mid> <size> <csize> 0   up to five proposals,
//!          F> 3A                          their checksum (or FF: none)
//! gateway: FS +-=                    accept, already have, later (!n: from byte n)
//! us:      <SOH> len title NUL offset NUL, <STX> n data..., <EOT> checksum
//!          for each accepted message
//! gateway: its proposals, F> and our FS, its data; or FF; or FQ
//! ...the turns alternate until one side, with nothing to send, answers
//! the other's FF with FQ.
//! ```
//!
//! The same machine plays the gateway (or the called station of a
//! peer-to-peer session) with [`Role::Gateway`]: it sends its SID, an
//! optional challenge and a prompt, checks the caller's `;PR` and takes
//! the first turn as receiver.
//!
//! Failures end the session with [`State::Failed`]: no answer within the
//! timeout while the link is idle, a lost link, a remote `***` error line,
//! a bad proposal checksum, a message failing its block checksum, length
//! or CRC, a store error, or anything else outside the protocol. A message
//! cut off by a lost link keeps its bytes in the store, so the next
//! session can ask for the rest (`!offset`).

use crate::message::MID_LEN;
use crate::proto::{self, Cursor, PropSum, Proposal, MAX_PROPS};
use crate::secure;
use crate::store::{Answer, Delivery, OutInfo, Store};
use crate::zero::{self, Secret};

/// Longest protocol line kept (longer ones are an error).
pub const LINE_MAX: usize = 256;
/// Longest account password the session borrows from the store.
pub const PASSWORD_MAX: usize = 64;
const TXQ: usize = 1024;
const EVQ: usize = 16;
/// MIDs deferred this session (not proposed again until the next one).
const DEFERRED_MAX: usize = 16;
const ERR_TEXT: usize = 80;
const CALL_MAX: usize = 16;

const SOH: u8 = 0x01;
const STX: u8 = 0x02;
const EOT: u8 = 0x04;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Role {
    /// We called a gateway (or a peer): we answer its handshake and send
    /// first.
    Client,
    /// We were called: we send the handshake and receive first.
    Gateway,
}

#[derive(Clone, Copy, Debug)]
pub struct Config {
    pub role: Role,
    /// Our call sign (the account), e.g. `N0CALL` or `N0CALL-7`.
    pub mycall: [u8; CALL_MAX],
    pub mycall_len: u8,
    /// The station called (only used in the `; X DE Y` line).
    pub target: [u8; CALL_MAX],
    pub target_len: u8,
    /// Our grid locator for the `; X DE Y (grid)` line (may be empty).
    pub locator: [u8; 8],
    pub locator_len: u8,
    /// Gateway role: challenge to send in `;PQ:` (empty: no secure login).
    /// Must differ every session; eight digits, as the CMS sends.
    pub challenge: [u8; 8],
    pub challenge_len: u8,
    /// Data bytes per STX block, 1..=250 (wl2k-go: 125, so a block fits
    /// an AX.25 packet of 128).
    pub block: u8,
    /// Give up after this long with nothing heard while the link has
    /// nothing left to send (ms).
    pub timeout_ms: u32,
}

impl Config {
    pub fn new(role: Role, mycall: &[u8]) -> Config {
        let mut c = Config {
            role,
            mycall: [0; CALL_MAX],
            mycall_len: 0,
            target: [0; CALL_MAX],
            target_len: 0,
            locator: [0; 8],
            locator_len: 0,
            challenge: [0; 8],
            challenge_len: 0,
            block: 125,
            timeout_ms: 300_000,
        };
        c.mycall_len = copy_into(&mut c.mycall, mycall);
        c
    }

    pub fn set_target(&mut self, t: &[u8]) {
        self.target_len = copy_into(&mut self.target, t);
    }

    pub fn set_locator(&mut self, l: &[u8]) {
        self.locator_len = copy_into(&mut self.locator, l);
    }

    pub fn set_challenge(&mut self, c: &[u8]) {
        self.challenge_len = copy_into(&mut self.challenge, c);
    }

    fn mycall(&self) -> &[u8] {
        self.mycall.get(..self.mycall_len as usize).unwrap_or(&[])
    }

    fn target(&self) -> &[u8] {
        self.target.get(..self.target_len as usize).unwrap_or(&[])
    }

    fn locator(&self) -> &[u8] {
        self.locator.get(..self.locator_len as usize).unwrap_or(&[])
    }

    fn challenge(&self) -> &[u8] {
        self.challenge
            .get(..self.challenge_len as usize)
            .unwrap_or(&[])
    }
}

fn copy_into(dst: &mut [u8], src: &[u8]) -> u8 {
    let n = src.len().min(dst.len());
    if let (Some(d), Some(s)) = (dst.get_mut(..n), src.get(..n)) {
        d.copy_from_slice(s);
    }
    n as u8
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Nothing heard for the timeout.
    Timeout,
    /// The link went down.
    LinkLost,
    /// The other side does not offer B2F in its SID (or sent none).
    NoB2f,
    /// Secure login refused (by the gateway, or, as gateway, the caller's
    /// answer was wrong or missing).
    LoginFailed,
    /// Challenged but the store lent no password.
    NoPassword,
    /// The other side sent a `***` error line (see [`Session::error_text`]).
    Remote,
    /// The proposal block's checksum is wrong.
    ProposalChecksum,
    /// A received message failed its block checksum, length or CRC.
    BadData,
    /// The store failed to read or write.
    Store,
    /// Something outside the protocol.
    Protocol,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum State {
    /// Not started.
    Idle,
    /// Exchanging SIDs and the login.
    Handshake,
    /// Our turn: proposals sent, waiting for the answer.
    WaitAnswer,
    /// Sending accepted messages.
    Sending,
    /// Their turn: waiting for proposals, FF or FQ.
    WaitProposals,
    /// Receiving accepted messages.
    Receiving,
    /// Finished normally: disconnect the link when the bytes are out.
    Done,
    /// Finished with an error: disconnect.
    Failed(Error),
}

/// A message ID inside an event.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Mid {
    pub id: [u8; MID_LEN],
    pub len: u8,
}

impl Mid {
    fn new(s: &[u8]) -> Mid {
        let mut m = Mid {
            id: [0; MID_LEN],
            len: 0,
        };
        m.len = copy_into(&mut m.id, s);
        m
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.id.get(..self.len as usize).unwrap_or(&[])
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// Handshake complete (logged in, as client).
    LoggedIn,
    /// The other side has our message.
    Sent(Mid),
    /// The other side already had it.
    AlreadyHad(Mid),
    /// The other side wants it later.
    Deferred(Mid),
    /// A message arrived complete and checked.
    Received(Mid),
    /// A message arrived damaged and was thrown away.
    ReceiveFailed(Mid),
    /// Session over (see [`State::Done`] / [`State::Failed`]).
    Done,
    Failed(Error),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Rx {
    /// Waiting for SOH (or `*` of an error line).
    Soh,
    HeadLen,
    /// Header bytes left (title NUL offset NUL).
    Head(u8),
    /// STX or EOT.
    Block,
    BlockLen,
    Data(u16),
    Sum,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Tx {
    Header,
    Data,
    Eot,
}

#[derive(Clone, Copy)]
struct Slot {
    p: Proposal,
    answer: Answer,
    title: [u8; 80],
    title_len: u8,
}

const EMPTY_SLOT: Slot = Slot {
    p: Proposal {
        code: b'C',
        mid: [0; MID_LEN],
        mid_len: 0,
        size: 0,
        csize: 0,
    },
    answer: Answer::Defer,
    title: [0; 80],
    title_len: 0,
};

pub struct Session {
    cfg: Config,
    state: State,
    line: [u8; LINE_MAX],
    line_len: usize,
    line_long: bool,
    txq: [u8; TXQ],
    tx_head: usize,
    tx_len: usize,
    ev: [Event; EVQ],
    ev_head: usize,
    ev_len: usize,
    last_ms: u64,
    now_ms: u64,
    /// The other side said FF in its last turn.
    remote_empty: bool,
    // handshake
    sid_ok: bool,
    challenge: [u8; 16],
    challenge_len: u8,
    pr: [u8; 8],
    pr_seen: bool,
    remote_call: [u8; CALL_MAX],
    remote_call_len: u8,
    // proposal block (either direction)
    slots: [Slot; MAX_PROPS],
    nslots: usize,
    /// Proposals collected so far in the other side's block.
    nslots_in: usize,
    sum: PropSum,
    /// Slot being sent or received.
    cur: usize,
    // receive
    rx: Rx,
    head: [u8; 255],
    head_got: usize,
    head_len: usize,
    blk_sum: u8,
    pos: u32,
    crc: crate::crc::Crc16,
    hdr6: [u8; 6],
    // send
    tx: Tx,
    tx_pos: u32,
    tx_sum: u8,
    /// Sent this turn, confirmed when the other side takes its turn.
    unconfirmed: [bool; MAX_PROPS],
    deferred: [Mid; DEFERRED_MAX],
    ndeferred: usize,
    err_text: [u8; ERR_TEXT],
    err_len: usize,
    /// The gateway's `***` line from before the login, kept in `err_text`:
    /// why, if the session ends there.
    notice: bool,
}

impl Session {
    pub const fn new(cfg: Config) -> Session {
        Session {
            cfg,
            state: State::Idle,
            line: [0; LINE_MAX],
            line_len: 0,
            line_long: false,
            txq: [0; TXQ],
            tx_head: 0,
            tx_len: 0,
            ev: [Event::Done; EVQ],
            ev_head: 0,
            ev_len: 0,
            last_ms: 0,
            now_ms: 0,
            remote_empty: false,
            sid_ok: false,
            challenge: [0; 16],
            challenge_len: 0,
            pr: [0; 8],
            pr_seen: false,
            remote_call: [0; CALL_MAX],
            remote_call_len: 0,
            slots: [EMPTY_SLOT; MAX_PROPS],
            nslots: 0,
            nslots_in: 0,
            sum: PropSum::new(),
            cur: 0,
            rx: Rx::Soh,
            head: [0; 255],
            head_got: 0,
            head_len: 0,
            blk_sum: 0,
            pos: 0,
            crc: crate::crc::Crc16(0),
            hdr6: [0; 6],
            tx: Tx::Header,
            tx_pos: 0,
            tx_sum: 0,
            unconfirmed: [false; MAX_PROPS],
            deferred: [Mid {
                id: [0; MID_LEN],
                len: 0,
            }; DEFERRED_MAX],
            ndeferred: 0,
            err_text: [0; ERR_TEXT],
            err_len: 0,
            notice: false,
        }
    }

    /// New settings; forgets any session (in place, no large temporary
    /// on the stack).
    pub fn set_config(&mut self, cfg: Config) {
        self.cfg = cfg;
        self.reset();
    }

    /// Back to the state `new` gives, field by field (buffers are only
    /// ever read up to their lengths, which go to zero).
    fn reset(&mut self) {
        self.state = State::Idle;
        self.line_len = 0;
        self.line_long = false;
        self.tx_head = 0;
        self.tx_len = 0;
        self.ev_head = 0;
        self.ev_len = 0;
        self.last_ms = 0;
        self.now_ms = 0;
        self.remote_empty = false;
        self.sid_ok = false;
        self.challenge = [0; 16];
        self.challenge_len = 0;
        self.pr = [0; 8];
        self.pr_seen = false;
        self.remote_call_len = 0;
        self.nslots = 0;
        self.nslots_in = 0;
        self.sum = PropSum::new();
        self.cur = 0;
        self.rx = Rx::Soh;
        self.head_got = 0;
        self.head_len = 0;
        self.blk_sum = 0;
        self.pos = 0;
        self.crc = crate::crc::Crc16(0);
        self.hdr6 = [0; 6];
        self.tx = Tx::Header;
        self.tx_pos = 0;
        self.tx_sum = 0;
        self.unconfirmed = [false; MAX_PROPS];
        self.ndeferred = 0;
        self.err_len = 0;
        self.notice = false;
    }

    pub fn state(&self) -> State {
        self.state
    }

    pub fn config(&self) -> &Config {
        &self.cfg
    }

    /// Finished, well or badly.
    pub fn finished(&self) -> bool {
        matches!(self.state, State::Done | State::Failed(_))
    }

    /// The text of the other side's `***` line, or of our own error sent
    /// to it.
    pub fn error_text(&self) -> &[u8] {
        self.err_text.get(..self.err_len).unwrap_or(&[])
    }

    /// The other side's call (gateway role: from its `;FW` line).
    pub fn remote_call(&self) -> &[u8] {
        self.remote_call
            .get(..self.remote_call_len as usize)
            .unwrap_or(&[])
    }

    /// (bytes done, bytes in all) of the message being sent or received.
    pub fn progress(&self) -> (u32, u32) {
        match self.state {
            State::Sending => (self.tx_pos, self.slot_csize()),
            State::Receiving => (self.pos, self.slot_csize()),
            _ => (0, 0),
        }
    }

    fn slot_csize(&self) -> u32 {
        self.slots.get(self.cur).map(|s| s.p.csize).unwrap_or(0)
    }

    /// Start, with the link connected. A new session forgets the old one.
    pub fn start<S: Store>(&mut self, now_ms: u64, store: &mut S) {
        self.reset();
        self.now_ms = now_ms;
        self.last_ms = now_ms;
        self.state = State::Handshake;
        if self.cfg.role == Role::Gateway {
            self.send_sid();
            let ch = self.cfg.challenge;
            let n = self.cfg.challenge_len as usize;
            if n > 0 {
                self.send_parts(&[b";PQ: ", ch.get(..n).unwrap_or(&[])]);
            }
            let mut buf = [0u8; CALL_MAX + 1];
            let m = self.cfg.mycall_len as usize;
            buf[..m].copy_from_slice(&self.cfg.mycall[..m]);
            buf[m] = b'>';
            self.send_line(&buf[..m + 1]);
        }
        let _ = store;
    }

    /// The link went down.
    pub fn link_lost(&mut self) {
        if !self.finished() && self.state != State::Idle {
            self.fail(self.silent_end(Error::LinkLost), false);
        }
    }

    /// Call often. `link_idle`: the link has nothing of ours left to
    /// send, so silence from the other side counts towards the timeout.
    pub fn tick(&mut self, now_ms: u64, link_idle: bool) {
        self.now_ms = now_ms;
        if self.finished() || self.state == State::Idle {
            return;
        }
        if !link_idle || self.tx_len > 0 || self.state == State::Sending {
            self.last_ms = now_ms;
            return;
        }
        if now_ms.saturating_sub(self.last_ms) >= self.cfg.timeout_ms as u64 {
            self.fail(self.silent_end(Error::Timeout), false);
        }
    }

    /// The link lost or silent (`e`): the other side's own words if it
    /// said why before the login.
    fn silent_end(&self, e: Error) -> Error {
        if self.notice {
            Error::Remote
        } else {
            e
        }
    }

    pub fn next_event(&mut self) -> Option<Event> {
        if self.ev_len == 0 {
            return None;
        }
        let e = self.ev.get(self.ev_head).copied();
        self.ev_head = (self.ev_head + 1) % EVQ;
        self.ev_len -= 1;
        e
    }

    fn event(&mut self, e: Event) {
        if self.ev_len < EVQ {
            if let Some(slot) = self.ev.get_mut((self.ev_head + self.ev_len) % EVQ) {
                *slot = e;
            }
            self.ev_len += 1;
        }
    }

    fn fail(&mut self, e: Error, tell: bool) {
        if tell {
            let mut text = [0u8; ERR_TEXT];
            let msg: &[u8] = match e {
                Error::ProposalChecksum => b"Proposal checksum error",
                Error::BadData => b"Message checksum error",
                Error::LoginFailed => {
                    b"Secure login failed - account password does not match. - Disconnecting"
                }
                Error::NoB2f => b"B2F protocol required",
                Error::Store => b"Mailbox error",
                _ => b"Protocol error",
            };
            let n = copy_into(&mut text, msg) as usize;
            self.err_text = text;
            self.err_len = n;
            self.send_parts(&[b"*** ", msg]);
        }
        self.state = State::Failed(e);
        self.event(Event::Failed(e));
    }

    fn done(&mut self) {
        self.state = State::Done;
        self.event(Event::Done);
    }

    // ---- sending bytes ----

    fn push(&mut self, data: &[u8]) -> bool {
        if TXQ - self.tx_len < data.len() {
            return false;
        }
        for &c in data {
            if let Some(slot) = self.txq.get_mut((self.tx_head + self.tx_len) % TXQ) {
                *slot = c;
            }
            self.tx_len += 1;
        }
        true
    }

    fn send_parts(&mut self, parts: &[&[u8]]) {
        for p in parts {
            self.push(p);
        }
        self.push(b"\r");
    }

    fn send_line(&mut self, line: &[u8]) {
        self.send_parts(&[line]);
    }

    fn send_sid(&mut self) {
        self.send_parts(&[
            b"[ShackBox-",
            env!("CARGO_PKG_VERSION").as_bytes(),
            b"-",
            proto::SID_FLAGS,
            b"]",
        ]);
    }

    /// Bytes for the link (up to `out.len()`); 0 when there is nothing.
    pub fn poll_tx<S: Store>(&mut self, out: &mut [u8], store: &mut S) -> usize {
        let mut n = 0;
        loop {
            while n < out.len() && self.tx_len > 0 {
                if let (Some(o), Some(&c)) = (out.get_mut(n), self.txq.get(self.tx_head)) {
                    *o = c;
                }
                self.tx_head = (self.tx_head + 1) % TXQ;
                self.tx_len -= 1;
                n += 1;
            }
            if n >= out.len() || self.state != State::Sending {
                break;
            }
            if !self.fill_data(store) {
                break;
            }
        }
        if n > 0 {
            self.last_ms = self.now_ms;
        }
        n
    }

    /// Queue the next piece of the message being sent; false if nothing
    /// was queued.
    fn fill_data<S: Store>(&mut self, store: &mut S) -> bool {
        let Some(slot) = self.slots.get(self.cur).copied() else {
            self.end_sending();
            return false;
        };
        match self.tx {
            Tx::Header => {
                let mut h = [0u8; 100];
                let title: &[u8] = match slot.title.get(..slot.title_len as usize) {
                    Some(t) if !t.is_empty() => t,
                    _ => b"No title",
                };
                let mut c = Cursor {
                    out: &mut h,
                    pos: 2,
                };
                c.put(title);
                c.put(&[0]);
                c.num(self.tx_pos);
                c.put(&[0]);
                let len = c.pos;
                h[0] = SOH;
                h[1] = (len - 2) as u8;
                self.push(h.get(..len).unwrap_or(&[]));
                self.tx = Tx::Data;
                self.tx_sum = 0;
                true
            }
            Tx::Data => {
                let left = slot.p.csize.saturating_sub(self.tx_pos);
                if left == 0 {
                    self.tx = Tx::Eot;
                    return true;
                }
                let want = (left as usize).min(self.cfg.block.clamp(1, 250) as usize);
                if TXQ - self.tx_len < want + 2 {
                    return false;
                }
                let mut buf = [0u8; 252];
                let Some(dst) = buf.get_mut(2..2 + want) else {
                    return false;
                };
                let got = store.outbox_read(slot.p.mid(), self.tx_pos, dst);
                if got != want {
                    self.fail(Error::Store, true);
                    return false;
                }
                for &b in dst.iter() {
                    self.tx_sum = self.tx_sum.wrapping_add(b);
                }
                buf[0] = STX;
                buf[1] = want as u8;
                self.push(buf.get(..2 + want).unwrap_or(&[]));
                self.tx_pos += want as u32;
                true
            }
            Tx::Eot => {
                self.push(&[EOT, self.tx_sum.wrapping_neg()]);
                if let Some(u) = self.unconfirmed.get_mut(self.cur) {
                    *u = true;
                }
                self.cur += 1;
                self.next_to_send();
                true
            }
        }
    }

    /// Move `cur` to the next accepted slot, or turn over.
    fn next_to_send(&mut self) {
        while let Some(s) = self.slots.get(self.cur) {
            if self.cur >= self.nslots {
                break;
            }
            match s.answer {
                Answer::Accept => {
                    self.tx_pos = 0;
                    self.tx = Tx::Header;
                    return;
                }
                Answer::Resume(off) if off <= s.p.csize => {
                    self.tx_pos = off;
                    self.tx = Tx::Header;
                    return;
                }
                _ => self.cur += 1,
            }
        }
        self.end_sending();
    }

    fn end_sending(&mut self) {
        self.state = State::WaitProposals;
        self.sum = PropSum::default();
        self.nslots_in = 0;
    }

    // ---- receiving bytes ----

    /// Bytes from the link.
    pub fn on_rx<S: Store>(&mut self, data: &[u8], store: &mut S) {
        if !data.is_empty() {
            self.last_ms = self.now_ms;
        }
        for &c in data {
            if self.finished() || self.state == State::Idle {
                return;
            }
            if self.state == State::Receiving {
                self.rx_byte(c, store);
                continue;
            }
            match c {
                b'\r' => {
                    let n = self.line_len;
                    let long = self.line_long;
                    self.line_len = 0;
                    self.line_long = false;
                    if long {
                        // a gateway's greeting may be any length; B2F's
                        // own lines are short
                        if self.state != State::Handshake || self.cfg.role != Role::Client {
                            self.fail(Error::Protocol, true);
                        }
                        continue;
                    }
                    let line = self.line;
                    self.on_line(line.get(..n).unwrap_or(&[]), store);
                }
                b'\n' => {}
                _ => {
                    if let Some(slot) = self.line.get_mut(self.line_len) {
                        *slot = c;
                        self.line_len += 1;
                    } else {
                        self.line_long = true;
                    }
                }
            }
        }
    }

    fn remote_error(&mut self, line: &[u8]) {
        let n = copy_into(&mut self.err_text, line) as usize;
        self.err_len = n;
        let lower_has = |pat: &[u8]| line.windows(pat.len()).any(|w| w.eq_ignore_ascii_case(pat));
        let e = if lower_has(b"secure login failed") || lower_has(b"password") {
            Error::LoginFailed
        } else {
            Error::Remote
        };
        if e == Error::Remote && self.cfg.role == Role::Client && self.state == State::Handshake {
            // the gateway before the CMS's prompt: its news ("Connected
            // to ...") or its reason for hanging up next. Kept, not an end.
            self.notice = true;
            return;
        }
        self.fail(e, false);
    }

    fn on_line<S: Store>(&mut self, line: &[u8], store: &mut S) {
        if line.starts_with(b"***") {
            self.remote_error(line);
            return;
        }
        match self.state {
            State::Handshake => match self.cfg.role {
                Role::Client => self.client_handshake(line, store),
                Role::Gateway => self.gateway_handshake(line, store),
            },
            State::WaitAnswer => self.on_answer(line, store),
            State::WaitProposals => self.on_proposal_line(line, store),
            State::Sending if !line.is_empty() && !line.starts_with(b";") => {
                self.fail(Error::Protocol, true);
            }
            _ => {}
        }
    }

    fn client_handshake<S: Store>(&mut self, line: &[u8], store: &mut S) {
        if proto::is_sid(line) {
            if !proto::sid_has_b2f(line) {
                self.fail(Error::NoB2f, false);
                return;
            }
            self.sid_ok = true;
        } else if let Some(ch) = line.strip_prefix(b";PQ:") {
            let ch = trim_spaces(ch);
            self.challenge_len = copy_into(&mut self.challenge, ch);
        } else if line.last() == Some(&b'>') {
            if !self.sid_ok {
                self.fail(Error::NoB2f, false);
                return;
            }
            // our handshake
            let me = self.cfg.mycall;
            let me = me.get(..self.cfg.mycall_len as usize).unwrap_or(&[]);
            self.send_parts(&[b";FW: ", me]);
            self.send_sid();
            if self.challenge_len > 0 {
                // dropped (and so wiped) on every way out of this block
                let mut pw = Secret::<PASSWORD_MAX>::new();
                let n = store.password(me, pw.space());
                pw.set_len(n);
                if pw.is_empty() {
                    self.fail(Error::NoPassword, false);
                    return;
                }
                let ch = self.challenge;
                let mut r = secure::login_response(
                    ch.get(..self.challenge_len as usize).unwrap_or(&[]),
                    pw.as_bytes(),
                );
                drop(pw);
                self.send_parts(&[b";PR: ", &r]);
                zero::wipe(&mut r);
            }
            let cfg = self.cfg;
            let loc = cfg.locator();
            if loc.is_empty() {
                self.send_parts(&[b"; ", cfg.target(), b" DE ", cfg.mycall()]);
            } else {
                self.send_parts(&[b"; ", cfg.target(), b" DE ", cfg.mycall(), b" (", loc, b")"]);
            }
            self.notice = false;
            self.err_len = 0;
            self.event(Event::LoggedIn);
            self.our_turn(store);
        }
        // anything else (welcome text, comments) is ignored
    }

    fn gateway_handshake<S: Store>(&mut self, line: &[u8], store: &mut S) {
        if proto::is_sid(line) {
            if !proto::sid_has_b2f(line) {
                self.fail(Error::NoB2f, true);
                return;
            }
            self.sid_ok = true;
        } else if let Some(fw) = line.strip_prefix(b";FW:") {
            let fw = trim_spaces(fw);
            let first = fw.split(|&c| c == b' ').next().unwrap_or(&[]);
            let call = first.split(|&c| c == b'|').next().unwrap_or(&[]);
            self.remote_call_len = copy_into(&mut self.remote_call, call);
        } else if let Some(pr) = line.strip_prefix(b";PR:") {
            let pr = trim_spaces(pr);
            if pr.len() == 8 {
                self.pr.copy_from_slice(pr);
                self.pr_seen = true;
            }
        } else if line.first() == Some(&b'F') {
            if !self.sid_ok {
                self.fail(Error::NoB2f, true);
                return;
            }
            let ch = self.cfg.challenge();
            if !ch.is_empty() {
                let mut pw = Secret::<PASSWORD_MAX>::new();
                let call = self.remote_call;
                let call = call.get(..self.remote_call_len as usize).unwrap_or(&[]);
                let n = store.password(call, pw.space());
                pw.set_len(n);
                let mut want = secure::login_response(ch, pw.as_bytes());
                let ok = !pw.is_empty() && self.pr_seen && want == self.pr;
                drop(pw);
                zero::wipe(&mut want);
                if !ok {
                    self.fail(Error::LoginFailed, true);
                    return;
                }
            }
            self.event(Event::LoggedIn);
            self.state = State::WaitProposals;
            self.sum = PropSum::default();
            self.nslots_in = 0;
            self.on_proposal_line(line, store);
        }
    }

    // ---- our turn ----

    fn is_deferred(&self, mid: &[u8]) -> bool {
        self.deferred
            .iter()
            .take(self.ndeferred)
            .any(|d| d.as_bytes() == mid)
    }

    fn our_turn<S: Store>(&mut self, store: &mut S) {
        // propose up to five messages not deferred this session
        self.nslots = 0;
        self.unconfirmed = [false; MAX_PROPS];
        let mut sum = PropSum::default();
        let total = store.outbox_len();
        for i in 0..total {
            if self.nslots >= MAX_PROPS {
                break;
            }
            let Some(info) = store.outbox_info(i) else {
                continue;
            };
            if info.mid_len == 0
                || info.csize < crate::lzhuf::HEADER as u32
                || self.is_deferred(info.mid())
            {
                continue;
            }
            if self
                .slots
                .iter()
                .take(self.nslots)
                .any(|s| s.p.mid() == info.mid())
            {
                continue;
            }
            let mut line = [0u8; 64];
            let n = proto::write_proposal(&mut line, info.mid(), info.size, info.csize);
            let line = line.get(..n).unwrap_or(&[]);
            sum.add_line(line);
            self.send_line(line);
            if let Some(s) = self.slots.get_mut(self.nslots) {
                *s = slot_from(&info);
            }
            self.nslots += 1;
        }
        if self.nslots == 0 {
            if self.remote_empty {
                self.send_line(b"FQ");
                self.done();
            } else {
                self.send_line(b"FF");
                self.state = State::WaitProposals;
                self.sum = PropSum::default();
                self.nslots_in = 0;
            }
            return;
        }
        let mut f = [0u8; 8];
        let mut c = Cursor {
            out: &mut f,
            pos: 0,
        };
        c.put(b"F> ");
        c.hex2(sum.value());
        let n = c.pos;
        self.send_line(f.get(..n).unwrap_or(&[]));
        self.state = State::WaitAnswer;
    }

    fn on_answer<S: Store>(&mut self, line: &[u8], store: &mut S) {
        if line.is_empty() || line.starts_with(b";") {
            return;
        }
        let Some(ans) = line
            .strip_prefix(b"FS ")
            .or_else(|| line.strip_prefix(b"FS"))
        else {
            self.fail(Error::Protocol, true);
            return;
        };
        let mut answers = [Answer::Defer; MAX_PROPS];
        match proto::parse_answers(ans, &mut answers) {
            Some(n) if n == self.nslots => {}
            _ => {
                self.fail(Error::Protocol, true);
                return;
            }
        }
        for i in 0..self.nslots {
            let Some(slot) = self.slots.get_mut(i) else {
                continue;
            };
            let a = answers.get(i).copied().unwrap_or(Answer::Defer);
            slot.answer = a;
            let mid = Mid::new(slot.p.mid());
            let csize = slot.p.csize;
            match a {
                Answer::Reject => {
                    store.outbox_result(mid.as_bytes(), Delivery::AlreadyHad);
                    self.event(Event::AlreadyHad(mid));
                }
                Answer::Defer => self.defer(mid, store),
                Answer::Resume(off) if off > csize => {
                    // asks past the end: treat as later
                    if let Some(s) = self.slots.get_mut(i) {
                        s.answer = Answer::Defer;
                    }
                    self.defer(mid, store);
                }
                _ => {}
            }
        }
        self.state = State::Sending;
        self.cur = 0;
        self.next_to_send();
    }

    fn defer<S: Store>(&mut self, mid: Mid, store: &mut S) {
        store.outbox_result(mid.as_bytes(), Delivery::Deferred);
        if self.ndeferred < DEFERRED_MAX {
            if let Some(d) = self.deferred.get_mut(self.ndeferred) {
                *d = mid;
            }
            self.ndeferred += 1;
        }
        self.event(Event::Deferred(mid));
    }

    /// The other side has started its turn: what we sent arrived.
    fn confirm_sent<S: Store>(&mut self, store: &mut S) {
        for i in 0..MAX_PROPS {
            if self.unconfirmed.get(i).copied().unwrap_or(false) {
                if let Some(u) = self.unconfirmed.get_mut(i) {
                    *u = false;
                }
                let mid = Mid::new(self.slots.get(i).map(|s| s.p.mid()).unwrap_or(&[]));
                store.outbox_result(mid.as_bytes(), Delivery::Sent);
                self.event(Event::Sent(mid));
            }
        }
    }

    // ---- their turn ----

    fn on_proposal_line<S: Store>(&mut self, line: &[u8], store: &mut S) {
        if line.is_empty() || line.starts_with(b";") {
            if line.starts_with(b";") {
                self.confirm_sent(store);
            }
            return;
        }
        if line.first() != Some(&b'F') {
            self.fail(Error::Protocol, true);
            return;
        }
        self.confirm_sent(store);
        match line.get(1).copied() {
            Some(b'A' | b'B' | b'C' | b'D') => {
                let Some(p) = proto::parse_proposal(line) else {
                    self.fail(Error::Protocol, true);
                    return;
                };
                if self.nslots_in >= MAX_PROPS {
                    self.fail(Error::Protocol, true);
                    return;
                }
                self.sum.add_line(line);
                if let Some(s) = self.slots.get_mut(self.nslots_in) {
                    *s = EMPTY_SLOT;
                    s.p = p;
                }
                self.nslots_in += 1;
            }
            Some(b'F') => {
                self.remote_empty = true;
                self.our_turn(store);
            }
            Some(b'Q') => self.done(),
            Some(b'>') => self.on_block_end(line, store),
            _ => self.fail(Error::Protocol, true),
        }
    }

    fn on_block_end<S: Store>(&mut self, line: &[u8], store: &mut S) {
        let hex = trim_spaces(line.get(2..).unwrap_or(&[]));
        let theirs = parse_hex2(hex);
        if theirs != Some(self.sum.value()) {
            self.fail(Error::ProposalChecksum, true);
            return;
        }
        self.nslots = self.nslots_in;
        if self.nslots == 0 {
            self.remote_empty = true;
            self.our_turn(store);
            return;
        }
        self.remote_empty = false;
        let mut fs = [0u8; 4 + MAX_PROPS * 8];
        let mut c = Cursor {
            out: &mut fs,
            pos: 0,
        };
        c.put(b"FS ");
        let mut any = false;
        for i in 0..self.nslots {
            let Some(s) = self.slots.get(i).copied() else {
                continue;
            };
            let dup = self.slots.iter().take(i).any(|o| o.p.mid() == s.p.mid());
            let a = if dup || s.p.code != b'C' || s.p.csize < crate::lzhuf::HEADER as u32 {
                Answer::Defer
            } else {
                match store.inbox_offer(s.p.mid(), s.p.size, s.p.csize) {
                    Answer::Resume(0) => Answer::Accept,
                    Answer::Resume(off) if off >= s.p.csize || off > 999_999 => Answer::Accept,
                    a => a,
                }
            };
            match a {
                Answer::Accept => c.put(b"+"),
                Answer::Reject => c.put(b"-"),
                Answer::Defer => c.put(b"="),
                Answer::Resume(off) => {
                    c.put(b"!");
                    c.num(off);
                }
            }
            any |= matches!(a, Answer::Accept | Answer::Resume(_));
            if let Some(slot) = self.slots.get_mut(i) {
                slot.answer = a;
            }
        }
        let n = c.pos;
        self.send_line(fs.get(..n).unwrap_or(&[]));
        if any {
            self.state = State::Receiving;
            self.cur = 0;
            self.next_to_receive(store);
        } else {
            self.our_turn(store);
        }
    }

    fn next_to_receive<S: Store>(&mut self, store: &mut S) {
        while self.cur < self.nslots {
            let Some(s) = self.slots.get(self.cur).copied() else {
                break;
            };
            let start = match s.answer {
                Answer::Accept => 0,
                Answer::Resume(off) => off,
                _ => {
                    self.cur += 1;
                    continue;
                }
            };
            self.rx = Rx::Soh;
            self.pos = start;
            self.blk_sum = 0;
            self.crc = crate::crc::Crc16::new();
            self.hdr6 = [0; 6];
            // a resume: take back the bytes already kept, for the CRC
            let mut off = 0u32;
            let mut buf = [0u8; 128];
            while off < start {
                let want = ((start - off) as usize).min(buf.len());
                let Some(dst) = buf.get_mut(..want) else {
                    break;
                };
                let got = store.inbox_read(s.p.mid(), off, dst);
                if got != want {
                    self.fail(Error::Store, true);
                    return;
                }
                self.crc_bytes(off, buf.get(..want).unwrap_or(&[]));
                off += want as u32;
            }
            return;
        }
        // all received: our turn
        self.our_turn(store);
    }

    /// Account for compressed bytes at `off`: the first two are the CRC,
    /// the rest are covered by it.
    fn crc_bytes(&mut self, off: u32, data: &[u8]) {
        for (k, &b) in data.iter().enumerate() {
            let at = off as usize + k;
            if let Some(h) = self.hdr6.get_mut(at) {
                *h = b;
            }
            if at >= 2 {
                self.crc.update(&[b]);
            }
        }
    }

    fn rx_byte<S: Store>(&mut self, c: u8, store: &mut S) {
        let Some(slot) = self.slots.get(self.cur).copied() else {
            self.fail(Error::Protocol, true);
            return;
        };
        match self.rx {
            Rx::Soh => {
                if c == SOH {
                    self.rx = Rx::HeadLen;
                } else if c == b'*' {
                    // an error line instead of data: read it as a line
                    self.state = State::WaitProposals;
                    self.line[0] = b'*';
                    self.line_len = 1;
                } else {
                    self.fail(Error::Protocol, true);
                }
            }
            Rx::HeadLen => {
                self.head_len = c as usize;
                self.head_got = 0;
                self.rx = if c == 0 { Rx::Block } else { Rx::Head(c) };
                if c < 4 {
                    self.fail(Error::Protocol, true);
                }
            }
            Rx::Head(left) => {
                if let Some(h) = self.head.get_mut(self.head_got) {
                    *h = c;
                }
                self.head_got += 1;
                if left <= 1 {
                    if !self.check_head() {
                        self.fail(Error::Protocol, true);
                        return;
                    }
                    self.rx = Rx::Block;
                } else {
                    self.rx = Rx::Head(left - 1);
                }
            }
            Rx::Block => match c {
                STX => self.rx = Rx::BlockLen,
                EOT => self.rx = Rx::Sum,
                _ => self.fail(Error::Protocol, true),
            },
            Rx::BlockLen => self.rx = Rx::Data(if c == 0 { 256 } else { c as u16 }),
            Rx::Data(left) => {
                if self.pos >= slot.p.csize {
                    // more than proposed
                    store.inbox_done(slot.p.mid(), false);
                    self.event(Event::ReceiveFailed(Mid::new(slot.p.mid())));
                    self.fail(Error::BadData, true);
                    return;
                }
                if !store.inbox_write(slot.p.mid(), self.pos, &[c]) {
                    self.fail(Error::Store, true);
                    return;
                }
                self.blk_sum = self.blk_sum.wrapping_add(c);
                let at = self.pos;
                self.crc_bytes(at, &[c]);
                self.pos += 1;
                self.rx = if left <= 1 {
                    Rx::Block
                } else {
                    Rx::Data(left - 1)
                };
            }
            Rx::Sum => {
                let mid = Mid::new(slot.p.mid());
                let crc_ok = self.crc.value() == u16::from_le_bytes([self.hdr6[0], self.hdr6[1]]);
                let len_ok =
                    u32::from_le_bytes([self.hdr6[2], self.hdr6[3], self.hdr6[4], self.hdr6[5]])
                        == slot.p.size;
                if self.blk_sum.wrapping_add(c) != 0
                    || self.pos != slot.p.csize
                    || !crc_ok
                    || !len_ok
                {
                    store.inbox_done(mid.as_bytes(), false);
                    self.event(Event::ReceiveFailed(mid));
                    self.fail(Error::BadData, true);
                    return;
                }
                store.inbox_done(mid.as_bytes(), true);
                self.event(Event::Received(mid));
                self.cur += 1;
                self.next_to_receive(store);
            }
        }
    }

    /// Title NUL offset NUL, with the offset we asked for.
    fn check_head(&self) -> bool {
        let h = self.head.get(..self.head_got).unwrap_or(&[]);
        if h.len() != self.head_len || h.last() != Some(&0) {
            return false;
        }
        let body = h.get(..h.len() - 1).unwrap_or(&[]);
        let Some(nul) = body.iter().position(|&c| c == 0) else {
            return false;
        };
        let off = body.get(nul + 1..).unwrap_or(&[]);
        if nul == 0 || nul > 80 || off.is_empty() || off.len() > 6 {
            return false;
        }
        crate::message::parse_u32(off) == Some(self.pos)
    }
}

fn slot_from(info: &OutInfo) -> Slot {
    let mut s = EMPTY_SLOT;
    s.p.mid = info.mid;
    s.p.mid_len = info.mid_len;
    s.p.size = info.size;
    s.p.csize = info.csize;
    s.answer = Answer::Defer;
    let t = info.title();
    s.title_len = copy_into(&mut s.title, t);
    // the title travels in the clear and inside NUL-separated fields
    for b in s.title.iter_mut().take(s.title_len as usize) {
        if !(0x20..0x7f).contains(b) {
            *b = b'?';
        }
    }
    s
}

fn trim_spaces(mut s: &[u8]) -> &[u8] {
    while let [b' ', rest @ ..] = s {
        s = rest;
    }
    while let [rest @ .., b' '] = s {
        s = rest;
    }
    s
}

fn parse_hex2(s: &[u8]) -> Option<u8> {
    if s.is_empty() || s.len() > 2 {
        return None;
    }
    let mut v = 0u8;
    for &c in s {
        let d = (c as char).to_digit(16)? as u8;
        v = (v << 4) | d;
    }
    Some(v)
}
