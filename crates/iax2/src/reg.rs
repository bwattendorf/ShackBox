//! The IAX2 registration exchange (RFC 5456 sections 6.9, 8.4.1): a
//! registrant tells a registrar where it is, authenticated with the MD5
//! challenge. `REGREQ` -> `REGAUTH` (challenge) -> `REGREQ` (MD5 response)
//! -> `REGACK` (or `REGREJ`), each a reliable full frame.
//!
//! An AllStar node registers with its registration server so calls can find
//! it; this is that handshake, with no socket and no clock of its own. It
//! carries a small reliable sender of its own (the registration exchange is
//! brief, at most a couple of frames outstanding) rather than share the
//! call machinery, so a registration and a call never interfere.

use crate::frames::{self, frametype, iax, FullHeader};
use crate::ie::{self, Writer};
use crate::{auth, Error, Result, IAX_PROTO_VERSION};

/// The largest registration datagram queued.
pub const MAX_CTRL: usize = 256;
/// Unacknowledged frames held at once (the exchange needs very few).
pub const PENDING: usize = 4;
/// Freshly built frames waiting to drain.
pub const SEND_QUEUE: usize = 4;

/// A small reliable full-frame sender: assigns and tracks sequence numbers,
/// acknowledges in-order frames, retransmits until acknowledged, and asks
/// for a resend with `VNAK` on a gap. Shared shape with the call machine,
/// kept private to this module.
struct Rel {
    local_call: u16,
    remote_call: u16,
    start_ms: u32,
    oseqno: u8,
    iseqno: u8,
    retransmit_ms: u32,
    max_retries: u8,
    pending: [Pending; PENDING],
    sendq: [Queued; SEND_QUEUE],
}

#[derive(Clone, Copy)]
struct Pending {
    oseqno: u8,
    len: usize,
    bytes: [u8; MAX_CTRL],
    next_at: u32,
    retries: u8,
    active: bool,
}

#[derive(Clone, Copy)]
struct Queued {
    len: usize,
    bytes: [u8; MAX_CTRL],
    active: bool,
}

/// How an inbound frame sat in the sequence.
enum Seq {
    /// In order; its payload is ready to handle.
    InOrder,
    /// A duplicate, a gap, an ACK/INVAL, or not ours: do not handle.
    Skip,
}

impl Rel {
    fn new(local_call: u16, now_ms: u32, retransmit_ms: u32, max_retries: u8) -> Rel {
        Rel {
            local_call: local_call & 0x7FFF,
            remote_call: 0,
            start_ms: now_ms,
            oseqno: 0,
            iseqno: 0,
            retransmit_ms,
            max_retries,
            pending: [Pending {
                oseqno: 0,
                len: 0,
                bytes: [0; MAX_CTRL],
                next_at: 0,
                retries: 0,
                active: false,
            }; PENDING],
            sendq: [Queued {
                len: 0,
                bytes: [0; MAX_CTRL],
                active: false,
            }; SEND_QUEUE],
        }
    }

    fn ts(&self, now_ms: u32) -> u32 {
        now_ms.wrapping_sub(self.start_ms)
    }

    fn send(
        &mut self,
        now_ms: u32,
        subclass: u8,
        payload: &[u8],
        reliable: bool,
        retransmit: bool,
    ) -> Result<()> {
        let header = FullHeader {
            source_call: self.local_call,
            dest_call: self.remote_call,
            retransmit,
            timestamp: self.ts(now_ms),
            oseqno: self.oseqno,
            iseqno: self.iseqno,
            frametype: frametype::IAX,
            subclass_power: false,
            subclass,
        };
        let mut scratch = [0u8; MAX_CTRL];
        let len = frames::build_full(&mut scratch, &header, payload)?;
        let slot = self
            .sendq
            .iter_mut()
            .find(|q| !q.active)
            .ok_or(Error::Overflow)?;
        slot.bytes[..len].copy_from_slice(&scratch[..len]);
        slot.len = len;
        slot.active = true;
        if reliable {
            let p = self
                .pending
                .iter_mut()
                .find(|p| !p.active)
                .ok_or(Error::Overflow)?;
            p.oseqno = self.oseqno;
            p.bytes[..len].copy_from_slice(&scratch[..len]);
            p.len = len;
            p.next_at = now_ms.wrapping_add(self.retransmit_ms);
            p.retries = 0;
            p.active = true;
            self.oseqno = self.oseqno.wrapping_add(1);
        }
        Ok(())
    }

    fn send_ack(&mut self, now_ms: u32) {
        let _ = self.send(now_ms, iax::ACK, &[], false, false);
    }
    fn send_vnak(&mut self, now_ms: u32) {
        let _ = self.send(now_ms, iax::VNAK, &[], false, false);
    }

