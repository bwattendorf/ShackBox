//! Web page PTT gate for ShackBox.
//!
//! The radio's Wi-Fi page may one day key the transmitter. This gate is
//! the part between the page and the transmit code: it decides whether
//! the page is asking for transmit right now, and the firmware's transmit
//! code still checks the transmit switch, the power cap, the SWR trip and
//! the watchdog before anything keys. The gate:
//!
//! - knows only a key made from the password (`key_from_password`, salted
//!   SHA-256), never the password itself;
//! - logs a page in by challenge and response: the radio gives a random
//!   challenge (16 bytes from the caller's random source), the page sends
//!   HMAC-SHA256(key, "SBX-LOGIN" | challenge); the password never
//!   crosses the network;
//! - takes commands (keep-alive, PTT on, PTT off, log out) only with a
//!   counter higher than the last one and a MAC, HMAC-SHA256(key,
//!   "SBX-CMD" | challenge | counter | op) cut to 16 bytes, so a captured
//!   command cannot be replayed and another page cannot forge one;
//! - drops PTT when no command has come for the heartbeat time (the
//!   connection or the page is gone) and when PTT has been on for the
//!   longest key-down time, and asks for a fresh PTT on after either;
//! - locks logins out for a while after five wrong responses in a row.
//!
//! What it does not do: encrypt anything (the page's audio and the
//! commands' contents are visible on the Wi-Fi), or protect against
//! someone who knows the password. `no_std`, no allocation, no floats.
//! Times are milliseconds from any steady clock.
#![cfg_attr(not(test), no_std)]

pub mod sha256;

use sha256::{hmac, same};

/// Wrong login responses in a row before a lockout.
pub const MAX_TRIES: u32 = 5;
/// Length of a command MAC.
pub const MAC_LEN: usize = 16;

/// A command from the page.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Op {
    KeepAlive,
    PttOn,
    PttOff,
    Logout,
}

impl Op {
    pub fn code(self) -> u8 {
        match self {
            Op::KeepAlive => 0,
            Op::PttOn => 1,
            Op::PttOff => 2,
            Op::Logout => 3,
        }
    }
    pub fn from_code(c: u8) -> Option<Op> {
        Some(match c {
            0 => Op::KeepAlive,
            1 => Op::PttOn,
            2 => Op::PttOff,
            3 => Op::Logout,
            _ => return None,
        })
    }
}

/// Why something was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Refused {
    /// No password set: the page can never transmit.
    NoPassword,
    /// Too many wrong logins: wait.
    LockedOut,
    /// No challenge given, or it was used or replaced.
    NoChallenge,
    /// Wrong response or MAC.
    Wrong,
    /// Not logged in.
    NotLoggedIn,
    /// Counter not above the last one (a replay or an old command).
    OldCounter,
    /// Unknown operation.
    BadOp,
}

/// The key the gate keeps: SHA-256 of "SBX-PTT-KEY", the salt and the
/// password. Keep this (and the salt) in the settings, not the password.
pub fn key_from_password(salt: &[u8; 16], password: &[u8]) -> [u8; 32] {
    let mut s = sha256::Sha256::new();
    s.update(b"SBX-PTT-KEY");
    s.update(salt);
    s.update(password);
    s.finish()
}

/// The login response a page must send for a challenge.
pub fn login_response(key: &[u8; 32], challenge: &[u8; 16]) -> [u8; 32] {
    hmac(key, &[b"SBX-LOGIN", challenge])
}

/// The MAC of a command.
pub fn command_mac(key: &[u8; 32], challenge: &[u8; 16], counter: u32, op: Op) -> [u8; MAC_LEN] {
    let full = hmac(
        key,
        &[b"SBX-CMD", challenge, &counter.to_le_bytes(), &[op.code()]],
    );
    let mut m = [0u8; MAC_LEN];
    m.copy_from_slice(full.get(..MAC_LEN).unwrap_or(&[0; MAC_LEN]));
    m
}

/// The gate.
pub struct Gate {
    key: Option<[u8; 32]>,
    heartbeat_ms: u32,
    max_key_ms: u32,
    lockout_ms: u32,
    challenge: Option<[u8; 16]>,
    logged_in: bool,
    counter: u32,
    last_seen: u32,
    ptt: bool,
    key_start: u32,
    wrong: u32,
    locked_until: Option<u32>,
}

const fn clamp(v: u32, lo: u32, hi: u32) -> u32 {
    if v < lo {
        lo
    } else if v > hi {
        hi
    } else {
        v
    }
}

fn since(now: u32, then: u32) -> u32 {
    now.wrapping_sub(then)
}

