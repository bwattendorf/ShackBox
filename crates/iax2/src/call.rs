//! The IAX2 call state machine (RFC 5456 sections 6, 8). It drives one call
//! from `NEW` through `ACCEPT`/`ANSWER` to `HANGUP`, keeps the sequence
//! numbers and call timestamps, acknowledges and retransmits reliable full
//! frames, answers `PING` with `PONG` and `LAGRQ` with `LAGRP`, and carries
//! G.711 voice in mini frames. It owns no socket and no clock: the caller
//! passes a millisecond clock, hands it the datagrams that arrive, and
//! sends out the ones it produces.
//!
//! Reliability (RFC 5456 section 6.1): every full frame is sent with an
//! outbound sequence number and retransmitted until the far end's inbound
//! sequence number acknowledges it; the exceptions that are neither
//! acknowledged nor retransmitted are `ACK`, `INVAL`, `TXCNT` and `TXACC`.
//! A frame received in order is acknowledged; an out-of-order frame draws a
//! `VNAK` so the far end resends. Mini (voice) frames are best-effort.

use crate::frames::{self, control, frametype, iax, FullHeader, MiniHeader};
use crate::ie::{self, Writer};
use crate::{auth, format, Error, Result, IAX_PROTO_VERSION};

/// The largest reliable (control) datagram the call queues. Control frames
/// carry only a handful of short information elements and fit easily; voice
/// is sent straight out. It holds a call token of any length an information
/// element allows (255) and a full voice frame of 20 ms.
pub const MAX_CTRL: usize = 400;
/// The longest name or number kept for a `NEW` sent again with a token.
pub const MAX_NAME: usize = 24;
/// How many times a call answers a call token with a new `NEW`.
const MAX_TOKENS: u8 = 3;
/// How many unacknowledged full frames the call can hold at once.
pub const PENDING: usize = 16;
/// How many freshly built frames can wait to be drained.
pub const SEND_QUEUE: usize = 16;
/// The largest voice payload a mini frame carries here (one 20 ms G.711
/// frame at 8 kHz is 160 bytes).
pub const MAX_VOICE: usize = 320;

/// Which end of the call this is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Role {
    /// The side that places the call (sends `NEW`).
    Caller,
    /// The side that answers (receives `NEW`, sends `ACCEPT`/`ANSWER`).
    Answerer,
}

/// Where the call is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum State {
    /// Nothing started (answerer before `NEW`, caller before `new_call`).
    Idle,
    /// Caller sent `NEW`, waiting for `ACCEPT`/`AUTHREQ`/`REJECT`.
    Calling,
    /// Caller answered an `AUTHREQ` and is waiting for `ACCEPT`/`REJECT`.
    Authenticating,
    /// Answerer received `NEW`.
    Ringing,
    /// `ACCEPT` seen/sent; waiting for `ANSWER`.
    Accepted,
    /// Both ends up; media flows.
    Up,
    /// The call is torn down.
    Hungup,
    /// The call was rejected.
    Rejected,
    /// A reliable frame went unacknowledged past the retry limit.
    Failed,
}

/// Tunables for one call.
#[derive(Debug, Clone, Copy)]
pub struct Config {
    /// Media formats offered in `NEW`/`ACCEPT` (`CAPABILITY`).
    pub capability: u32,
    /// The chosen media format (`FORMAT`), normally [`format::ULAW`].
    pub format: u32,
    /// Milliseconds before the first retransmission of a reliable frame.
    pub retransmit_ms: u32,
    /// How many times a reliable frame is retransmitted before the call
    /// fails.
    pub max_retries: u8,
}

impl Default for Config {
    fn default() -> Self {
        Config {
            capability: format::ULAW,
            format: format::ULAW,
            retransmit_ms: 500,
            max_retries: 4,
        }
    }
}