    fn drain(&mut self, now_ms: u32, out: &mut [u8]) -> Option<usize> {
        for q in self.sendq.iter_mut() {
            if q.active {
                let n = q.len.min(out.len());
                out[..n].copy_from_slice(&q.bytes[..n]);
                q.active = false;
                return Some(n);
            }
        }
        for p in self.pending.iter_mut() {
            if p.active && !ts_before(now_ms, p.next_at) {
                if p.retries >= self.max_retries {
                    p.active = false;
                    continue;
                }
                p.retries = p.retries.wrapping_add(1);
                p.next_at = now_ms.wrapping_add(self.retransmit_ms);
                let n = p.len.min(out.len());
                out[..n].copy_from_slice(&p.bytes[..n]);
                if n >= 3 {
                    out[2] |= 0x80;
                }
                return Some(n);
            }
        }
        None
    }

    fn has_unacked(&self) -> bool {
        self.pending.iter().any(|p| p.active)
    }

    fn ack_up_to(&mut self, iseqno: u8) {
        for p in self.pending.iter_mut() {
            if p.active && seq_before(p.oseqno, iseqno) {
                p.active = false;
            }
        }
    }

    fn retransmit_all(&mut self, now_ms: u32) {
        for p in self.pending.iter_mut() {
            if p.active {
                p.next_at = now_ms;
            }
        }
    }

    /// Classify an inbound full frame, auto-acknowledging it when it is a
    /// new in-order message. Returns the subclass and whether to handle it.
    fn intake<'a>(&mut self, dg: &'a [u8], now_ms: u32) -> Option<(u8, &'a [u8], Seq)> {
        let (h, payload) = frames::parse_full(dg).ok()?;
        if self.remote_call == 0 && (h.dest_call == self.local_call || h.dest_call == 0) {
            self.remote_call = h.source_call;
        }
        if self.remote_call != 0 && h.source_call != self.remote_call {
            return None;
        }
        if h.dest_call != 0 && h.dest_call != self.local_call {
            return None;
        }
        self.ack_up_to(h.iseqno);

        if h.frametype == frametype::IAX && h.subclass == iax::ACK {
            return Some((iax::ACK, payload, Seq::Skip));
        }
        if h.frametype == frametype::IAX && h.subclass == iax::INVAL {
            return Some((iax::INVAL, payload, Seq::Skip));
        }
        if h.frametype == frametype::IAX && h.subclass == iax::VNAK {
            self.retransmit_all(now_ms);
            return Some((iax::VNAK, payload, Seq::Skip));
        }

        if h.oseqno == self.iseqno {
            self.iseqno = self.iseqno.wrapping_add(1);
            self.send_ack(now_ms);
            Some((h.subclass, payload, Seq::InOrder))
        } else if seq_before(h.oseqno, self.iseqno) {
            self.send_ack(now_ms);
            Some((h.subclass, payload, Seq::Skip))
        } else {
            self.send_vnak(now_ms);
            Some((h.subclass, payload, Seq::Skip))
        }
    }
}

/// Tunables for a registration.
#[derive(Debug, Clone, Copy)]
pub struct Config {
    /// Milliseconds before the first retransmission.
    pub retransmit_ms: u32,
    /// Retransmission attempts before giving up.
    pub max_retries: u8,
    /// Seconds the registration should last (`REFRESH`).
    pub refresh_s: u16,
}

impl Default for Config {
    fn default() -> Self {
        Config {
            retransmit_ms: 500,
            max_retries: 4,
            refresh_s: 60,
        }
    }
}

/// Where a registration stands.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum State {
    /// Nothing sent.
    Idle,
    /// Registrant sent the first `REGREQ`; registrar before any request.
    Requesting,
    /// Registrant answered the challenge; registrar issued one.
    Authenticating,
    /// Registered (registrant), or the request was accepted (registrar).
    Registered,
    /// Rejected.
    Rejected,
}

/// What a received datagram meant.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Recv {
    /// Nothing to report (ACK, duplicate, gap, or not ours).
    Ignored,
    /// Registrar: a `REGREQ` arrived with no response yet; a `REGAUTH`
    /// challenge was queued.
    Challenged,
    /// Registrant: a `REGAUTH` arrived; the MD5 response was queued.
    Authenticating,
    /// Registrar: the `REGREQ` carried a response that matched; a `REGACK`
    /// was queued. Registrant: a `REGACK` arrived (you are registered); the
    /// value is the refresh interval in seconds (0 if none given).
    Registered(u16),
    /// The registration was rejected.
    Rejected,
    /// Registrar: a response arrived but did not match; a `REGREJ` was
    /// queued.
    AuthFailed,
}

