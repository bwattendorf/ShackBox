//! Several links at once: a [`Switch`] owns `N` independent [`Link`]s and
//! sends each received frame to the right one.
//!
//! Routing, by the frame's source address:
//!
//! 1. a link that is not disconnected and whose peer is that station gets it;
//! 2. otherwise the first disconnected link (so a new caller's SABM is taken
//!    by a free link, when listening is on, and a poll from a stranger is
//!    answered with DM);
//! 3. otherwise link 0, which is busy with someone else and so answers a
//!    SABM with DM (the caller sees "busy").
//!
//! Frames to send are taken from the links in turn, so one busy link cannot
//! starve the others.

use crate::{Config, Event, Link, State, BLANK};
use aprs::ax25::{Addr, Frame, MAX_DIGIS};

const IDLE_LINK: Link = Link::new(BLANK, Config::DEFAULT);

pub struct Switch<const N: usize> {
    links: [Link; N],
    next_tx: usize,
    next_ev: usize,
}

impl<const N: usize> Default for Switch<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Switch<N> {
    /// `N` links with no callsign yet (call [`Switch::set_call`]), not listening.
    pub const fn new() -> Self {
        Switch {
            links: [IDLE_LINK; N],
            next_tx: 0,
            next_ev: 0,
        }
    }

    /// Make the same switch as [`Switch::new`] at `p` without building it
    /// on the stack first (each link is about 6.5 kB; the firmware's task
    /// stacks are small).
    ///
    /// # Safety
    /// `p` is valid for writes and aligned for `Switch<N>`.
    pub unsafe fn init_at(p: *mut Self) {
        // SAFETY: as the caller promises; each field is written through a
        // raw pointer, no reference to uninitialised memory is made.
        unsafe {
            core::ptr::addr_of_mut!((*p).next_tx).write(0);
            core::ptr::addr_of_mut!((*p).next_ev).write(0);
            let links = core::ptr::addr_of_mut!((*p).links).cast::<Link>();
            for i in 0..N {
                links.add(i).write(IDLE_LINK);
            }
        }
    }

    /// Our callsign, for every link. False (nothing changed) unless all are
    /// disconnected.
    pub fn set_call(&mut self, local: Addr) -> bool {
        if !self.links.iter().all(|l| l.state() == State::Disconnected) {
            return false;
        }
        self.links.iter_mut().all(|l| l.set_call(local))
    }

    /// Settings for every link. False (nothing changed) unless all are
    /// disconnected.
    pub fn set_config(&mut self, cfg: Config) -> bool {
        if !self.links.iter().all(|l| l.state() == State::Disconnected) {
            return false;
        }
        self.links.iter_mut().all(|l| l.set_config(cfg))
    }

    /// Accept incoming connections (on every link).
    pub fn listen(&mut self, on: bool) {
        for l in self.links.iter_mut() {
            l.listen(on);
        }
    }

    pub fn links(&self) -> usize {
        N
    }

    pub fn link(&self, i: usize) -> Option<&Link> {
        self.links.get(i)
    }

    pub fn link_mut(&mut self, i: usize) -> Option<&mut Link> {
        self.links.get_mut(i)
    }

    /// Links in use (not disconnected).
    pub fn in_use(&self) -> usize {
        self.links
            .iter()
            .filter(|l| l.state() != State::Disconnected)
            .count()
    }

    /// Start a connection on a free link; its number. `None` when all are in
    /// use, the path is too long, or we already have a link to that station.
    pub fn connect(&mut self, peer: Addr, digis: &[Addr]) -> Option<usize> {
        if digis.len() > MAX_DIGIS {
            return None;
        }
        if self
            .links
            .iter()
            .any(|l| l.state() != State::Disconnected && same(l.peer(), &peer))
        {
            return None;
        }
        let i = self
            .links
            .iter()
            .position(|l| l.state() == State::Disconnected)?;
        if self.links[i].connect(peer, digis) {
            Some(i)
        } else {
            None
        }
    }

    /// A received frame (FCS removed).
    pub fn rx_frame(&mut self, bytes: &[u8]) {
        let Some(f) = Frame::decode(bytes) else {
            return;
        };
        let i = self
            .links
            .iter()
            .position(|l| l.state() != State::Disconnected && same(l.peer(), &f.src))
            .or_else(|| {
                self.links
                    .iter()
                    .position(|l| l.state() == State::Disconnected)
            })
            .unwrap_or(0);
        if let Some(l) = self.links.get_mut(i) {
            l.rx_frame(bytes);
        }
    }

    /// Time passing, for every link.
    pub fn tick(&mut self, dt_ms: u32) {
        for l in self.links.iter_mut() {
            l.tick(dt_ms);
        }
    }

    pub fn has_tx(&self) -> bool {
        self.links.iter().any(|l| l.has_tx())
    }

    /// The next frame to send, taken from the links in turn; its length.
    pub fn poll_tx(&mut self, out: &mut [u8]) -> Option<usize> {
        for k in 0..N {
            let i = (self.next_tx + k) % N;
            if let Some(n) = self.links[i].poll_tx(out) {
                self.next_tx = (i + 1) % N;
                return Some(n);
            }
        }
        None
    }

    /// The next event on any link, with the link's number.
    pub fn poll_event(&mut self) -> Option<(usize, Event)> {
        for k in 0..N {
            let i = (self.next_ev + k) % N;
            if let Some(e) = self.links[i].poll_event() {
                self.next_ev = (i + 1) % N;
                return Some((i, e));
            }
        }
        None
    }
}

fn same(a: &Addr, b: &Addr) -> bool {
    a.call == b.call && a.ssid == b.ssid
}