impl Gate {
    /// `heartbeat_ms` (200..10000): PTT drops this long after the last
    /// command; `max_key_ms` (1000..600000): the longest key-down;
    /// `lockout_ms`: the wait after five wrong logins.
    pub const fn new(
        key: Option<[u8; 32]>,
        heartbeat_ms: u32,
        max_key_ms: u32,
        lockout_ms: u32,
    ) -> Self {
        Gate {
            key,
            heartbeat_ms: clamp(heartbeat_ms, 200, 10_000),
            max_key_ms: clamp(max_key_ms, 1000, 600_000),
            lockout_ms,
            challenge: None,
            logged_in: false,
            counter: 0,
            last_seen: 0,
            ptt: false,
            key_start: 0,
            wrong: 0,
            locked_until: None,
        }
    }

    /// A new password key (or none): everyone is logged out.
    pub fn set_key(&mut self, key: Option<[u8; 32]>) {
        self.key = key;
        self.end();
    }

    fn end(&mut self) {
        self.challenge = None;
        self.logged_in = false;
        self.ptt = false;
    }

    fn locked(&mut self, now: u32) -> bool {
        match self.locked_until {
            Some(t) if (now.wrapping_sub(t) as i32) < 0 => true,
            Some(_) => {
                self.locked_until = None;
                self.wrong = 0;
                false
            }
            None => false,
        }
    }

    /// Start a login with 16 random bytes (from the radio's random
    /// source); any session in progress ends. Returns the challenge to
    /// send to the page.
    pub fn challenge(&mut self, now: u32, random: [u8; 16]) -> Result<[u8; 16], Refused> {
        if self.key.is_none() {
            return Err(Refused::NoPassword);
        }
        if self.locked(now) {
            return Err(Refused::LockedOut);
        }
        self.end();
        self.challenge = Some(random);
        Ok(random)
    }

    /// The page's response to the challenge.
    pub fn login(&mut self, now: u32, response: &[u8; 32]) -> Result<(), Refused> {
        let key = self.key.ok_or(Refused::NoPassword)?;
        if self.locked(now) {
            return Err(Refused::LockedOut);
        }
        let ch = self.challenge.ok_or(Refused::NoChallenge)?;
        if self.logged_in {
            return Err(Refused::NoChallenge);
        }
        if same(&login_response(&key, &ch), response) {
            self.logged_in = true;
            self.counter = 0;
            self.last_seen = now;
            self.wrong = 0;
            Ok(())
        } else {
            self.wrong += 1;
            // A wrong response uses the challenge up.
            self.challenge = None;
            if self.wrong >= MAX_TRIES {
                self.locked_until = Some(now.wrapping_add(self.lockout_ms));
            }
            Err(Refused::Wrong)
        }
    }

    /// A command from the page.
    pub fn command(
        &mut self,
        now: u32,
        counter: u32,
        op: u8,
        mac: &[u8; MAC_LEN],
    ) -> Result<(), Refused> {
        let key = self.key.ok_or(Refused::NoPassword)?;
        let ch = self.challenge.ok_or(Refused::NotLoggedIn)?;
        if !self.logged_in {
            return Err(Refused::NotLoggedIn);
        }
        let op = Op::from_code(op).ok_or(Refused::BadOp)?;
        if !same(&command_mac(&key, &ch, counter, op), mac) {
            return Err(Refused::Wrong);
        }
        if counter <= self.counter {
            return Err(Refused::OldCounter);
        }
        self.counter = counter;
        self.last_seen = now;
        match op {
            Op::KeepAlive => {}
            Op::PttOn => {
                if !self.ptt {
                    self.ptt = true;
                    self.key_start = now;
                }
            }
            Op::PttOff => self.ptt = false,
            Op::Logout => self.end(),
        }
        Ok(())
    }

    /// Call often (every few ms while PTT is on): true while the page asks
    /// for transmit. Drops (and stays dropped until a new PTT on) when the
    /// heartbeat is lost or the key-down limit is reached. The transmit
    /// code must still check the transmit switch and the other limits.
    pub fn ptt(&mut self, now: u32) -> bool {
        if self.ptt
            && (since(now, self.last_seen) >= self.heartbeat_ms
                || since(now, self.key_start) >= self.max_key_ms)
        {
            self.ptt = false;
        }
        if self.logged_in && since(now, self.last_seen) >= self.heartbeat_ms.saturating_mul(30) {
            // A page gone for long: log it out.
            self.end();
        }
        self.ptt
    }

    pub fn logged_in(&self) -> bool {
        self.logged_in
    }

    /// The logged-in session's key and challenge, for other streams from
    /// the same page that must be signed with it (the web microphone,
    /// crates/webmic). None while no page is logged in: a log out, a new
    /// challenge or a password change ends what was signed with the old
    /// one.
    pub fn session(&self) -> Option<([u8; 32], [u8; 16])> {
        if !self.logged_in {
            return None;
        }
        Some((self.key?, self.challenge?))
    }
}