/// The node side: asks a registrar to record where it is.
pub struct Registrant {
    rel: Rel,
    state: State,
    cfg: Config,
    username: [u8; 32],
    username_len: usize,
    password: [u8; 64],
    password_len: usize,
}

impl Registrant {
    /// A new registrant with `local_call` as its call number.
    pub fn new(local_call: u16, now_ms: u32, cfg: Config) -> Registrant {
        Registrant {
            rel: Rel::new(local_call, now_ms, cfg.retransmit_ms, cfg.max_retries),
            state: State::Idle,
            cfg,
            username: [0; 32],
            username_len: 0,
            password: [0; 64],
            password_len: 0,
        }
    }

    /// Set the login name and MD5 password.
    pub fn set_credentials(&mut self, username: &[u8], password: &[u8]) {
        let un = username.len().min(self.username.len());
        self.username[..un].copy_from_slice(&username[..un]);
        self.username_len = un;
        let pn = password.len().min(self.password.len());
        self.password[..pn].copy_from_slice(&password[..pn]);
        self.password_len = pn;
    }

    /// The current state.
    pub fn state(&self) -> State {
        self.state
    }

    /// Whether a reliable frame is still awaiting acknowledgement.
    pub fn has_unacked(&self) -> bool {
        self.rel.has_unacked()
    }

    /// Begin registering: send the first `REGREQ` (username and refresh).
    pub fn start(&mut self, now_ms: u32) -> Result<()> {
        let payload = self.build_regreq(None)?;
        let (buf, len) = payload;
        self.rel
            .send(now_ms, iax::REGREQ, &buf[..len], true, false)?;
        self.state = State::Requesting;
        Ok(())
    }

    /// Unregister: send `REGREL` (username and refresh 0).
    pub fn release(&mut self, now_ms: u32) -> Result<()> {
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        w.put(ie::id::USERNAME, &self.username[..self.username_len])?;
        w.put_u16(ie::id::REFRESH, 0)?;
        let len = w.len();
        let mut payload = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload[..len].copy_from_slice(&buf[..len]);
        self.rel
            .send(now_ms, iax::REGREL, &payload[..len], true, false)
    }

    fn build_regreq(
        &self,
        md5: Option<&[u8]>,
    ) -> Result<([u8; MAX_CTRL - frames::FULL_HEADER_LEN], usize)> {
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        w.put(ie::id::USERNAME, &self.username[..self.username_len])?;
        if let Some(hex) = md5 {
            w.put(ie::id::MD5_RESULT, hex)?;
        }
        w.put_u16(ie::id::REFRESH, self.cfg.refresh_s)?;
        let len = w.len();
        Ok((buf, len))
    }

    /// Take a received datagram; drain afterwards.
    pub fn recv(&mut self, dg: &[u8], now_ms: u32) -> Recv {
        let Some((subclass, payload, seq)) = self.rel.intake(dg, now_ms) else {
            return Recv::Ignored;
        };
        if matches!(seq, Seq::Skip) {
            if subclass == iax::INVAL {
                self.state = State::Rejected;
                return Recv::Rejected;
            }
            return Recv::Ignored;
        }
        match subclass {
            iax::REGAUTH => {
                self.on_regauth(payload, now_ms);
                Recv::Authenticating
            }
            iax::REGACK => {
                self.state = State::Registered;
                let refresh = ie::Elements::find(payload, ie::id::REFRESH)
                    .ok()
                    .flatten()
                    .and_then(|e| e.as_u16())
                    .unwrap_or(0);
                Recv::Registered(refresh)
            }
            iax::REGREJ => {
                self.state = State::Rejected;
                Recv::Rejected
            }
            _ => Recv::Ignored,
        }
    }

    fn on_regauth(&mut self, payload: &[u8], now_ms: u32) {
        let Ok(Some(ch)) = ie::Elements::find(payload, ie::id::CHALLENGE) else {
            return;
        };
        let mut hex = [0u8; 32];
        crate::md5::challenge_response(ch.data, &self.password[..self.password_len], &mut hex);
        if let Ok((buf, len)) = self.build_regreq(Some(&hex)) {
            let _ = self.rel.send(now_ms, iax::REGREQ, &buf[..len], true, false);
            self.state = State::Authenticating;
        }
    }

    /// The next datagram to transmit, or `None`.
    pub fn drain(&mut self, now_ms: u32, out: &mut [u8]) -> Option<usize> {
        self.rel.drain(now_ms, out)
    }
}

/// The server side: challenges a registrant and records (or refuses) it.
pub struct Registrar {
    rel: Rel,
    state: State,
    challenge: [u8; 64],
    challenge_len: usize,
    password: [u8; 64],
    password_len: usize,
    refresh_s: u16,
}

