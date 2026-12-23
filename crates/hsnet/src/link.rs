//! A protocol-agnostic reflector link: the connect / keep-alive / timeout /
//! reconnect / give-up state machine and its timers, with no bytes of its
//! own. A network module (P25, NXDN, YSF) owns a [`Link`], feeds it the
//! clock and whether the socket can reach the reflector, and turns each
//! [`Action`] it returns into that network's actual packet; incoming packets
//! are reported back with [`Link::heard`] and [`Link::accepted`].
//!
//! The shape follows the open reflector networks framed in this crate: the
//! client logs in by sending a poll, the reflector answers by echoing it
//! (the accept), and the client keeps the link alive by sending the poll
//! again well inside the reflector's session timeout; there is no separate
//! keep-alive packet. So [`Action::Connect`] and [`Action::KeepAlive`] are
//! both "send the poll"; a module may build the same bytes for either.
//!
//! Timing here is the *client's* choice (the reflector's session timeout is
//! the only server-side number the sources give, e.g. 120 s for the
//! Vexillum networks; see the module docs): a keep-alive every
//! [`Timers::keepalive_ms`], the link taken as lost after
//! [`Timers::silent_ms`] with nothing from the reflector, a connect retried
//! up to [`Timers::tries`] times [`Timers::answer_ms`] apart, then a backoff
//! that doubles to [`Timers::backoff_max_ms`], and, after
//! [`Timers::give_up_cycles`] failed connect cycles in a row, giving up until
//! the caller asks again.
//!
//! Ticks are milliseconds in a free-running `u32`; every elapsed-time test
//! uses `wrapping_sub`, so the machine never panics and survives the counter
//! wrapping (about every 49 days).

/// The timers a [`Link`] runs on. All are in milliseconds except the two
/// counts.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Timers {
    /// How long to wait for the reflector to accept a poll before trying
    /// again.
    pub answer_ms: u32,
    /// Connect polls sent (answer_ms apart) before backing off. At least 1.
    pub tries: u32,
    /// How often to re-send the poll while linked (the keep-alive).
    pub keepalive_ms: u32,
    /// Nothing from the reflector for this long: the link is lost.
    pub silent_ms: u32,
    /// The first wait before trying again after a failure.
    pub backoff_ms: u32,
    /// The backoff never grows past this.
    pub backoff_max_ms: u32,
    /// Failed connect cycles in a row before giving up (0: never give up,
    /// keep retrying at the capped backoff forever).
    pub give_up_cycles: u32,
}

impl Timers {
    /// Sensible defaults for a reflector with a 120 s session timeout: a
    /// keep-alive every 5 s, lost after 30 s of silence, three connect
    /// tries 2 s apart, backoff 5 s doubling to 60 s, give up after 10
    /// cycles.
    pub const fn reflector_defaults() -> Self {
        Timers {
            answer_ms: 2_000,
            tries: 3,
            keepalive_ms: 5_000,
            silent_ms: 30_000,
            backoff_ms: 5_000,
            backoff_max_ms: 60_000,
            give_up_cycles: 10,
        }
    }
}

/// Where a link is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum State {
    /// Not wanted.
    Off,
    /// Wanted, but the socket cannot reach the reflector (Wi-Fi down, no
    /// address).
    NoNet,
    /// Polls sent, waiting to be accepted.
    Connecting,
    /// Linked.
    Up,
    /// A failure; waiting for the backoff before trying again.
    Waiting,
    /// Too many failures in a row: not trying again until the caller asks
    /// afresh with [`Link::want`]`(true)` or [`Link::retarget`].
    GaveUp,
}

/// Why the link last failed, for a status line.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Why {
    /// No failure yet.
    None,
    /// The reflector never accepted the poll.
    NoAnswer,
    /// The reflector accepted us but then went silent.
    Silent,
    /// The reflector refused the poll ([`Link::refused`]).
    Refused,
}

