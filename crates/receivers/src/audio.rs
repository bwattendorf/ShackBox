//! Receive audio: each listener names the receiver it wants.
//!
//! The kit's feed today is one function pointer with no receiver in it. Two
//! decoders on two receivers need each sample to say where it came from, and
//! a silent receiver must give nothing: a decoder fed zeros, or the other
//! receiver's sound, reports things that were never heard.

use crate::{Receivers, Refused, RxId};

/// Up to `N` listeners.
#[derive(Clone, Debug)]
pub struct Router<const N: usize> {
    want: [Option<RxId>; N],
}

/// Where the router could not do what was asked.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum RouteErr {
    Refused(Refused),
    /// There is no listener slot with this number.
    NoSlot,
}

impl<const N: usize> Default for Router<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Router<N> {
    pub const fn new() -> Self {
        Router { want: [None; N] }
    }

    /// Listener `slot` wants this receiver's audio, and no other's.
    pub fn listen(&mut self, slot: usize, rx: RxId, radio: &Receivers) -> Result<(), RouteErr> {
        radio.tuning(rx).map_err(RouteErr::Refused)?;
        *self.want.get_mut(slot).ok_or(RouteErr::NoSlot)? = Some(rx);
        Ok(())
    }

    /// Stop listening. Harmless when it was not.
    pub fn stop(&mut self, slot: usize) {
        if let Some(w) = self.want.get_mut(slot) {
            *w = None;
        }
    }

    /// Does anyone want this receiver? (The base radio starts and stops the
    /// feed with it.)
    pub fn wanted(&self, rx: RxId) -> bool {
        self.want.contains(&Some(rx))
    }

    /// Samples from one receiver, to each of its listeners once. Returns how
    /// many got them.
    pub fn feed<F>(&self, rx: RxId, samples: &[i16], radio: &Receivers, mut to: F) -> usize
    where
        F: FnMut(usize, &[i16]),
    {
        if radio.silent(rx) != Ok(None) {
            return 0;
        }
        let mut n = 0;
        for (slot, w) in self.want.iter().enumerate() {
            if *w == Some(rx) {
                to(slot, samples);
                n += 1;
            }
        }
        n
    }
}