impl Registrar {
    /// A new registrar with `local_call` as its call number and the shared
    /// secret it checks responses against.
    pub fn new(local_call: u16, now_ms: u32, cfg: Config, password: &[u8]) -> Registrar {
        let mut r = Registrar {
            rel: Rel::new(local_call, now_ms, cfg.retransmit_ms, cfg.max_retries),
            state: State::Idle,
            challenge: [0; 64],
            challenge_len: 0,
            password: [0; 64],
            password_len: 0,
            refresh_s: cfg.refresh_s,
        };
        let n = password.len().min(r.password.len());
        r.password[..n].copy_from_slice(&password[..n]);
        r.password_len = n;
        r
    }

    /// The current state.
    pub fn state(&self) -> State {
        self.state
    }

    /// Whether a reliable frame is still awaiting acknowledgement.
    pub fn has_unacked(&self) -> bool {
        self.rel.has_unacked()
    }

    /// Take a received datagram; drain afterwards. `challenge` is the string
    /// to put in the `REGAUTH` when a first `REGREQ` arrives (choose a fresh
    /// unpredictable one per registration; the caller supplies it so this
    /// stays clock- and randomness-free).
    pub fn recv(&mut self, dg: &[u8], now_ms: u32, challenge: &[u8]) -> Recv {
        let Some((subclass, payload, seq)) = self.rel.intake(dg, now_ms) else {
            return Recv::Ignored;
        };
        if matches!(seq, Seq::Skip) {
            return Recv::Ignored;
        }
        match subclass {
            iax::REGREQ => {
                if let Ok(Some(md5)) = ie::Elements::find(payload, ie::id::MD5_RESULT) {
                    self.verify(md5.data, now_ms)
                } else {
                    self.challenge(challenge, now_ms);
                    Recv::Challenged
                }
            }
            iax::REGREL => {
                // Accept the release.
                self.send_regack(now_ms, 0);
                self.state = State::Registered;
                Recv::Registered(0)
            }
            _ => Recv::Ignored,
        }
    }

    fn challenge(&mut self, challenge: &[u8], now_ms: u32) {
        let n = challenge.len().min(self.challenge.len());
        self.challenge[..n].copy_from_slice(&challenge[..n]);
        self.challenge_len = n;
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        if w.put_u16(ie::id::VERSION, IAX_PROTO_VERSION).is_err()
            || w.put_u16(ie::id::AUTHMETHODS, auth::MD5).is_err()
            || w.put(ie::id::CHALLENGE, &challenge[..n]).is_err()
        {
            return;
        }
        let len = w.len();
        let mut payload = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload[..len].copy_from_slice(&buf[..len]);
        let _ = self
            .rel
            .send(now_ms, iax::REGAUTH, &payload[..len], true, false);
        self.state = State::Authenticating;
    }

    fn verify(&mut self, got: &[u8], now_ms: u32) -> Recv {
        if self.password_len == 0 || self.challenge_len == 0 {
            self.send_regrej(now_ms);
            return Recv::AuthFailed;
        }
        let mut expect = [0u8; 32];
        crate::md5::challenge_response(
            &self.challenge[..self.challenge_len],
            &self.password[..self.password_len],
            &mut expect,
        );
        if got == expect {
            self.send_regack(now_ms, self.refresh_s);
            self.state = State::Registered;
            Recv::Registered(self.refresh_s)
        } else {
            self.send_regrej(now_ms);
            self.state = State::Rejected;
            Recv::AuthFailed
        }
    }

    fn send_regack(&mut self, now_ms: u32, refresh: u16) {
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        if w.put_u16(ie::id::REFRESH, refresh).is_err() {
            return;
        }
        let len = w.len();
        let mut payload = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload[..len].copy_from_slice(&buf[..len]);
        let _ = self
            .rel
            .send(now_ms, iax::REGACK, &payload[..len], true, false);
    }

    fn send_regrej(&mut self, now_ms: u32) {
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        let _ = w.put(ie::id::CAUSE, b"auth");
        let len = w.len();
        let mut payload = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload[..len].copy_from_slice(&buf[..len]);
        let _ = self
            .rel
            .send(now_ms, iax::REGREJ, &payload[..len], true, false);
    }

    /// The next datagram to transmit, or `None`.
    pub fn drain(&mut self, now_ms: u32, out: &mut [u8]) -> Option<usize> {
        self.rel.drain(now_ms, out)
    }
}

fn seq_before(a: u8, b: u8) -> bool {
    (b.wrapping_sub(a) as i8) > 0
}

fn ts_before(a: u32, b: u32) -> bool {
    (a.wrapping_sub(b) as i32) < 0
}
