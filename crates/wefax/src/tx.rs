//! The encoder: a chart in, the audio of a whole transmission out (start
//! tone, phasing, lines, stop tone, black). Phase-continuous FM, the pixel
//! held for its share of the line. Or, for Open705's FM-modulated digital
//! path, the same tones as the transmitter's frequency (`next_freq_q15`).

use crate::{
    ioc_width, start_tone, Picture, CENTRE_HZ, LPM_MAX, LPM_MIN, MAX_WIDTH, SHIFT_HZ, STOP_HZ,
};

/// What to send.
#[derive(Clone, Copy, Debug)]
pub struct TxConfig {
    /// Index of cooperation: 576 or 288 (picks the start tone).
    pub ioc: u16,
    /// Lines a minute (60..=240).
    pub lpm: u16,
    /// Pixels a line asked of the picture (0: pi x IOC).
    pub width: u16,
    /// Lines in the chart.
    pub lines: u32,
    /// Sample rate of the audio, Hz. Not a whole number when a test makes a
    /// transmitter whose clock is off.
    pub rate: f64,
    /// Phasing lines (0: 30 s worth).
    pub phasing_lines: u32,
    /// Seconds of start tone, stop tone and black after it.
    pub start_s: f64,
    pub stop_s: f64,
    pub black_s: f64,
    /// Send the first 5 % of every picture line white, as stations do.
    pub margin: bool,
    /// Carrier (mid grey) and black-to-white shift, Hz.
    pub centre_hz: f32,
    pub shift_hz: f32,
}

impl TxConfig {
    /// The usual transmission: `ioc` 576 or 288, `lpm` lines a minute,
    /// `lines` lines, at 12 kHz.
    pub fn new(ioc: u16, lpm: u16, lines: u32) -> Self {
        TxConfig {
            ioc,
            lpm,
            width: 0,
            lines,
            rate: 12_000.0,
            phasing_lines: 0,
            start_s: 5.0,
            stop_s: 5.0,
            black_s: 10.0,
            margin: true,
            centre_hz: CENTRE_HZ,
            shift_hz: SHIFT_HZ,
        }
    }

    /// Pixels a line.
    pub fn width(&self) -> usize {
        if self.width == 0 {
            ioc_width(self.ioc)
        } else {
            usize::from(self.width).min(MAX_WIDTH)
        }
    }

    fn line_s(&self) -> f64 {
        60.0 / f64::from(self.lpm)
    }

    fn phasing(&self) -> u32 {
        if self.phasing_lines == 0 {
            u32::from(self.lpm) / 2
        } else {
            self.phasing_lines
        }
    }

    /// Seconds from the start of the start tone to the end of the black.
    pub fn seconds(&self) -> f64 {
        self.start_s
            + f64::from(self.phasing() + self.lines) * self.line_s()
            + self.stop_s
            + self.black_s
    }
}

/// Makes the audio of one transmission.
pub struct Encoder {
    cfg: TxConfig,
    tone: f32,
    n: u64,
    end: u64,
    phase: f64,
    line: [u8; MAX_WIDTH],
    have: Option<usize>,
    active: bool,
}

impl Default for Encoder {
    fn default() -> Self {
        Self::new()
    }
}

impl Encoder {
    pub const fn new() -> Self {
        Encoder {
            cfg: TxConfig {
                ioc: 576,
                lpm: 120,
                width: 0,
                lines: 0,
                rate: 12_000.0,
                phasing_lines: 0,
                start_s: 5.0,
                stop_s: 5.0,
                black_s: 10.0,
                margin: true,
                centre_hz: CENTRE_HZ,
                shift_hz: SHIFT_HZ,
            },
            tone: 0.0,
            n: 0,
            end: 0,
            phase: 0.0,
            line: [0; MAX_WIDTH],
            have: None,
            active: false,
        }
    }

