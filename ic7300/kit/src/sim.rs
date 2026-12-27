//! Drives an app through its life on the made-up radio.

use crate::decim::BLOCK;
use crate::fake::{self, with};
use crate::shell::{button_at, App, Shell, EXIT_AT, HELP_AT};
use std::ffi::c_void;

extern "C" fn nothing(_: *mut c_void) {}

/// Audio calls between two ticks of the screen thread (12 ms).
const TICK: u64 = 16;

pub struct Sim<A: App, const N: usize> {
    pub shell: Box<Shell<A, N>>,
    /// Samples at 48 kHz since the start, by the radio's true time.
    t: u64,
    calls: u64,
    /// Samples the radio gives for each second (48,000 when all is well).
    pub speed: u64,
    /// The radio's clock changes this many 48 kHz samples into the second.
    pub phase: u64,
    /// The app's thread runs only while this is true.
    pub thread: bool,
}

impl<A: App, const N: usize> Default for Sim<A, N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<A: App, const N: usize> Sim<A, N> {
    pub fn new() -> Self {
        Sim {
            // SAFETY: zeroed is a valid Shell (its doc).
            shell: unsafe { Box::new_zeroed().assume_init() },
            t: 0,
            calls: 0,
            speed: 48_000,
            phase: 0,
            thread: true,
        }
    }

    fn turn(&mut self) {
        self.shell.tick(nothing);
        if self.thread && with(|r| r.threads > 0) {
            self.shell.work_once();
        }
    }

    /// Open the app as from the radio's list, and let it draw.
    pub fn open(&mut self) {
        self.shell.launch();
        for _ in 0..3 {
            self.turn();
        }
    }

    /// Let the radio give this 48 kHz sound; time goes on with it.
    pub fn hear(&mut self, x: &[i16]) {
        for b in x.chunks_exact(BLOCK) {
            self.shell.audio(b.try_into().expect("a block"));
            self.time(BLOCK as u64 * 48_000 / self.speed);
        }
    }

    /// Time without any sound call.
    pub fn no_sound(&mut self, seconds: u64) {
        for _ in 0..seconds * 48_000 / BLOCK as u64 {
            self.time(BLOCK as u64);
        }
    }

    fn time(&mut self, d: u64) {
        let was = (self.t + 48_000 - self.phase) / 48_000;
        self.t += d;
        if (self.t + 48_000 - self.phase) / 48_000 != was {
            with(|r| r.next_second());
        }
        self.calls += 1;
        if self.calls.is_multiple_of(TICK) {
            self.turn();
        }
    }

    pub fn touch(&mut self, x: u32, y: u32) {
        with(|r| r.finger = Some((x, y)));
        self.shell.touch();
        self.turn();
        with(|r| r.finger = None);
        self.shell.touch();
        self.turn();
    }

    pub fn button(&mut self, i: usize) {
        let b = button_at(i, A::BUTTONS);
        self.touch(b.x + b.w / 2, b.y + b.h / 2);
    }

    pub fn help(&mut self) {
        self.touch(HELP_AT.x + 9, HELP_AT.y + 9);
    }

    pub fn exit(&mut self) {
        self.touch(EXIT_AT.x + 9, EXIT_AT.y + 9);
        self.turn();
    }

    pub fn key(&mut self, k: u32) -> u32 {
        let left = self.shell.key(k);
        self.turn();
        self.turn();
        // The radio takes what the filter says only while it is held.
        left
    }

    /// Save the screen to `out/pages/NAME.png` under ic7300/, and fail on
    /// text that is cut, off the screen or over other text.
    pub fn page(&self, name: &str) {
        let faults = with(|r| r.faults.clone());
        assert!(faults.is_empty(), "{name}: {faults:?}");
        let d = concat!(env!("CARGO_MANIFEST_DIR"), "/../out/pages");
        std::fs::create_dir_all(d).expect("the folder");
        std::fs::write(format!("{d}/{name}.png"), with(|r| r.png())).expect("the page");
    }
}

/// White noise of this strength, 48 kHz, the same for the same seed.
pub fn noise(seconds: f64, rms: f64, seed: u64) -> Vec<i16> {
    let mut s = seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1;
    let mut u = || {
        s = s
            .wrapping_mul(6_364_136_223_846_793_005)
            .wrapping_add(1_442_695_040_888_963_407);
        ((s >> 33) as f64 + 0.5) / 2_147_483_648.0
    };
    (0..(seconds * 48_000.0) as usize)
        .map(|_| {
            let g = (-2.0 * u().ln()).sqrt() * (2.0 * std::f64::consts::PI * u()).cos();
            (rms * g).round().clamp(-32768.0, 32767.0) as i16
        })
        .collect()
}

/// Add two sounds; the longer one's length.
pub fn mix(a: &[i16], b: &[i16]) -> Vec<i16> {
    (0..a.len().max(b.len()))
        .map(|i| {
            let v = |x: &[i16]| x.get(i).copied().unwrap_or(0);
            v(a).saturating_add(v(b))
        })
        .collect()
}

/// The file's text on the made-up card.
pub fn file(name: &str) -> Option<Vec<u8>> {
    with(|r| r.files.get(&format!("C:\\IC-705\\{name}")).cloned())
}

pub use fake::Card;