/// What the caller should do now. The caller sends the matching packet (or
/// nothing) and calls [`Link::poll`] again until it returns [`Action::None`].
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Action {
    /// Send nothing this tick.
    None,
    /// Send the login poll.
    Connect,
    /// Send the login poll again (keep-alive).
    KeepAlive,
    /// Send the unlink packet (the link is being dropped).
    Disconnect,
}

/// The link state machine. Build it with [`Link::new`], then each tick call
/// [`Link::poll`] until it returns [`Action::None`], sending the packet each
/// non-`None` action asks for. Report the reflector's packets with
/// [`Link::heard`] and an accept with [`Link::accepted`].
#[derive(Debug, Clone)]
pub struct Link {
    timers: Timers,
    state: State,
    want: bool,
    sent_at: u32,
    heard_at: u32,
    retry_at: u32,
    backoff: u32,
    tries: u32,
    cycles: u32,
    why: Why,
    /// Connects accepted.
    pub connects: u32,
    /// Keep-alives sent.
    pub keepalives: u32,
    /// Links lost or refused.
    pub losses: u32,
}

impl Link {
    /// A link that starts off. `give_up_cycles` 0 and `tries` 0 are treated
    /// as "never give up" and "one try".
    pub fn new(timers: Timers) -> Self {
        Link {
            timers,
            state: State::Off,
            want: false,
            sent_at: 0,
            heard_at: 0,
            retry_at: 0,
            backoff: timers.backoff_ms,
            tries: 0,
            cycles: 0,
            why: Why::None,
            connects: 0,
            keepalives: 0,
            losses: 0,
        }
    }

    /// The current state.
    pub fn state(&self) -> State {
        self.state
    }

    /// Why the link last failed.
    pub fn why(&self) -> Why {
        self.why
    }

    /// True while linked.
    pub fn is_up(&self) -> bool {
        self.state == State::Up
    }

    /// Ask for the link on or off. Turning it on from `GaveUp` or any other
    /// state starts a fresh set of tries at once; turning it off makes the
    /// next [`Link::poll`] send the unlink if a link was up or being made.
    ///
    /// To move to a different reflector or room, turn the link off, pump
    /// [`Link::poll`] once with the network up so the unlink goes to the old
    /// target, change the target in the network module, then turn it on
    /// again.
    pub fn want(&mut self, on: bool) {
        if on && !self.want {
            self.fresh();
        }
        self.want = on;
    }

    fn fresh(&mut self) {
        self.backoff = self.timers.backoff_ms;
        self.tries = 0;
        self.cycles = 0;
        self.why = Why::None;
        if self.state == State::GaveUp {
            self.state = State::Off;
        }
    }

    /// Report any packet from the reflector (keeps the link alive).
    pub fn heard(&mut self, now: u32) {
        self.heard_at = now;
    }

    /// Report that the reflector accepted our poll (it echoed it back).
    pub fn accepted(&mut self, now: u32) {
        if self.state == State::Connecting {
            self.state = State::Up;
            self.heard_at = now;
            self.sent_at = now;
            self.tries = 0;
            self.cycles = 0;
            self.backoff = self.timers.backoff_ms;
            self.why = Why::None;
            self.connects = self.connects.wrapping_add(1);
        } else if self.state == State::Up {
            self.heard_at = now;
        }
    }

    /// Report that the reflector refused our poll.
    pub fn refused(&mut self, now: u32) {
        if matches!(self.state, State::Connecting | State::Up) {
            self.losses = self.losses.wrapping_add(1);
            self.fail(now, Why::Refused);
        }
    }

    fn fail(&mut self, now: u32, why: Why) {
        self.why = why;
        self.cycles = self.cycles.wrapping_add(1);
        if self.timers.give_up_cycles != 0 && self.cycles >= self.timers.give_up_cycles {
            self.state = State::GaveUp;
            return;
        }
        self.state = State::Waiting;
        self.retry_at = now.wrapping_add(self.backoff);
        let doubled = self.backoff.saturating_mul(2);
        self.backoff = if doubled > self.timers.backoff_max_ms {
            self.timers.backoff_max_ms
        } else {
            doubled
        };
    }

