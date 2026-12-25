//! A clean-session MQTT subscriber as a state machine, with keep-alive and
//! reconnect backoff. It owns no socket and no clock: the firmware opens
//! and closes the TCP/TLS connection and passes a monotonic second count.
//!
//! The firmware loop is:
//!
//! 1. [`Client::start`] once.
//! 2. Each time round, call [`Client::service`] with the current second
//!    and a scratch buffer. It returns an [`Action`]:
//!    - [`Action::Open`]: open the socket to the broker, then call
//!      [`Client::socket_opened`].
//!    - [`Action::Send`]: write `out[..n]` to the socket.
//!    - [`Action::Close`]: close the socket, then call
//!      [`Client::socket_closed`].
//!    - [`Action::Wait`]: nothing to do for up to this many seconds.
//! 3. When bytes arrive, call [`Client::received`]; it parses whole
//!    packets, drives the state, and hands each PUBLISH to the callback.
//! 4. If the socket drops on its own (error, remote close), call
//!    [`Client::socket_closed`].
//!
//! Keep-alive: once subscribed, the client sends PINGREQ after half the
//! keep-alive interval of quiet and closes the connection if no PINGRESP
//! (or any packet) comes back within another half. CONNACK and SUBACK have
//! their own timeout. Each close schedules a retry after a backoff that
//! doubles up to a cap (with a little jitter), and resets once a
//! subscription succeeds.

use crate::packet::{self, Incoming};

/// Seconds to wait for a CONNACK or a SUBACK before giving up.
pub const ACK_TIMEOUT_S: u32 = 20;
/// Shortest reconnect backoff.
pub const BACKOFF_MIN_S: u32 = 5;
/// Longest reconnect backoff.
pub const BACKOFF_MAX_S: u32 = 300;
/// Keep-alive values are clamped to at least this (seconds).
pub const KEEP_ALIVE_MIN: u16 = 10;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum State {
    /// Socket closed, waiting for `retry_at` to open it.
    Waiting,
    /// Socket open, CONNECT not yet sent.
    SendConnect,
    /// CONNECT sent, waiting for CONNACK (until `deadline`).
    AwaitConnAck,
    /// CONNACK good, SUBSCRIBE not yet sent.
    SendSubscribe,
    /// SUBSCRIBE sent, waiting for SUBACK (until `deadline`).
    AwaitSubAck,
    /// Subscribed; keeping alive.
    Ready,
}

/// What the firmware should do now (see the module docs).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Action {
    /// Open the socket to the broker, then call [`Client::socket_opened`].
    Open,
    /// Write `out[..0..n]` to the socket.
    Send(usize),
    /// Close the socket, then call [`Client::socket_closed`].
    Close,
    /// Nothing to do for up to this many seconds (call `service` again
    /// then, or sooner if bytes arrive).
    Wait(u32),
}

/// An MQTT subscriber: it borrows its client id and topic filter.
pub struct Client<'a> {
    client_id: &'a str,
    topic: &'a str,
    keep_alive: u16,
    state: State,
    packet_id: u16,
    last_tx: u32,
    deadline: u32,
    retry_at: u32,
    backoff: u32,
    ping_outstanding: bool,
    fail: bool,
    rng: u32,
    subscribed: bool,
}