/// What a received datagram meant.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Recv {
    /// Not for this call, undecodable, a duplicate, or an out-of-order
    /// frame (a `VNAK` may have been queued): nothing changed.
    Ignored,
    /// A `NEW` arrived (answerer): accept or authenticate it.
    NewCall,
    /// An `AUTHREQ` arrived; if a password is set the reply was queued.
    AuthChallenged,
    /// An `AUTHREP` arrived (answerer) and its MD5 response matched the
    /// challenge and password: accept and answer the call.
    Authenticated,
    /// An `AUTHREP` arrived (answerer) and its MD5 response did not match.
    AuthFailed,
    /// The far end accepted the call.
    Accepted,
    /// The far end rejected the call.
    Rejected,
    /// The far end answered: the call is up.
    Answered,
    /// A ringing/progress/proceeding indication.
    Ringing,
    /// The far end hung up.
    Hungup,
    /// A `PING` arrived (a `PONG` was queued).
    Ping,
    /// A `PONG` arrived.
    Pong,
    /// A `LAGRP` arrived; the value is the measured round trip in ms.
    Lag(u32),
    /// A voice frame arrived; this many bytes were copied into the media
    /// buffer passed to [`Call::recv`].
    Voice(usize),
    /// A text frame arrived; this many bytes were copied into the media
    /// buffer passed to [`Call::recv`] (trailing NULs left out).
    Text(usize),
    /// A bare acknowledgement arrived.
    Acked,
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

impl Pending {
    const fn empty() -> Self {
        Pending {
            oseqno: 0,
            len: 0,
            bytes: [0; MAX_CTRL],
            next_at: 0,
            retries: 0,
            active: false,
        }
    }
}

#[derive(Clone, Copy)]
struct Queued {
    len: usize,
    bytes: [u8; MAX_CTRL],
    active: bool,
}

impl Queued {
    const fn empty() -> Self {
        Queued {
            len: 0,
            bytes: [0; MAX_CTRL],
            active: false,
        }
    }
}

/// One IAX2 call.
pub struct Call {
    role: Role,
    state: State,
    cfg: Config,
    local_call: u16,
    remote_call: u16,
    start_ms: u32,
    oseqno: u8,
    iseqno: u8,
    pending: [Pending; PENDING],
    sendq: [Queued; SEND_QUEUE],
    /// A challenge received in an `AUTHREQ`/`REGAUTH`, kept until answered.
    challenge: [u8; 64],
    challenge_len: usize,
    /// The password for MD5 authentication (empty = none). Copied in; not
    /// logged.
    password: [u8; 64],
    password_len: usize,
    /// What `NEW` said (login, called, calling), to say it again.
    names: [[u8; MAX_NAME]; 3],
    name_len: [usize; 3],
    tokens: u8,
    /// The high half of the last full voice frame's timestamp: mini frames
    /// carry only the low half (RFC 5456 section 8.1.2).
    voice_hi: Option<u16>,
}

impl Call {
    /// A new call. `local_call` is this end's call number (1..=32767);
    /// `now_ms` sets the timestamp base. An answerer starts [`State::Idle`]
    /// until a `NEW` arrives.
    pub const fn new(role: Role, local_call: u16, now_ms: u32, cfg: Config) -> Call {
        Call {
            role,
            state: State::Idle,
            cfg,
            local_call: local_call & 0x7FFF,
            remote_call: 0,
            start_ms: now_ms,
            oseqno: 0,
            iseqno: 0,
            pending: [Pending::empty(); PENDING],
            sendq: [Queued::empty(); SEND_QUEUE],
            challenge: [0; 64],
            challenge_len: 0,
            password: [0; 64],
            password_len: 0,
            names: [[0; MAX_NAME]; 3],
            name_len: [0; 3],
            tokens: 0,
            voice_hi: None,
        }
    }

