//! The audio's way from the interrupt to the app's thread: one writer that
//! never waits, one reader that can fall behind.
//!
//! Every sample has a number, counted from when the app was loaded. A reader
//! too far behind loses the oldest, and sees that from the numbers.

use core::sync::atomic::{AtomicI16, AtomicU32, Ordering::*};

/// `N` a power of two.
pub struct Ring<const N: usize> {
    b: [AtomicI16; N],
    /// Samples ever written (wraps after 99 hours at 12 kHz).
    w: AtomicU32,
}

/// Kept free between the reader and the writer, samples (43 ms).
const MARGIN: u32 = 512;

impl<const N: usize> Ring<N> {
    const OK: () = assert!(N.is_power_of_two() && N > 2 * MARGIN as usize);

    /// The writer, one at a time.
    #[inline(always)]
    pub fn put(&self, x: i16) {
        let () = Self::OK;
        let w = self.w.load(Relaxed);
        if let Some(b) = self.b.get(w as usize & (N - 1)) {
            b.store(x, Relaxed);
        }
        self.w.store(w.wrapping_add(1), Release);
    }

    pub fn written(&self) -> u32 {
        self.w.load(Acquire)
    }

    /// Read from sample number `*at` on, and move it; it jumps ahead when
    /// those samples are gone. How many were read into `out`.
    pub fn read(&self, at: &mut u32, out: &mut [i16]) -> usize {
        let w = self.written();
        let keep = N as u32 - MARGIN;
        if w.wrapping_sub(*at) > keep {
            *at = w.wrapping_sub(keep);
        }
        let n = (w.wrapping_sub(*at) as usize).min(out.len());
        for o in out.iter_mut().take(n) {
            if let Some(b) = self.b.get(*at as usize & (N - 1)) {
                *o = b.load(Relaxed);
            }
            *at = at.wrapping_add(1);
        }
        n
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn ring() -> Box<Ring<2048>> {
        // SAFETY: zeroed atomics are valid.
        unsafe { Box::new_zeroed().assume_init() }
    }

    #[test]
    fn in_order_and_across_the_end() {
        let r = ring();
        let (mut at, mut want) = (0, 0i16);
        let mut out = [0; 100];
        for k in 0..5000 {
            r.put(k as i16);
            if k % 70 == 0 {
                let n = r.read(&mut at, &mut out);
                for &v in &out[..n] {
                    assert_eq!(v, want);
                    want += 1;
                }
            }
        }
        assert!(want > 4900);
    }

    #[test]
    fn a_slow_reader_loses_the_oldest_and_can_tell() {
        let r = ring();
        for k in 0..5000 {
            r.put(k as i16);
        }
        let mut at = 10;
        let mut out = [0; 4];
        assert_eq!(r.read(&mut at, &mut out), 4);
        assert_eq!(out[0], 5000 - (2048 - 512));
        assert_eq!(at, 5000 - (2048 - 512) + 4);
    }

    #[test]
    fn the_count_wraps() {
        let r = ring();
        r.w.store(u32::MAX - 3, Relaxed);
        let mut at = u32::MAX - 3;
        for k in 0..10 {
            r.put(k);
        }
        let mut out = [0; 20];
        assert_eq!(r.read(&mut at, &mut out), 10);
        assert_eq!(&out[..10], &[0, 1, 2, 3, 4, 5, 6, 7, 8, 9]);
        assert_eq!(at, 6);
    }
}