    fn send_connect(&mut self, now: u32) -> Action {
        self.state = State::Connecting;
        self.sent_at = now;
        self.tries = self.tries.wrapping_add(1);
        Action::Connect
    }

    /// Advance the machine. `net` is true while the socket can reach the
    /// reflector. Returns the one [`Action`] to take this tick; call again
    /// until it returns [`Action::None`].
    pub fn poll(&mut self, now: u32, net: bool) -> Action {
        // Wanted off: drop a live or forming link, then idle.
        if !self.want {
            if net && matches!(self.state, State::Up | State::Connecting) {
                self.state = State::Off;
                return Action::Disconnect;
            }
            self.state = State::Off;
            return Action::None;
        }

        if !net {
            if self.state == State::Up {
                self.losses = self.losses.wrapping_add(1);
            }
            // A backoff wait and a give-up both survive the network going
            // away; everything else parks at NoNet.
            if !matches!(self.state, State::Waiting | State::GaveUp) {
                self.state = State::NoNet;
            }
            return Action::None;
        }

        match self.state {
            State::GaveUp => Action::None,
            State::Off | State::NoNet => {
                self.tries = 0;
                self.send_connect(now)
            }
            State::Connecting => {
                if now.wrapping_sub(self.sent_at) < self.timers.answer_ms {
                    return Action::None;
                }
                let tries = self.timers.tries.max(1);
                if self.tries < tries {
                    return self.send_connect(now);
                }
                self.fail(now, Why::NoAnswer);
                Action::None
            }
            State::Up => {
                if now.wrapping_sub(self.heard_at) >= self.timers.silent_ms {
                    self.losses = self.losses.wrapping_add(1);
                    self.fail(now, Why::Silent);
                    return Action::None;
                }
                if now.wrapping_sub(self.sent_at) >= self.timers.keepalive_ms {
                    self.sent_at = now;
                    self.keepalives = self.keepalives.wrapping_add(1);
                    return Action::KeepAlive;
                }
                Action::None
            }
            State::Waiting => {
                if now.wrapping_sub(self.retry_at) < u32::MAX / 2 {
                    // retry_at has passed (now is at or after it)
                    self.tries = 0;
                    self.send_connect(now)
                } else {
                    Action::None
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn t() -> Timers {
        // Short, exact numbers for the tests.
        Timers {
            answer_ms: 1000,
            tries: 3,
            keepalive_ms: 5000,
            silent_ms: 20000,
            backoff_ms: 4000,
            backoff_max_ms: 16000,
            give_up_cycles: 3,
        }
    }

    #[test]
    fn connect_accept_then_keepalive() {
        let mut l = Link::new(t());
        l.want(true);
        assert_eq!(l.poll(0, true), Action::Connect);
        assert_eq!(l.state(), State::Connecting);
        // No answer yet, within answer window: nothing.
        assert_eq!(l.poll(500, true), Action::None);
        // Reflector accepts.
        l.accepted(600);
        assert_eq!(l.state(), State::Up);
        assert_eq!(l.connects, 1);
        // Before keepalive interval: nothing.
        assert_eq!(l.poll(2000, true), Action::None);
        // After keepalive interval from the accept.
        assert_eq!(l.poll(5700, true), Action::KeepAlive);
        assert_eq!(l.keepalives, 1);
        // A reflector packet refreshes the silence timer.
        l.heard(6000);
        assert_eq!(l.poll(6001, true), Action::None);
    }

    #[test]
    fn retries_then_backs_off_on_no_answer() {
        let mut l = Link::new(t());
        l.want(true);
        assert_eq!(l.poll(0, true), Action::Connect); // try 1
        assert_eq!(l.poll(1000, true), Action::Connect); // try 2 (answer_ms elapsed)
        assert_eq!(l.poll(2000, true), Action::Connect); // try 3
        assert_eq!(l.poll(3000, true), Action::None); // out of tries -> Waiting
        assert_eq!(l.state(), State::Waiting);
        assert_eq!(l.why(), Why::NoAnswer);
        // Backoff is 4000 from the fail at t=3000 -> retry at 7000.
        assert_eq!(l.poll(6999, true), Action::None);
        assert_eq!(l.poll(7000, true), Action::Connect);
    }

    #[test]
    fn lost_link_when_reflector_goes_silent() {
        let mut l = Link::new(t());
        l.want(true);
        l.poll(0, true);
        l.accepted(100);
        l.heard(100);
        // While silent the client keeps sending keep-alives (every 5000 ms)
        // until the silence timeout is reached.
        assert_eq!(l.poll(5200, true), Action::KeepAlive);
        assert_eq!(l.poll(10300, true), Action::KeepAlive);
        // Just before the 20000 ms silence cutoff from last heard: still a
        // keep-alive, not yet lost.
        assert_eq!(l.poll(20099, true), Action::KeepAlive);
        // At the cutoff (now - heard_at == 20000): lost.
        assert_eq!(l.poll(20100, true), Action::None);
        assert_eq!(l.state(), State::Waiting);
        assert_eq!(l.why(), Why::Silent);
        assert!(l.losses >= 1);
    }

    #[test]
    fn give_up_after_repeated_failures() {
        let mut l = Link::new(t());
        l.want(true);
        // Each cycle: 3 connects then fail. give_up_cycles = 3.
        let mut now = 0u32;
        for _cycle in 0..3 {
            // drain tries
            loop {
                let a = l.poll(now, true);
                now += 1000;
                if a == Action::None {
                    break;
                }
            }
            if l.state() == State::GaveUp {
                break;
            }
            // jump past the backoff
            now += 100_000;
        }
        assert_eq!(l.state(), State::GaveUp);
        // Stays given up.
        assert_eq!(l.poll(now + 1_000_000, true), Action::None);
        assert_eq!(l.state(), State::GaveUp);
        // Asking afresh restarts it.
        l.want(false);
        l.want(true);
        assert_eq!(l.poll(now + 2_000_000, true), Action::Connect);
    }

    #[test]
    fn disconnect_when_wanted_off() {
        let mut l = Link::new(t());
        l.want(true);
        l.poll(0, true);
        l.accepted(10);
        l.want(false);
        assert_eq!(l.poll(20, true), Action::Disconnect);
        assert_eq!(l.state(), State::Off);
        assert_eq!(l.poll(30, true), Action::None);
    }

    #[test]
    fn no_net_parks_and_resumes() {
        let mut l = Link::new(t());
        l.want(true);
        l.poll(0, true);
        l.accepted(10);
        // Network drops.
        assert_eq!(l.poll(20, false), Action::None);
        assert_eq!(l.state(), State::NoNet);
        // Comes back -> connect again.
        assert_eq!(l.poll(30, true), Action::Connect);
    }

    #[test]
    fn move_to_new_target_unlinks_then_reconnects() {
        // The documented way to change reflector: off, pump the unlink, on.
        let mut l = Link::new(t());
        l.want(true);
        l.poll(0, true);
        l.accepted(10);
        assert!(l.is_up());
        l.want(false);
        assert_eq!(l.poll(20, true), Action::Disconnect);
        // (module changes its target address here)
        l.want(true);
        assert_eq!(l.poll(30, true), Action::Connect);
    }

    #[test]
    fn time_wrap_does_not_panic_or_fire_early() {
        let mut l = Link::new(t());
        l.want(true);
        let near = u32::MAX - 100;
        l.poll(near, true);
        l.accepted(near + 10);
        // Tick wraps past zero; keepalive interval not yet elapsed.
        assert_eq!(
            l.poll(near.wrapping_add(10).wrapping_add(100), true),
            Action::None
        );
        // Now the keepalive interval has elapsed across the wrap.
        assert_eq!(
            l.poll(near.wrapping_add(10).wrapping_add(5000), true),
            Action::KeepAlive
        );
    }
}
