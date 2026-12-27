//! The three receivers, side by side on one sound. Receive only.
//!
//! All of them always run, so the page has nothing to switch: which one makes
//! sense depends on what the operator has tuned the radio to.

use crate::clock::{hhmm, unix_ms, MINUTE_MS};
use crate::pcm::RATE;
use audio::Resampler;
use hell::picture::{Keying, PictureRx};
use hell::tall::TALL_ROWS;
use std::collections::VecDeque;

/// Samples handled at a time: 10 ms.
const STEP: usize = 120;
/// Hell columns kept, two minutes of them.
pub const HELL_KEEP: usize = 2_100;
/// Decoded lines kept.
pub const LINES_KEEP: usize = 200;
/// A JT65 or JT9 signal is over by this second of its minute, late ones too.
const JT_WHOLE_S: u32 = 48;
/// Where the sync tones of JT9 are looked for. The halves meet with a little
/// to spare, so nothing falls between them.
const JT9_HZ: [(u32, u32); 2] = [(200, 1_900), (1_895, 3_600)];
/// WWV frames that must agree before the time is believed.
pub const WWV_AGREE: u16 = 2;
/// Peaks under this (of 32768) are a line with nothing on it.
const QUIET: i32 = 8;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Sound {
    /// No sound was asked for.
    #[default]
    Off,
    /// A source is open, nothing came yet, or it stopped coming.
    Waiting,
    /// Samples come, and all are (nearly) zero.
    Silent,
    Good,
    /// So loud that the tops are cut off.
    TooLoud,
    /// The file is finished, or the recorder has stopped.
    Ended,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Line {
    /// "20:08" UTC, or "+00:01" into a recording.
    pub time: String,
    pub mode: &'static str,
    pub snr_db: i32,
    pub dt_s: f32,
    pub hz: i32,
    pub text: String,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Time {
    /// "2026-12-25 20:08"
    pub utc: String,
    pub confidence: u8,
    /// Minutes in a row that agree.
    pub agree: u16,
    pub dst: bool,
    pub leap_warning: bool,
    /// UT1 - UTC in tenths of a second.
    pub ut1_dsec: i8,
    /// This computer's clock less WWV's, as heard. Only for live sound, and
    /// only once [`WWV_AGREE`] minutes agree.
    pub clock_ahead_ms: Option<i64>,
}

/// Everything heard, for the page.
#[derive(Clone, Debug, Default)]
pub struct Heard {
    pub sound: Sound,
    /// Why there is no sound, in words.
    pub trouble: Option<String>,
    /// Loudest sample of the last half second, 0 to 32768.
    pub peak: i32,
    pub wwv_signal: bool,
    pub wwv_synced: bool,
    pub wwv: Option<Time>,
    /// Seconds of sound since `wwv` was heard.
    pub wwv_ago_s: u32,
    pub hell_hz: u32,
    pub hell_signal: bool,
    /// Columns made since the start; the last of them are in `hell`.
    pub hell_count: u64,
    pub hell: VecDeque<[u8; TALL_ROWS]>,
    /// Second of the minute being heard; `None`: waiting for a minute to
    /// begin.
    pub jt_second: Option<u32>,
    /// Minutes tried.
    pub jt_minutes: u32,
    pub jt: VecDeque<Line>,
}

pub struct Listener {
    rate: u32,
    /// Recorded sound: minutes count from its start, not from UTC.
    recording: bool,
    resample: Option<Resampler>,
    heard: Heard,
    peak: (i32, u32),
    wwv: Option<wwv::Receiver>,
    /// Samples since the last WWV minute.
    since_wwv: u32,
    hell: PictureRx,
    jt65: Box<jt65::rx::Receiver>,
    /// One JT9 receiver hears 1778 Hz, so there is one for each half.
    jt9: [Box<jt9::rx::Receiver>; 2],
    /// The minute last seen, and whether its sound is being taken.
    minute: Option<i64>,
    taking: bool,
}

impl Listener {
    /// `rate` is one of [`crate::pcm::RATES`]; `None` for any other.
    pub fn new(rate: u32, recording: bool, hell_hz: u32) -> Option<Self> {
        let mut resample = None;
        if rate != RATE {
            let mut r = Resampler::new();
            if !r.configure(rate, RATE) {
                return None;
            }
            resample = Some(r);
        }
        let mut jt65 = Box::new(jt65::rx::Receiver::new());
        jt65.configure(jt65::Submode::A, 200, 2_700);
        let jt9 = JT9_HZ.map(|(from, to)| {
            let mut r = Box::new(jt9::rx::Receiver::new());
            r.configure(from, to);
            r
        });
        let mut hell = PictureRx::new(RATE, hell_hz as f32, Keying::Tone);
        hell.set_auto(true);
        Some(Listener {
            rate,
            recording,
            resample,
            heard: Heard {
                sound: Sound::Waiting,
                hell_hz,
                ..Heard::default()
            },
            peak: (0, 0),
            wwv: wwv::Receiver::new(RATE),
            since_wwv: 0,
            hell,
            jt65,
            jt9,
            minute: None,
            taking: false,
        })
    }

    pub fn heard(&self) -> &Heard {
        &self.heard
    }

    /// Sound went missing: what was half received is worth nothing.
    pub fn gap(&mut self) {
        if let Some(w) = &mut self.wwv {
            w.reset();
        }
        self.taking = false;
        self.minute = None;
        self.heard.jt_second = None;
    }

    /// Samples, the first of them heard at `at`: ms since 1970, or since the
    /// start of a recording.
    pub fn push(&mut self, x: &[i16], at: i64) {
        self.level(x);
        let mut y = Vec::with_capacity(x.len());
        match &mut self.resample {
            None => y.extend_from_slice(x),
            Some(r) => x.iter().for_each(|v| r.push(*v, |o| y.push(o))),
        }
        for (i, piece) in y.chunks(STEP).enumerate() {
            let ms = |n: usize| i64::try_from(n * 1000 / RATE as usize).unwrap_or(0);
            let from = at + ms(i * STEP);
            self.time(piece, from + ms(piece.len()));
            self.picture(piece);
            self.minute(piece, from);
        }
    }

    /// Nothing has come for a while.
    pub fn waiting(&mut self) {
        self.heard.sound = Sound::Waiting;
        self.heard.peak = 0;
        self.heard.wwv_signal = false;
        self.heard.hell_signal = false;
        self.heard.jt_second = None;
    }

    /// Something is wrong with the source, in words for the operator.
    pub fn trouble(&mut self, why: String) {
        self.heard.trouble = Some(why);
    }

    /// No more sound is coming.
    pub fn end(&mut self) {
        self.decode();
        self.heard.sound = Sound::Ended;
        self.heard.peak = 0;
        self.heard.jt_second = None;
        self.heard.wwv_signal = false;
        self.heard.hell_signal = false;
    }

    fn level(&mut self, x: &[i16]) {
        for v in x {
            self.peak.0 = self.peak.0.max(i32::from(*v).abs());
            self.peak.1 += 1;
            if self.peak.1 >= self.rate / 2 {
                self.heard.peak = self.peak.0;
                self.heard.sound = match self.peak.0 {
                    p if p < QUIET => Sound::Silent,
                    p if p >= 32_767 => Sound::TooLoud,
                    _ => Sound::Good,
                };
                self.peak = (0, 0);
            }
        }
    }

    fn time(&mut self, x: &[i16], end: i64) {
        let Some(w) = &mut self.wwv else { return };
        let mut got = None;
        w.push(x, |d| got = Some(d));
        // on a dead line there is nothing to stand out from
        self.heard.wwv_signal = w.signal() && self.heard.sound != Sound::Silent;
        self.heard.wwv_synced = w.synced();
        self.since_wwv = (self.since_wwv).saturating_add(u32::try_from(x.len()).unwrap_or(0));
        self.heard.wwv_ago_s = self.since_wwv / RATE;
        let Some(d) = got else { return };
        self.since_wwv = 0;
        self.heard.wwv_ago_s = 0;
        let ahead = end - i64::from(d.since_ref_ms) - unix_ms(&d.tc);
        let ut1 = i8::try_from(d.tc.ut1_dsec).unwrap_or(0);
        self.heard.wwv = Some(Time {
            utc: format!(
                "{}-{:02}-{:02} {:02}:{:02}",
                d.tc.year, d.tc.month, d.tc.day, d.tc.hour, d.tc.minute
            ),
            confidence: d.tc.confidence,
            agree: d.agree,
            dst: d.tc.dst2,
            leap_warning: d.tc.leap_warning,
            ut1_dsec: if d.tc.ut1_positive { ut1 } else { -ut1 },
            clock_ahead_ms: (!self.recording && d.agree >= WWV_AGREE).then_some(ahead),
        });
    }

    fn picture(&mut self, x: &[i16]) {
        let h = &mut self.heard;
        self.hell.push(x, &mut |c| {
            h.hell_count += 1;
            if h.hell.len() >= HELL_KEEP {
                h.hell.pop_front();
            }
            h.hell.push_back(*c);
        });
        h.hell_signal = self.hell.signal_present();
    }

    fn minute(&mut self, x: &[i16], at: i64) {
        let m = at.div_euclid(MINUTE_MS);
        let first = self.minute.is_none();
        // a time that wavers back over the border is not a new minute
        if self.minute.is_none_or(|was| m > was) {
            self.decode();
            // only a minute heard from its beginning is worth taking
            if !first || at.rem_euclid(MINUTE_MS) < 500 {
                self.jt65.start();
                self.jt9.iter_mut().for_each(|r| r.start());
                self.taking = true;
            }
            self.minute = Some(m);
        }
        if self.taking {
            self.jt65.push(x);
            self.jt9.iter_mut().for_each(|r| r.push(x));
            self.heard.jt_second = Some(self.jt65.seconds());
            if self.jt65.frames() >= jt65::rx::HOPS
                && self.jt9.iter().all(|r| r.frames() >= jt9::rx::HOPS)
            {
                self.decode();
            }
        } else if self.heard.jt_second.is_some_and(|s| s < 60) && !first {
            self.heard.jt_second = u32::try_from(at.rem_euclid(MINUTE_MS) / 1000).ok();
        }
    }

    fn decode(&mut self) {
        if !std::mem::take(&mut self.taking) || self.jt65.seconds() < JT_WHOLE_S {
            return;
        }
        let minute = self.minute.unwrap_or(0) * MINUTE_MS;
        let time = if self.recording {
            format!("+{}", hhmm(minute))
        } else {
            hhmm(minute)
        };
        self.jt65.finish();
        for r in &mut self.jt9 {
            r.finish();
        }
        let line = |mode, snr: f32, dt_s, hz: f32, text: &str| Line {
            time: time.clone(),
            mode,
            snr_db: snr.round() as i32,
            dt_s,
            hz: hz.round() as i32,
            text: text.to_string(),
        };
        let mut new: Vec<Line> = (self.jt65.decodes().iter())
            .map(|d| line("JT65", d.snr_db, d.dt_s, d.freq_hz, d.text.as_str()))
            .chain(
                (self.jt9.iter().flat_map(|r| r.decodes()))
                    .map(|d| line("JT9", d.snr_db, d.dt_s, d.freq_hz, d.text.as_str())),
            )
            .collect();
        new.sort_by(|a, b| (a.mode, a.hz).cmp(&(b.mode, b.hz)));
        // heard by both JT9 receivers, where they meet
        new.dedup_by(|a, b| a.mode == b.mode && a.text == b.text && (a.hz - b.hz).abs() <= 2);
        self.heard.jt.extend(new);
        while self.heard.jt.len() > LINES_KEEP {
            self.heard.jt.pop_front();
        }
        self.heard.jt_minutes += 1;
    }
}
