//! `no_std` stand-ins for the `std::sync` pieces XARA used: [`OnceLock`],
//! [`LazyLock`] and [`Mutex`], built on atomics (ShackBox port; not in
//! XARA). On the radio everything runs from one task, so nothing ever
//! waits; on a PC the test threads may, and spin until the other finishes.

use core::cell::UnsafeCell;
use core::mem::MaybeUninit;
use core::ops::{Deref, DerefMut};
use core::sync::atomic::{AtomicBool, AtomicU8, Ordering};

const EMPTY: u8 = 0;
const BUSY: u8 = 1;
const READY: u8 = 2;

/// A value written once, the first time it is asked for.
pub struct OnceLock<T> {
    state: AtomicU8,
    val: UnsafeCell<MaybeUninit<T>>,
}

// SAFETY: the value is written once, before `state` becomes READY (Release),
// and only read after READY is seen (Acquire).
unsafe impl<T: Send + Sync> Sync for OnceLock<T> {}
// SAFETY: as for Sync; moving the cell moves the value.
unsafe impl<T: Send> Send for OnceLock<T> {}

impl<T> Default for OnceLock<T> {
    fn default() -> Self {
        Self::new()
    }
}

impl<T> OnceLock<T> {
    pub const fn new() -> Self {
        Self {
            state: AtomicU8::new(EMPTY),
            val: UnsafeCell::new(MaybeUninit::uninit()),
        }
    }

    pub fn get(&self) -> Option<&T> {
        if self.state.load(Ordering::Acquire) == READY {
            // SAFETY: READY is stored only after the value was written.
            Some(unsafe { (*self.val.get()).assume_init_ref() })
        } else {
            None
        }
    }

    pub fn get_or_init(&self, f: impl FnOnce() -> T) -> &T {
        let mut f = Some(f);
        loop {
            match self
                .state
                .compare_exchange(EMPTY, BUSY, Ordering::Acquire, Ordering::Acquire)
            {
                Ok(_) => {
                    if let Some(f) = f.take() {
                        let v = f();
                        // SAFETY: BUSY gives this call sole access until READY.
                        unsafe { (*self.val.get()).write(v) };
                    }
                    self.state.store(READY, Ordering::Release);
                }
                Err(READY) => {}
                Err(_) => {
                    core::hint::spin_loop();
                    continue;
                }
            }
            if let Some(v) = self.get() {
                return v;
            }
        }
    }
}

impl<T> Drop for OnceLock<T> {
    fn drop(&mut self) {
        if *self.state.get_mut() == READY {
            // SAFETY: READY means the value was written and not yet dropped.
            unsafe { self.val.get_mut().assume_init_drop() };
        }
    }
}

/// A value made by `init` the first time it is used.
pub struct LazyLock<T, F = fn() -> T> {
    once: OnceLock<T>,
    init: F,
}

impl<T, F: Fn() -> T> LazyLock<T, F> {
    pub const fn new(init: F) -> Self {
        Self {
            once: OnceLock::new(),
            init,
        }
    }
}

impl<T, F: Fn() -> T> Deref for LazyLock<T, F> {
    type Target = T;

    fn deref(&self) -> &T {
        self.once.get_or_init(&self.init)
    }
}

/// A spin lock around a value.
pub struct Mutex<T> {
    held: AtomicBool,
    val: UnsafeCell<T>,
}

// SAFETY: the value is reached only through a guard, and one guard at a time
// exists (the `held` flag, Acquire on taking, Release on giving back).
unsafe impl<T: Send> Sync for Mutex<T> {}

impl<T> Mutex<T> {
    pub const fn new(v: T) -> Self {
        Self {
            held: AtomicBool::new(false),
            val: UnsafeCell::new(v),
        }
    }

    pub fn lock(&self) -> MutexGuard<'_, T> {
        while self
            .held
            .compare_exchange_weak(false, true, Ordering::Acquire, Ordering::Relaxed)
            .is_err()
        {
            core::hint::spin_loop();
        }
        MutexGuard { m: self }
    }
}

pub struct MutexGuard<'a, T> {
    m: &'a Mutex<T>,
}

impl<T> Deref for MutexGuard<'_, T> {
    type Target = T;

    fn deref(&self) -> &T {
        // SAFETY: this guard holds the lock.
        unsafe { &*self.m.val.get() }
    }
}

impl<T> DerefMut for MutexGuard<'_, T> {
    fn deref_mut(&mut self) -> &mut T {
        // SAFETY: this guard holds the lock.
        unsafe { &mut *self.m.val.get() }
    }
}

impl<T> Drop for MutexGuard<'_, T> {
    fn drop(&mut self) {
        self.m.held.store(false, Ordering::Release);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    extern crate std;

    #[test]
    fn once_runs_init_once_across_threads() {
        static CALLS: core::sync::atomic::AtomicUsize = core::sync::atomic::AtomicUsize::new(0);
        static V: OnceLock<u32> = OnceLock::new();
        let hs: std::vec::Vec<_> = (0..8)
            .map(|_| {
                std::thread::spawn(|| {
                    *V.get_or_init(|| {
                        CALLS.fetch_add(1, Ordering::SeqCst);
                        42
                    })
                })
            })
            .collect();
        for h in hs {
            assert_eq!(h.join().ok(), Some(42));
        }
        assert_eq!(CALLS.load(Ordering::SeqCst), 1);
    }

    #[test]
    fn mutex_counts_every_increment() {
        static M: Mutex<u32> = Mutex::new(0);
        let hs: std::vec::Vec<_> = (0..4)
            .map(|_| {
                std::thread::spawn(|| {
                    for _ in 0..1000 {
                        *M.lock() += 1;
                    }
                })
            })
            .collect();
        for h in hs {
            assert!(h.join().is_ok());
        }
        assert_eq!(*M.lock(), 4000);
    }

    #[test]
    fn lazy_derefs_to_init_value() {
        static L: LazyLock<u64> = LazyLock::new(|| 7 * 6);
        assert_eq!(*L, 42);
        assert_eq!(*L, 42);
    }
}