impl<'a> Client<'a> {
    /// A subscriber for `topic`, announcing `client_id` (may be empty),
    /// keeping alive every `keep_alive` seconds (clamped up to
    /// [`KEEP_ALIVE_MIN`]). `seed` from the radio's random source spreads
    /// the reconnect jitter; it never needs to be unique.
    pub const fn new(client_id: &'a str, topic: &'a str, keep_alive: u16, seed: u32) -> Client<'a> {
        let ka = if keep_alive < KEEP_ALIVE_MIN {
            KEEP_ALIVE_MIN
        } else {
            keep_alive
        };
        Client {
            client_id,
            topic,
            keep_alive: ka,
            state: State::Waiting,
            packet_id: 0,
            last_tx: 0,
            deadline: 0,
            retry_at: 0,
            backoff: BACKOFF_MIN_S,
            ping_outstanding: false,
            fail: false,
            rng: seed,
            subscribed: false,
        }
    }

    /// Begin: the first connection attempt may start at once.
    pub fn start(&mut self, now: u32) {
        self.state = State::Waiting;
        self.retry_at = now;
        self.backoff = BACKOFF_MIN_S;
        self.fail = false;
        self.subscribed = false;
        self.ping_outstanding = false;
    }

    /// True once the subscription is confirmed.
    pub fn is_ready(&self) -> bool {
        self.state == State::Ready
    }

    /// True while a socket should be open (anything but waiting to retry).
    pub fn is_connected(&self) -> bool {
        self.state != State::Waiting
    }

    fn rand(&mut self, below: u32) -> u32 {
        // xorshift32; a zero seed is nudged so it still moves.
        let mut x = if self.rng == 0 { 0x9E37_79B9 } else { self.rng };
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        self.rng = x;
        if below == 0 {
            0
        } else {
            x % below
        }
    }

    /// The firmware has opened the socket; CONNECT goes out next
    /// [`Client::service`].
    pub fn socket_opened(&mut self, _now: u32) {
        self.state = State::SendConnect;
        self.fail = false;
        self.ping_outstanding = false;
    }

    /// The socket closed (the client asked to, an error, or the remote
    /// end): schedule a retry after a growing backoff.
    pub fn socket_closed(&mut self, now: u32) {
        let jitter = self.rand(self.backoff / 2 + 1);
        self.retry_at = now.wrapping_add(self.backoff).wrapping_add(jitter);
        self.backoff = (self.backoff * 2).min(BACKOFF_MAX_S);
        self.state = State::Waiting;
        self.fail = false;
        self.subscribed = false;
        self.ping_outstanding = false;
    }

    /// Decide what to do now, writing any outgoing packet into `out`.
    pub fn service(&mut self, now: u32, out: &mut [u8]) -> Action {
        if self.fail {
            return Action::Close;
        }
        match self.state {
            State::Waiting => {
                if reached(now, self.retry_at) {
                    Action::Open
                } else {
                    Action::Wait(self.retry_at.wrapping_sub(now))
                }
            }
            State::SendConnect => match packet::connect(out, self.client_id, self.keep_alive) {
                Ok(n) => {
                    self.state = State::AwaitConnAck;
                    self.last_tx = now;
                    self.deadline = now.wrapping_add(ACK_TIMEOUT_S);
                    Action::Send(n)
                }
                Err(_) => Action::Close,
            },
            State::AwaitConnAck => self.await_or_timeout(now),
            State::SendSubscribe => {
                self.packet_id = self.packet_id.wrapping_add(1);
                if self.packet_id == 0 {
                    self.packet_id = 1;
                }
                match packet::subscribe(out, self.packet_id, self.topic) {
                    Ok(n) => {
                        self.state = State::AwaitSubAck;
                        self.last_tx = now;
                        self.deadline = now.wrapping_add(ACK_TIMEOUT_S);
                        Action::Send(n)
                    }
                    Err(_) => Action::Close,
                }
            }
            State::AwaitSubAck => self.await_or_timeout(now),
            State::Ready => self.keep_alive(now, out),
        }
    }

    fn await_or_timeout(&mut self, now: u32) -> Action {
        if reached(now, self.deadline) {
            Action::Close
        } else {
            Action::Wait(self.deadline.wrapping_sub(now))
        }
    }

    fn keep_alive(&mut self, now: u32, out: &mut [u8]) -> Action {
        let half = u32::from(self.keep_alive).max(2) / 2;
        if self.ping_outstanding {
            if reached(now, self.deadline) {
                return Action::Close; // no PINGRESP in time
            }
            return Action::Wait(self.deadline.wrapping_sub(now));
        }
        let quiet = now.wrapping_sub(self.last_tx);
        if quiet >= half {
            match packet::pingreq(out) {
                Ok(n) => {
                    self.ping_outstanding = true;
                    self.last_tx = now;
                    self.deadline = now.wrapping_add(half.max(1));
                    Action::Send(n)
                }
                Err(_) => Action::Close,
            }
        } else {
            Action::Wait(half - quiet)
        }
    }

    /// Feed received bytes. Parses every whole packet at the front of
    /// `buf`, drives the state, and calls `on_publish(topic, payload)` for
    /// each PUBLISH. Returns the number of bytes consumed; keep the rest
    /// and call again with more. `Err`: the stream is malformed; the
    /// caller should close the socket (then [`Client::socket_closed`]).
    pub fn received<F>(
        &mut self,
        now: u32,
        buf: &[u8],
        mut on_publish: F,
    ) -> Result<usize, packet::Error>
    where
        F: FnMut(&str, &[u8]),
    {
        let mut used = 0;
        loop {
            let rest = buf.get(used..).unwrap_or(&[]);
            match packet::decode(rest) {
                Ok(None) => break,
                Ok(Some((pkt, n))) => {
                    used += n;
                    self.on_packet(now, pkt, &mut on_publish);
                    if self.fail {
                        break;
                    }
                }
                Err(e) => return Err(e),
            }
        }
        Ok(used)
    }

    fn on_packet<F>(&mut self, _now: u32, pkt: Incoming<'_>, on_publish: &mut F)
    where
        F: FnMut(&str, &[u8]),
    {
        match pkt {
            Incoming::ConnAck { code, .. } => {
                if self.state == State::AwaitConnAck {
                    if code == 0 {
                        self.state = State::SendSubscribe;
                    } else {
                        self.fail = true;
                    }
                }
            }
            Incoming::SubAck { packet_id, code } => {
                if self.state == State::AwaitSubAck && packet_id == self.packet_id {
                    if code & 0x80 != 0 {
                        self.fail = true;
                    } else {
                        self.state = State::Ready;
                        self.subscribed = true;
                        self.backoff = BACKOFF_MIN_S; // a good session resets it
                    }
                }
            }
            Incoming::Publish { topic, payload, .. } => {
                // Accept messages only once subscribed.
                if self.state == State::Ready {
                    on_publish(topic, payload);
                }
            }
            Incoming::PingResp => {
                self.ping_outstanding = false;
            }
            Incoming::UnsubAck { .. } => {}
        }
    }
}

/// Is `a` at or after `b` on a wrapping seconds clock?
fn reached(a: u32, b: u32) -> bool {
    (a.wrapping_sub(b) as i32) >= 0
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reached_wraps() {
        assert!(reached(10, 10));
        assert!(reached(11, 10));
        assert!(!reached(9, 10));
        assert!(reached(5, u32::MAX)); // 5 is after MAX
    }
}
