//! The 1050 Hz attention signal of NOAA Weather Radio (used before the
//! voice message; 47 CFR 11.31(a)(1) and the NWR SAME scheme). It is a
//! single tone 8 to 25 seconds long. This reports only whether the tone is
//! present now, with a short debounce; the caller times its length.
//!
//! A Goertzel filter measures the power at 1050 Hz over a window and
//! compares it with the window's total power. Receive only.

/// The NWR attention tone, Hz.
pub const TONE_HZ: f32 = 1050.0;

/// Samples per window (about 25 ms at any supported rate).
const WIN_DIV: u32 = 40;
/// The tone counts as present when it holds this share of the window power.
const ON_FRAC: f32 = 0.5;
const OFF_FRAC: f32 = 0.35;
/// Windows the state must hold before it flips (debounce).
const DEBOUNCE: u8 = 4;

pub struct ToneDetect {
    coeff: f32,
    win: u32,
    k: u32,
    s0: f32,
    s1: f32,
    s2: f32,
    power: f32,
    on: bool,
    run: u8,
}

impl ToneDetect {
    pub fn new(rate: u32) -> ToneDetect {
        let win = (rate / WIN_DIV).max(8);
        let w = 2.0 * core::f32::consts::PI * TONE_HZ / rate as f32;
        ToneDetect {
            coeff: 2.0 * libm::cosf(w),
            win,
            k: 0,
            s0: 0.0,
            s1: 0.0,
            s2: 0.0,
            power: 0.0,
            on: false,
            run: 0,
        }
    }

    /// Whether the 1050 Hz tone is present now.
    pub fn on(&self) -> bool {
        self.on
    }

    /// One audio sample.
    pub fn sample(&mut self, x: i16) {
        let x = x as f32;
        self.s0 = x + self.coeff * self.s1 - self.s2;
        self.s2 = self.s1;
        self.s1 = self.s0;
        self.power += x * x;
        self.k += 1;
        if self.k < self.win {
            return;
        }
        // Goertzel magnitude squared at the end of the window.
        let mag = self.s1 * self.s1 + self.s2 * self.s2 - self.coeff * self.s1 * self.s2;
        let total = self.power + 1.0;
        // The filter's power relative to the window's; a pure 1050 Hz tone
        // gives a large share, broadband noise or other tones a small one.
        let share = (mag / (self.win as f32)) / total * 2.0;
        self.s0 = 0.0;
        self.s1 = 0.0;
        self.s2 = 0.0;
        self.power = 0.0;
        self.k = 0;

        let want = if self.on {
            share > OFF_FRAC
        } else {
            share > ON_FRAC
        };
        if want == self.on {
            self.run = 0;
        } else {
            self.run += 1;
            if self.run >= DEBOUNCE {
                self.on = want;
                self.run = 0;
            }
        }
    }
}