    /// The same as [`Call::new`], in place: a call is about 13 KB, more than
    /// a radio task's stack has for one on its way.
    pub fn restart(&mut self, role: Role, local_call: u16, now_ms: u32, cfg: Config) {
        self.role = role;
        self.state = State::Idle;
        self.cfg = cfg;
        self.local_call = local_call & 0x7FFF;
        self.remote_call = 0;
        self.start_ms = now_ms;
        self.oseqno = 0;
        self.iseqno = 0;
        for p in self.pending.iter_mut() {
            p.active = false;
        }
        for q in self.sendq.iter_mut() {
            q.active = false;
        }
        self.challenge.fill(0);
        self.challenge_len = 0;
        self.password.fill(0);
        self.password_len = 0;
        self.name_len = [0; 3];
        self.tokens = 0;
        self.voice_hi = None;
    }

    /// Set the MD5 password this end uses to answer an authentication
    /// challenge. Pass an empty slice to clear it. At most 64 bytes.
    pub fn set_password(&mut self, password: &[u8]) {
        let n = password.len().min(self.password.len());
        self.password[..n].copy_from_slice(&password[..n]);
        self.password_len = n;
    }

    /// The current state.
    pub fn state(&self) -> State {
        self.state
    }

    /// This end's call number.
    pub fn local_call(&self) -> u16 {
        self.local_call
    }

    /// The far end's call number, or 0 before it is known.
    pub fn remote_call(&self) -> u16 {
        self.remote_call
    }

    fn ts(&self, now_ms: u32) -> u32 {
        now_ms.wrapping_sub(self.start_ms)
    }

    // --- building and queueing -------------------------------------------