    /// Start a transmission. False (and nothing sent) for an IOC without a
    /// start tone, a line rate outside 60..=240, a rate outside 8..48 kHz or
    /// a shift outside 100..1200 Hz.
    pub fn start(&mut self, cfg: TxConfig) -> bool {
        self.active = false;
        let Some(tone) = start_tone(cfg.ioc) else {
            return false;
        };
        if !(LPM_MIN..=LPM_MAX).contains(&cfg.lpm)
            || !(8_000.0..=48_000.0).contains(&cfg.rate)
            || !(100.0..=1200.0).contains(&cfg.shift_hz)
        {
            return false;
        }
        self.cfg = cfg;
        self.tone = tone;
        self.n = 0;
        self.end = libm::ceil(cfg.seconds() * cfg.rate) as u64;
        self.phase = 0.0;
        self.have = None;
        self.active = true;
        true
    }

    /// True while samples remain.
    pub fn busy(&self) -> bool {
        self.active
    }

    /// Grey level 0..=255 to send at `t` seconds.
    fn level(&mut self, t: f64, pic: &mut dyn Picture) -> f32 {
        let c = &self.cfg;
        let line_s = c.line_s();
        let ph_end = c.start_s + f64::from(c.phasing()) * line_s;
        let img_end = ph_end + f64::from(c.lines) * line_s;
        let stop_end = img_end + c.stop_s;
        let square = |f: f64| {
            if libm::fmod(t * f, 1.0) < 0.5 {
                255.0
            } else {
                0.0
            }
        };
        if t < c.start_s {
            square(f64::from(self.tone))
        } else if t < ph_end {
            let pos = libm::fmod(t - c.start_s, line_s) / line_s;
            if pos < 0.05 {
                255.0
            } else {
                0.0
            }
        } else if t < img_end {
            let u = (t - ph_end) / line_s;
            let y = u as usize;
            let pos = u - y as f64;
            if c.margin && pos < 0.05 {
                return 255.0;
            }
            let w = c.width();
            if self.have != Some(y) {
                if let Some(buf) = self.line.get_mut(..w) {
                    pic.line(y, buf);
                }
                self.have = Some(y);
            }
            let x = ((pos * w as f64) as usize).min(w.saturating_sub(1));
            self.line.get(x).map_or(0.0, |&v| f32::from(v))
        } else if t < stop_end {
            square(f64::from(STOP_HZ))
        } else {
            0.0
        }
    }

    /// The tone of the next sample, Hz, or None when the transmission is
    /// over.
    fn next_hz(&mut self, pic: &mut dyn Picture) -> Option<f32> {
        if !self.active || self.n >= self.end {
            self.active = false;
            return None;
        }
        let t = self.n as f64 / self.cfg.rate;
        let lvl = self.level(t, pic);
        let black = self.cfg.centre_hz - self.cfg.shift_hz / 2.0;
        self.n += 1;
        Some(black + lvl / 255.0 * self.cfg.shift_hz)
    }

    /// The next sample, or None when the transmission is over.
    pub fn next_sample(&mut self, pic: &mut dyn Picture) -> Option<i16> {
        let f = f64::from(self.next_hz(pic)?);
        self.phase += core::f64::consts::TAU * f / self.cfg.rate;
        if self.phase > core::f64::consts::TAU {
            self.phase -= core::f64::consts::TAU;
        }
        Some((libm::sin(self.phase) * 16_000.0) as i16)
    }

    /// The next frequency sample instead of audio: the tone the audio
    /// sample would have, as Open705's transmitter takes it (Q15 of
    /// 4000 Hz, 8.192 units a hertz; a config `rate` of 24000
    /// for its 24 kHz), or None when the transmission is over. Radiofax is
    /// frequency modulation, so this is the same signal as the audio.
    pub fn next_freq_q15(&mut self, pic: &mut dyn Picture) -> Option<i16> {
        let f = self.next_hz(pic)?;
        Some(libm::roundf(f * 8.192).clamp(-32768.0, 32767.0) as i16)
    }
}
