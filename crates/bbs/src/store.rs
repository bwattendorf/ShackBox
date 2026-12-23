//! Message storage: the interface and an in-memory store.

use crate::{Call, Text};

pub const SUBJECT_LEN: usize = 40;
pub const BODY_LEN: usize = 512;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Message {
    /// Assigned by the store, increasing, never reused while it is the
    /// newest (1..=65535).
    pub number: u16,
    pub from: Call,
    /// Base call (no SSID).
    pub to: Call,
    pub subject: Text<SUBJECT_LEN>,
    /// Lines end in CR.
    pub body: Text<BODY_LEN>,
    pub read: bool,
}

impl Message {
    pub const fn new() -> Self {
        Message {
            number: 0,
            from: Call::new(),
            to: Call::new(),
            subject: Text::new(),
            body: Text::new(),
            read: false,
        }
    }
}

impl Default for Message {
    fn default() -> Self {
        Self::new()
    }
}

/// Where messages live. Copying in and out (not borrowing) so an SD-card
/// store can read a message from a file into the caller's buffer.
pub trait Store {
    /// Messages held.
    fn count(&self) -> usize;
    /// Message `i` (0..count, oldest first) into `out`.
    fn load(&self, i: usize, out: &mut Message) -> bool;
    /// Add a message; the store sets `m.number`. False if full.
    fn add(&mut self, m: &mut Message) -> bool;
    /// Delete message `i`.
    fn remove(&mut self, i: usize) -> bool;
    /// Mark message `i` read.
    fn set_read(&mut self, i: usize);
}

/// `N` messages in RAM.
pub struct MemStore<const N: usize> {
    msgs: [Message; N],
    used: [bool; N],
    next: u16,
}

impl<const N: usize> MemStore<N> {
    pub const fn new() -> Self {
        MemStore {
            msgs: [Message::new(); N],
            used: [false; N],
            next: 1,
        }
    }

    /// Slot of the `i`th used message, oldest first.
    fn slot(&self, i: usize) -> Option<usize> {
        let mut order: [usize; N] = [0; N];
        let mut n = 0;
        for s in 0..N {
            if self.used[s] {
                order[n] = s;
                n += 1;
            }
        }
        order[..n].sort_unstable_by_key(|&s| self.msgs[s].number);
        order[..n].get(i).copied()
    }
}

impl<const N: usize> Default for MemStore<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Store for MemStore<N> {
    fn count(&self) -> usize {
        self.used.iter().filter(|&&u| u).count()
    }

    fn load(&self, i: usize, out: &mut Message) -> bool {
        match self.slot(i) {
            Some(s) => {
                *out = self.msgs[s];
                true
            }
            None => false,
        }
    }

    fn add(&mut self, m: &mut Message) -> bool {
        let Some(s) = self.used.iter().position(|&u| !u) else {
            return false;
        };
        m.number = self.next;
        self.next = if self.next == u16::MAX {
            1
        } else {
            self.next + 1
        };
        self.msgs[s] = *m;
        self.used[s] = true;
        true
    }

    fn remove(&mut self, i: usize) -> bool {
        match self.slot(i) {
            Some(s) => {
                self.used[s] = false;
                true
            }
            None => false,
        }
    }

    fn set_read(&mut self, i: usize) {
        if let Some(s) = self.slot(i) {
            self.msgs[s].read = true;
        }
    }
}
