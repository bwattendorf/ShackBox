//! Transmit audio made a piece at a time (ShackBox port).
//!
//! XARA rendered a whole transmission (lead-in and every frame, at 48 kHz
//! in `f64`) into one vector before the first sample went out: several MB
//! for one HF burst. Here each waveform is a [`Pieces`]: everything that
//! draws random numbers or encodes frames is done when it is made (so the
//! draws happen in XARA's order), and the samples themselves are made one
//! symbol or row at a time as they are sent. Collecting all the pieces
//! gives exactly the samples XARA's whole-burst code gave (each module's
//! tests compare them bit for bit with that code, kept there as a
//! reference).
use crate::prelude::*;
use alloc::boxed::Box;

/// A waveform made a piece (a symbol or a row) at a time.
pub trait Pieces {
    /// Samples in the whole waveform.
    fn len(&self) -> usize;

    /// No samples at all.
    fn is_empty(&self) -> bool {
        self.len() == 0
    }

    /// Appends the next piece to `out`; false, with nothing appended, once
    /// the waveform is finished.
    fn next_piece(&mut self, out: &mut Vec<f64>) -> bool;
}

impl<P: Pieces + ?Sized> Pieces for Box<P> {
    fn len(&self) -> usize {
        (**self).len()
    }

    fn next_piece(&mut self, out: &mut Vec<f64>) -> bool {
        (**self).next_piece(out)
    }
}

/// Every piece, in one vector.
pub fn collect(mut p: impl Pieces) -> Vec<f64> {
    let mut out = Vec::with_capacity(p.len());
    while p.next_piece(&mut out) {}
    out
}

/// A waveform that is already whole.
pub struct Whole(Option<Vec<f64>>, usize);

impl Whole {
    pub fn new(x: Vec<f64>) -> Self {
        let n = x.len();
        Self(Some(x), n)
    }
}

impl Pieces for Whole {
    fn len(&self) -> usize {
        self.1
    }

    fn next_piece(&mut self, out: &mut Vec<f64>) -> bool {
        match self.0.take() {
            Some(x) if !x.is_empty() => {
                out.extend_from_slice(&x);
                true
            }
            _ => false,
        }
    }
}

/// A waveform of `count` pieces, piece `i` made by `make(i, out)`.
pub struct Each<F: FnMut(usize, &mut Vec<f64>)> {
    count: usize,
    len: usize,
    next: usize,
    make: F,
}

impl<F: FnMut(usize, &mut Vec<f64>)> Each<F> {
    /// `len` must be the total number of samples `make` gives.
    pub fn new(count: usize, len: usize, make: F) -> Self {
        Self {
            count,
            len,
            next: 0,
            make,
        }
    }
}

impl<F: FnMut(usize, &mut Vec<f64>)> Pieces for Each<F> {
    fn len(&self) -> usize {
        self.len
    }

    fn next_piece(&mut self, out: &mut Vec<f64>) -> bool {
        if self.next >= self.count {
            return false;
        }
        (self.make)(self.next, out);
        self.next += 1;
        true
    }
}

/// One waveform after another.
pub struct Chain(Vec<Box<dyn Pieces>>, usize);

impl Chain {
    pub fn new(parts: Vec<Box<dyn Pieces>>) -> Self {
        let mut parts = parts;
        parts.reverse();
        let len = parts.iter().map(|p| p.len()).sum();
        Self(parts, len)
    }
}

impl Pieces for Chain {
    fn len(&self) -> usize {
        self.1
    }

    fn next_piece(&mut self, out: &mut Vec<f64>) -> bool {
        while let Some(p) = self.0.last_mut() {
            if p.next_piece(out) {
                return true;
            }
            self.0.pop();
        }
        false
    }
}

/// A waveform with `f` done to each sample of each piece.
pub struct Map<P: Pieces, F: Fn(f64) -> f64>(pub P, pub F);

impl<P: Pieces, F: Fn(f64) -> f64> Pieces for Map<P, F> {
    fn len(&self) -> usize {
        self.0.len()
    }

    fn next_piece(&mut self, out: &mut Vec<f64>) -> bool {
        let from = out.len();
        let more = self.0.next_piece(out);
        if let Some(new) = out.get_mut(from..) {
            new.iter_mut().for_each(|v| *v = (self.1)(*v));
        }
        more
    }
}

/// A waveform and what is done to each of its samples on the way out (the
/// station's drive level and 16-bit rounding), read one sample at a time.
pub struct Audio {
    src: Box<dyn Pieces>,
    post: Box<dyn Fn(f64) -> f64>,
    buf: Vec<f64>,
    at: usize,
    len: usize,
    given: usize,
}

impl Audio {
    pub fn new(src: Box<dyn Pieces>, post: Box<dyn Fn(f64) -> f64>) -> Self {
        let len = src.len();
        Self {
            src,
            post,
            buf: Vec::new(),
            at: 0,
            len,
            given: 0,
        }
    }

    /// Samples already made, sent as they are.
    pub fn from_vec(x: Vec<f64>) -> Self {
        Self::new(Box::new(Whole::new(x)), Box::new(|v| v))
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// The next sample; 0 past the end.
    pub fn next_sample(&mut self) -> f64 {
        if self.at >= self.buf.len() {
            self.buf.clear();
            self.at = 0;
            if self.given >= self.len || !self.src.next_piece(&mut self.buf) {
                return 0.0;
            }
        }
        let v = self.buf.get(self.at).copied().unwrap_or(0.0);
        self.at += 1;
        self.given += 1;
        (self.post)(v)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Ramp(usize, usize);

    impl Pieces for Ramp {
        fn len(&self) -> usize {
            self.1
        }

        fn next_piece(&mut self, out: &mut Vec<f64>) -> bool {
            if self.0 >= self.1 {
                return false;
            }
            let end = (self.0 + 3).min(self.1);
            out.extend((self.0..end).map(|i| i as f64));
            self.0 = end;
            true
        }
    }

    #[test]
    fn audio_gives_every_sample_once_through_post_then_zeros() {
        let mut a = Audio::new(Box::new(Ramp(0, 10)), Box::new(|v| 2.0 * v));
        assert_eq!(a.len(), 10);
        let got: Vec<f64> = (0..13).map(|_| a.next_sample()).collect();
        let want: Vec<f64> = (0..10).map(|i| 2.0 * i as f64).chain([0.0; 3]).collect();
        assert_eq!(got, want);
        assert_eq!(
            collect(Ramp(0, 7)),
            (0..7).map(|i| i as f64).collect::<Vec<_>>()
        );
        let mut w = Audio::from_vec(vec![1.5, -2.0]);
        assert_eq!(
            [w.next_sample(), w.next_sample(), w.next_sample()],
            [1.5, -2.0, 0.0]
        );
    }

    #[test]
    fn each_chain_and_map_give_their_samples_in_order() {
        let each = Each::new(3, 6, |i, out: &mut Vec<f64>| {
            out.extend([i as f64, 10.0 + i as f64])
        });
        let c = Chain::new(vec![
            Box::new(Whole::new(vec![-1.0])),
            Box::new(Map(each, |v| v * 2.0)),
            Box::new(Ramp(0, 2)),
        ]);
        assert_eq!(c.len(), 9);
        assert_eq!(
            collect(c),
            [-1.0, 0.0, 20.0, 2.0, 22.0, 4.0, 24.0, 0.0, 1.0]
        );
    }
}