    /// Build a full frame and queue it to be sent. Reliable frames get the
    /// next outbound sequence number and go on the retransmit list; the
    /// unreliable replies (`ACK`, `INVAL`) carry the current sequence
    /// number and are sent once. `ts_override` sets the timestamp field
    /// for a reply that must echo one (a `LAGRP`), else the live clock is
    /// used.
    #[allow(clippy::too_many_arguments)]
    fn send_full(
        &mut self,
        now_ms: u32,
        frametype: u8,
        subclass: u8,
        subclass_power: bool,
        payload: &[u8],
        reliable: bool,
        retransmit: bool,
        ts_override: Option<u32>,
    ) -> Result<()> {
        let header = FullHeader {
            source_call: self.local_call,
            dest_call: self.remote_call,
            retransmit,
            timestamp: ts_override.unwrap_or_else(|| self.ts(now_ms)),
            oseqno: self.oseqno,
            iseqno: self.iseqno,
            frametype,
            subclass_power,
            subclass,
        };
        let mut scratch = [0u8; MAX_CTRL];
        let len = frames::build_full(&mut scratch, &header, payload)?;
        // Queue for immediate send.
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
            p.next_at = now_ms.wrapping_add(self.cfg.retransmit_ms);
            p.retries = 0;
            p.active = true;
            self.oseqno = self.oseqno.wrapping_add(1);
        }
        Ok(())
    }

    /// An `ACK` returns the timestamp of what it acknowledges (RFC 5456
    /// section 6.9.1).
    fn send_ack(&mut self, now_ms: u32, ts: u32) -> Result<()> {
        self.send_full(
            now_ms,
            frametype::IAX,
            iax::ACK,
            false,
            &[],
            false,
            false,
            Some(ts),
        )
    }

    fn send_vnak(&mut self, now_ms: u32) -> Result<()> {
        self.send_full(
            now_ms,
            frametype::IAX,
            iax::VNAK,
            false,
            &[],
            false,
            false,
            None,
        )
    }

    // --- caller/answerer actions -----------------------------------------

    /// Place a call (caller). Sends `NEW` with the protocol version, the
    /// offered capability and chosen format, the login name and the called
    /// number (for AllStar, the node number). Moves to [`State::Calling`].
    pub fn new_call(&mut self, now_ms: u32, username: &[u8], called_number: &[u8]) -> Result<()> {
        self.new_call_from(now_ms, username, called_number, &[])
    }

    /// [`Self::new_call`] with the calling number (this node's own), which
    /// the called node checks against its directory.
    pub fn new_call_from(
        &mut self,
        now_ms: u32,
        username: &[u8],
        called_number: &[u8],
        calling_number: &[u8],
    ) -> Result<()> {
        if self.role != Role::Caller || self.state != State::Idle {
            return Err(Error::Unsupported);
        }
        for (i, n) in [username, called_number, calling_number].iter().enumerate() {
            if n.len() > MAX_NAME {
                return Err(Error::Overflow);
            }
            self.names[i][..n.len()].copy_from_slice(n);
            self.name_len[i] = n.len();
        }
        self.send_new(now_ms, &[])
    }

    /// `NEW`, with the call token given (empty: we know of tokens).
    fn send_new(&mut self, now_ms: u32, token: &[u8]) -> Result<()> {
        let names = self.names;
        let username = &names[0][..self.name_len[0]];
        let called_number = &names[1][..self.name_len[1]];
        let calling_number = &names[2][..self.name_len[2]];
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        w.put_u16(ie::id::VERSION, IAX_PROTO_VERSION)?;
        w.put_u32(ie::id::CAPABILITY, self.cfg.capability)?;
        w.put_u32(ie::id::FORMAT, self.cfg.format)?;
        if !username.is_empty() {
            w.put(ie::id::USERNAME, username)?;
        }
        if !called_number.is_empty() {
            w.put(ie::id::CALLED_NUMBER, called_number)?;
        }
        if !calling_number.is_empty() {
            w.put(ie::id::CALLING_NUMBER, calling_number)?;
        }
        w.put(ie::id::CALLTOKEN, token)?;
        let bytes_len = w.len();
        let mut payload = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload[..bytes_len].copy_from_slice(&buf[..bytes_len]);
        self.send_full(
            now_ms,
            frametype::IAX,
            iax::NEW,
            false,
            &payload[..bytes_len],
            true,
            false,
            None,
        )?;
        self.state = State::Calling;
        Ok(())
    }

    /// Accept an incoming call (answerer). Sends `ACCEPT` with the chosen
    /// format. Moves to [`State::Accepted`].
    pub fn accept(&mut self, now_ms: u32) -> Result<()> {
        if self.role != Role::Answerer {
            return Err(Error::Unsupported);
        }
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        w.put_u32(ie::id::FORMAT, self.cfg.format)?;
        let len = w.len();
        let mut payload = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload[..len].copy_from_slice(&buf[..len]);
        self.send_full(
            now_ms,
            frametype::IAX,
            iax::ACCEPT,
            false,
            &payload[..len],
            true,
            false,
            None,
        )?;
        self.state = State::Accepted;
        Ok(())
    }

    /// Send an authentication challenge (answerer). The challenge string is
    /// sent in `AUTHREQ` with the MD5 method. Moves to [`State::Ringing`].
    pub fn auth_request(&mut self, now_ms: u32, challenge: &[u8]) -> Result<()> {
        if self.role != Role::Answerer {
            return Err(Error::Unsupported);
        }
        let n = challenge.len().min(self.challenge.len());
        self.challenge[..n].copy_from_slice(&challenge[..n]);
        self.challenge_len = n;
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        w.put_u16(ie::id::AUTHMETHODS, auth::MD5)?;
        w.put(ie::id::CHALLENGE, &challenge[..n])?;
        let len = w.len();
        let mut payload = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload[..len].copy_from_slice(&buf[..len]);
        self.send_full(
            now_ms,
            frametype::IAX,
            iax::AUTHREQ,
            false,
            &payload[..len],
            true,
            false,
            None,
        )?;
        Ok(())
    }

    /// Answer the call (answerer): send the `ANSWER` control frame. Moves
    /// to [`State::Up`]; voice may now flow.
    pub fn answer(&mut self, now_ms: u32) -> Result<()> {
        if self.role != Role::Answerer {
            return Err(Error::Unsupported);
        }
        self.send_full(
            now_ms,
            frametype::CONTROL,
            control::ANSWER,
            false,
            &[],
            true,
            false,
            None,
        )?;
        self.state = State::Up;
        Ok(())
    }

    /// Reject the call (answerer): send `REJECT`. Moves to
    /// [`State::Rejected`].
    pub fn reject(&mut self, now_ms: u32, cause: &[u8]) -> Result<()> {
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        if !cause.is_empty() {
            w.put(ie::id::CAUSE, cause)?;
        }
        let len = w.len();
        let mut payload = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload[..len].copy_from_slice(&buf[..len]);
        self.send_full(
            now_ms,
            frametype::IAX,
            iax::REJECT,
            false,
            &payload[..len],
            true,
            false,
            None,
        )?;
        self.state = State::Rejected;
        Ok(())
    }

    /// Hang up the call (either side): send `HANGUP`. Moves to
    /// [`State::Hungup`].
    pub fn hangup(&mut self, now_ms: u32, cause: &[u8]) -> Result<()> {
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        if !cause.is_empty() {
            w.put(ie::id::CAUSE, cause)?;
        }
        let len = w.len();
        let mut payload = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload[..len].copy_from_slice(&buf[..len]);
        self.send_full(
            now_ms,
            frametype::IAX,
            iax::HANGUP,
            false,
            &payload[..len],
            true,
            false,
            None,
        )?;
        self.state = State::Hungup;
        Ok(())
    }

    /// Send a keep-alive `PING`.
    pub fn ping(&mut self, now_ms: u32) -> Result<()> {
        self.send_full(
            now_ms,
            frametype::IAX,
            iax::PING,
            false,
            &[],
            true,
            false,
            None,
        )
    }

    /// Send a lag-request `LAGRQ` (round-trip measurement). The reply
    /// `LAGRP` echoes this timestamp.
    pub fn lagrq(&mut self, now_ms: u32) -> Result<()> {
        self.send_full(
            now_ms,
            frametype::IAX,
            iax::LAGRQ,
            false,
            &[],
            true,
            false,
            None,
        )
    }

    /// Send a voice mini frame carrying `audio` (G.711 mu-law bytes).
    /// Returns the datagram length written into `out`. Best-effort: not
    /// acknowledged or retransmitted. Only valid once the call is up.
    pub fn send_voice(&mut self, now_ms: u32, audio: &[u8], out: &mut [u8]) -> Result<usize> {
        if self.state != State::Up {
            return Err(Error::Unsupported);
        }
        if audio.len() > MAX_VOICE {
            return Err(Error::Overflow);
        }
        let ts = self.ts(now_ms);
        // The first voice frame is a full one, and one more each time the
        // low half of the timestamp starts again: the far end drops mini
        // frames before it (RFC 5456 sections 6.10 and 8.1.2).
        if self.voice_hi != Some((ts >> 16) as u16) {
            if out.len() < frames::FULL_HEADER_LEN + audio.len() {
                return Err(Error::Overflow);
            }
            let seq = self.oseqno;
            let fmt = self.cfg.format;
            if fmt == 0 || fmt > 0x40 {
                return Err(Error::Unsupported);
            }
            self.send_full(
                now_ms,
                frametype::VOICE,
                fmt as u8,
                false,
                audio,
                true,
                false,
                None,
            )?;
            self.voice_hi = Some((ts >> 16) as u16);
            // Straight out, not after what else is queued; it stays on the
            // retransmit list.
            for q in self.sendq.iter_mut() {
                if q.active && q.bytes[8] == seq && q.bytes[10] == frametype::VOICE {
                    q.active = false;
                    out[..q.len].copy_from_slice(&q.bytes[..q.len]);
                    return Ok(q.len);
                }
            }
            return Err(Error::Overflow);
        }
        let header = MiniHeader {
            source_call: self.local_call,
            timestamp: (ts & 0xFFFF) as u16,
        };
        frames::build_mini(out, &header, audio)
    }

    /// Send a text frame (app_rpt's node messages). Reliable. Only once the
    /// call is up.
    pub fn send_text(&mut self, now_ms: u32, text: &[u8]) -> Result<()> {
        let mut b = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        if self.state != State::Up {
            return Err(Error::Unsupported);
        }
        if text.len() >= b.len() {
            return Err(Error::Overflow);
        }
        // Ended with a NUL: Asterisk 22 reads past a text without one.
        b[..text.len()].copy_from_slice(text);
        self.send_full(
            now_ms,
            frametype::TEXT,
            0,
            false,
            &b[..text.len() + 1],
            true,
            false,
            None,
        )
    }

    // --- draining outgoing datagrams -------------------------------------

    /// The next datagram to transmit, copied into `out`, or `None` if there
    /// is nothing to send right now. Call it in a loop after every action
    /// and every [`Self::recv`], and again whenever the clock advances so
    /// due retransmissions go out. Returns the datagram length.
    pub fn drain(&mut self, now_ms: u32, out: &mut [u8]) -> Option<usize> {
        // Freshly queued frames first, in order.
        for q in self.sendq.iter_mut() {
            if q.active {
                let n = q.len.min(out.len());
                out[..n].copy_from_slice(&q.bytes[..n]);
                q.active = false;
                return Some(n);
            }
        }
        // Then a due retransmission (mark it a retransmit in the header).
        for p in self.pending.iter_mut() {
            if p.active && !ts_before(now_ms, p.next_at) {
                if p.retries >= self.cfg.max_retries {
                    p.active = false;
                    self.state = State::Failed;
                    continue;
                }
                p.retries = p.retries.wrapping_add(1);
                p.next_at = now_ms.wrapping_add(self.cfg.retransmit_ms);
                let n = p.len.min(out.len());
                out[..n].copy_from_slice(&p.bytes[..n]);
                // Set the retransmit bit (byte 2, high bit).
                if n >= 3 {
                    out[2] |= 0x80;
                }
                return Some(n);
            }
        }
        None
    }

    /// Whether any reliable frame is still awaiting acknowledgement.
    pub fn has_unacked(&self) -> bool {
        self.pending.iter().any(|p| p.active)
    }

    // --- receiving -------------------------------------------------------

    /// Take one received datagram. Voice media is copied into `media_out`
    /// and reported as [`Recv::Voice`]. After this, call [`Self::drain`] to
    /// flush any `ACK`/`PONG`/`LAGRP`/`VNAK` it queued.
    pub fn recv(&mut self, dg: &[u8], now_ms: u32, media_out: &mut [u8]) -> Recv {
        match frames::classify(dg) {
            Ok(frames::Kind::Full) => self.recv_full(dg, now_ms, media_out),
            Ok(frames::Kind::Mini) => self.recv_mini(dg, media_out),
            _ => Recv::Ignored,
        }
    }

    fn recv_mini(&mut self, dg: &[u8], media_out: &mut [u8]) -> Recv {
        let Ok((h, audio)) = frames::parse_mini(dg) else {
            return Recv::Ignored;
        };
        if self.remote_call != 0 && h.source_call != self.remote_call {
            return Recv::Ignored;
        }
        if self.state != State::Up {
            return Recv::Ignored;
        }
        let n = audio.len().min(media_out.len());
        media_out[..n].copy_from_slice(&audio[..n]);
        Recv::Voice(n)
    }

    fn recv_full(&mut self, dg: &[u8], now_ms: u32, media_out: &mut [u8]) -> Recv {
        let Ok((h, payload)) = frames::parse_full(dg) else {
            return Recv::Ignored;
        };

        // A call token (Asterisk "IAX2 Security"): it comes from call 0,
        // outside any sequence, and the NEW goes again with it.
        if h.frametype == frametype::IAX && h.subclass == iax::CALLTOKEN {
            if self.role == Role::Caller
                && self.state == State::Calling
                && self.remote_call == 0
                && h.dest_call == self.local_call
                && self.tokens < MAX_TOKENS
            {
                if let Ok(Some(t)) = ie::Elements::find(payload, ie::id::CALLTOKEN) {
                    self.tokens += 1;
                    self.pending = [Pending::empty(); PENDING];
                    self.sendq = [Queued::empty(); SEND_QUEUE];
                    self.oseqno = 0;
                    self.iseqno = 0;
                    if self.send_new(now_ms, t.data).is_err() {
                        self.state = State::Failed;
                    }
                }
            }
            return Recv::Ignored;
        }

        // Learn the far end's call number on the first frame that names us:
        // an answerer from the NEW, a caller from the ACCEPT (whose
        // dest_call is our local call).
        if self.remote_call == 0 && (self.role == Role::Answerer || h.dest_call == self.local_call)
        {
            self.remote_call = h.source_call;
        }
        // Once known, a frame from a different call is not ours.
        if self.remote_call != 0 && h.source_call != self.remote_call {
            return Recv::Ignored;
        }
        if h.dest_call != 0 && h.dest_call != self.local_call {
            return Recv::Ignored;
        }

        // Every inbound full frame's iseqno acknowledges our sent frames.
        self.ack_up_to(h.iseqno);

        let is_ack = h.frametype == frametype::IAX && h.subclass == iax::ACK;
        let is_inval = h.frametype == frametype::IAX && h.subclass == iax::INVAL;
        let is_vnak = h.frametype == frametype::IAX && h.subclass == iax::VNAK;

        // ACK and INVAL are not sequenced and are not themselves acked.
        if is_ack {
            return Recv::Acked;
        }
        if is_inval {
            self.state = State::Hungup;
            return Recv::Hungup;
        }
        if is_vnak {
            self.retransmit_all(now_ms);
            return Recv::Ignored;
        }

        // Sequence the frame.
        if h.oseqno == self.iseqno {
            // In order.
            self.iseqno = self.iseqno.wrapping_add(1);
        } else if seq_before(h.oseqno, self.iseqno) {
            // A duplicate of something already seen: re-acknowledge it and
            // do not process again.
            let _ = self.send_ack(now_ms, h.timestamp);
            return Recv::Ignored;
        } else {
            // A gap: ask for a resend and wait.
            let _ = self.send_vnak(now_ms);
            return Recv::Ignored;
        }

        // Acknowledge every ackable in-order frame.
        let _ = self.send_ack(now_ms, h.timestamp);

        self.handle_message(&h, payload, now_ms, media_out)
    }

    fn handle_message(
        &mut self,
        h: &FullHeader,
        payload: &[u8],
        now_ms: u32,
        media_out: &mut [u8],
    ) -> Recv {
        match h.frametype {
            frametype::IAX => match h.subclass {
                iax::NEW => {
                    self.state = State::Ringing;
                    Recv::NewCall
                }
                iax::ACCEPT => {
                    if self.state != State::Up {
                        self.state = State::Accepted;
                    }
                    Recv::Accepted
                }
                iax::REJECT | iax::REGREJ => {
                    self.state = State::Rejected;
                    Recv::Rejected
                }
                iax::HANGUP => {
                    self.state = State::Hungup;
                    Recv::Hungup
                }
                iax::AUTHREQ => {
                    self.on_authreq(payload, now_ms);
                    Recv::AuthChallenged
                }
                iax::AUTHREP => self.verify_authrep(payload),
                iax::PING | iax::POKE => {
                    // Reply with a PONG (reliable).
                    let _ = self.send_full(
                        now_ms,
                        frametype::IAX,
                        iax::PONG,
                        false,
                        &[],
                        true,
                        false,
                        Some(h.timestamp),
                    );
                    Recv::Ping
                }
                iax::PONG => Recv::Pong,
                iax::LAGRQ => {
                    // Reply with a LAGRP echoing the request's timestamp so
                    // the far end can measure the round trip.
                    let _ = self.send_full(
                        now_ms,
                        frametype::IAX,
                        iax::LAGRP,
                        false,
                        &[],
                        true,
                        false,
                        Some(h.timestamp),
                    );
                    Recv::Ignored
                }
                iax::LAGRP => {
                    let rtt = self.ts(now_ms).wrapping_sub(h.timestamp);
                    Recv::Lag(rtt)
                }
                _ => Recv::Ignored,
            },
            frametype::CONTROL => match h.subclass {
                control::ANSWER => {
                    self.state = State::Up;
                    Recv::Answered
                }
                control::HANGUP => {
                    self.state = State::Hungup;
                    Recv::Hungup
                }
                control::RINGING | control::PROGRESS | control::PROCEEDING => Recv::Ringing,
                _ => Recv::Ignored,
            },
            frametype::VOICE => {
                let n = payload.len().min(media_out.len());
                media_out[..n].copy_from_slice(&payload[..n]);
                Recv::Voice(n)
            }
            frametype::TEXT => {
                let end = payload.iter().rposition(|&b| b != 0).map_or(0, |i| i + 1);
                let n = end.min(media_out.len());
                media_out[..n].copy_from_slice(&payload[..n]);
                Recv::Text(n)
            }
            _ => Recv::Ignored,
        }
    }

    fn on_authreq(&mut self, payload: &[u8], now_ms: u32) {
        // Keep the challenge; if we have a password, answer it.
        if let Ok(Some(ch)) = ie::Elements::find(payload, ie::id::CHALLENGE) {
            let n = ch.data.len().min(self.challenge.len());
            self.challenge[..n].copy_from_slice(&ch.data[..n]);
            self.challenge_len = n;
        }
        if self.password_len == 0 {
            return;
        }
        let mut hex = [0u8; 32];
        crate::md5::challenge_response(
            &self.challenge[..self.challenge_len],
            &self.password[..self.password_len],
            &mut hex,
        );
        let mut buf = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        let mut w = Writer::new(&mut buf);
        if w.put(ie::id::MD5_RESULT, &hex).is_err() {
            return;
        }
        let len = w.len();
        let mut payload_out = [0u8; MAX_CTRL - frames::FULL_HEADER_LEN];
        payload_out[..len].copy_from_slice(&buf[..len]);
        let _ = self.send_full(
            now_ms,
            frametype::IAX,
            iax::AUTHREP,
            false,
            &payload_out[..len],
            true,
            false,
            None,
        );
        self.state = State::Authenticating;
    }

    /// Answerer: check an `AUTHREP`'s MD5 response against the challenge we
    /// issued and our stored password. The caller should accept and answer
    /// on [`Recv::Authenticated`], or reject on [`Recv::AuthFailed`].
    fn verify_authrep(&mut self, payload: &[u8]) -> Recv {
        if self.password_len == 0 || self.challenge_len == 0 {
            return Recv::AuthFailed;
        }
        let Ok(Some(got)) = ie::Elements::find(payload, ie::id::MD5_RESULT) else {
            return Recv::AuthFailed;
        };
        let mut expect = [0u8; 32];
        crate::md5::challenge_response(
            &self.challenge[..self.challenge_len],
            &self.password[..self.password_len],
            &mut expect,
        );
        if got.data == expect {
            Recv::Authenticated
        } else {
            Recv::AuthFailed
        }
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
}

/// Is sequence number `a` strictly before `b` in the 8-bit wrapping space?
fn seq_before(a: u8, b: u8) -> bool {
    (b.wrapping_sub(a) as i8) > 0
}

/// Is timestamp `a` before `b` (32-bit wrapping)?
fn ts_before(a: u32, b: u32) -> bool {
    (a.wrapping_sub(b) as i32) < 0
}
