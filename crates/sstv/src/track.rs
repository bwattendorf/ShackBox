//! The line clock that carries a picture through a fade, and the watch for
//! a picture whose VIS code was not heard (issue #298). Our own design;
//! the same in the firmware's receiver of the other modes
//! (firmware/src/app/sstv_pd.c, where it is described too). Integers, and
//! no buffer but the few numbers here.

use crate::{ns_to_samples, Family, Mode, ALL_MODES, F_SYNC};

/// Syncs that make the clock a clock: before, the last sync found serves.
const TRAINED: i64 = 6;
/// A sync agrees with the one before within this (1/16 sample).
const AGREE: i64 = 8 * 16;
/// Syncs running, elsewhere than expected, that set the clock anew.
const ELSEWHERE: u8 = 4;

/// 1/16 samples at the receive rate for a time in nanoseconds.
pub(crate) fn sixteenths(ns: i64) -> i64 {
    ns * 24 / 125_000
}

/// The straight line (least squares) through the syncs that two lines
/// running agree on: `x` the sync's number, `y` how far it was from where
/// our own clock alone would have it, in 1/16 sample. Noise neither moves
/// it nor stops it.
#[derive(Clone, Copy)]
pub(crate) struct Clock {
    n: i64,
    sx: i64,
    sxx: i64,
    sy: i64,
    sxy: i64,
    /// The newest sync in the sums.
    last: i64,
    /// The sync found last: in the sums once the next agrees.
    pend: Option<(i64, i64)>,
    /// Where the last sync taken was.
    y: i64,
    /// Syncs running that agree, each with the one before.
    pub(crate) run: u16,
    away: Option<(i64, i64)>,
    away_run: u8,
}

impl Clock {
    pub(crate) const NEW: Clock = Clock {
        n: 0,
        sx: 0,
        sxx: 0,
        sy: 0,
        sxy: 0,
        last: 0,
        pend: None,
        y: 0,
        run: 0,
        away: None,
        away_run: 0,
    };

    pub(crate) fn trained(&self) -> bool {
        self.n >= TRAINED
    }

    /// True once two syncs running agreed.
    pub(crate) fn locked(&self) -> bool {
        self.n > 0
    }

    fn slope16(&self) -> i64 {
        let den = self.n * self.sxx - self.sx * self.sx;
        if den > 0 {
            (self.n * self.sxy - self.sx * self.sy) * 16 / den
        } else {
            0
        }
    }

    /// Where the clock has sync `x`.
    pub(crate) fn at(&self, x: i64) -> i64 {
        if self.trained() {
            let den = self.n * self.sxx - self.sx * self.sx;
            let num = self.n * self.sxy - self.sx * self.sy;
            let tilt = if den > 0 {
                num * (self.n * x - self.sx) / den
            } else {
                0
            };
            (self.sy + tilt) / self.n
        } else {
            self.y
        }
    }

    /// How many samples each side of its place sync `x` can be, when the
    /// clock is trained: the more the longer it is since one was heard.
    pub(crate) fn spread(&self, x: i64) -> i64 {
        12 + 14 * (x - self.last) / self.n.max(1)
    }

    /// Syncs gone by since the last one in the sums.
    pub(crate) fn since(&self, x: i64) -> i64 {
        x - self.last
    }

    pub(crate) fn add(&mut self, x: i64, y: i64) {
        self.n += 1;
        self.sx += x;
        self.sxx += x * x;
        self.sy += y;
        self.sxy += x * y;
        self.last = x;
        self.y = y;
    }

    /// Sync `x` found at `y`; `line` is the time between syncs, 1/16 sample.
    /// With the signal `gone` only the fourth one running counts (fewer of
    /// noise agree too often).
    pub(crate) fn hit(&mut self, x: i64, y: i64, line: i64, gone: bool) {
        let (want, lim) = if self.trained() {
            (self.slope16() / 16, AGREE)
        } else {
            // The sender's clock is not known yet: 0.5 %.
            (0, AGREE + line / 200)
        };
        match self.pend {
            Some((px, py)) if px == x - 1 && (y - py - want).abs() <= lim => {
                self.run = self.run.saturating_add(1);
                if !gone || self.run > 3 {
                    self.add(px, py);
                }
            }
            _ => self.run = 1,
        }
        self.pend = Some((x, y));
        self.y = y;
        self.away_run = 0;
    }

    /// Sync `x` not found where it should be.
    pub(crate) fn miss(&mut self) {
        self.pend = None;
        self.run = 0;
    }

    /// Sync `x` found at `y`, away from its place: true once `ELSEWHERE` of
    /// them have run, and the clock starts again from them (audio was
    /// dropped, or the clock was wrong).
    pub(crate) fn elsewhere(&mut self, x: i64, y: i64) -> bool {
        let want = self.slope16() / 16;
        self.away_run = match self.away {
            Some((ax, ay)) if ax == x - 1 && (y - ay - want).abs() <= AGREE => self.away_run + 1,
            _ => 1,
        };
        self.away = Some((x, y));
        if self.away_run < ELSEWHERE {
            return false;
        }
        *self = Clock::NEW;
        true
    }
}

/// Frequencies averaged to look for syncs.
const AVG: usize = 8;
/// Frequencies kept: the average's, and those since a sync's end.
pub(crate) const KEEP: usize = 16;
/// Under this (Hz) the average is a sync.
const LOW: f32 = 1350.0;
/// Syncs running that start a picture, and for Robot 36, whose lines are
/// half as long as any other's.
const RUN: usize = 5;
const RUN_R36: usize = 7;
/// Samples a sync may be from its place.
const PLACE: i64 = 6;

/// A sync seen without a picture: where it ended, its tone less 1200 Hz,
/// and the tone at the place of Robot 36's separator in the line before it.
#[derive(Clone, Copy)]
struct Pulse {
    end: i64,
    off: f32,
    sep: f32,
}

/// The watch for syncs of a picture whose VIS was not heard.
///
/// Every mode's syncs have a length and a spacing of their own (the four
/// half-height modes share theirs with a full one, which is then taken). A
/// run of `RUN` of them (`RUN_R36` for Robot 36) with nothing else like a
/// sync between, each its length, each within `PLACE` samples of its place,
/// at one tone, and hardly anything between them above the picture's band,
/// is a picture.
#[derive(Clone, Copy)]
pub(crate) struct Watch {
    pub(crate) f: [f32; KEEP],
    sum_tone: f32,
    n_tone: u32,
    sum_sep: f32,
    n_sep: u32,
    /// Where the pulse now began, if in one.
    from: Option<i64>,
    /// Where the last one ended.
    end: i64,
    odd: i64,
    /// The length of the run's syncs (`kind_of`).
    kind: u8,
    n: usize,
    p: [Pulse; RUN_R36],
}

/// A picture found by its syncs.
pub(crate) struct Found {
    pub(crate) mode: Mode,
    /// The end of the last sync heard.
    pub(crate) end: i64,
    /// Robot 36: the line that began there is an odd one.
    pub(crate) odd: bool,
    pub(crate) off: f32,
    /// How many syncs make the run.
    pub(crate) n: usize,
}

/// The kinds of sync by length: 1 about 5 ms (Martin, Wraase), 2 9 ms
/// (Scottie, Robot), 3 20 ms (PD); 0 none of them.
fn kind_of(len: i64) -> u8 {
    match len {
        44..=82 => 1,
        84..=132 => 2,
        216..=264 => 3,
        _ => 0,
    }
}

impl Watch {
    pub(crate) const NEW: Watch = Watch {
        f: [0.0; KEEP],
        sum_tone: 0.0,
        n_tone: 0,
        sum_sep: 0.0,
        n_sep: 0,
        from: None,
        end: 0,
        odd: 0,
        kind: 0,
        n: 0,
        p: [Pulse {
            end: 0,
            off: 0.0,
            sep: 0.0,
        }; RUN_R36],
    };

    pub(crate) fn forget(&mut self) {
        self.n = 0;
        self.from = None;
    }

    /// Sync `i` of the run (0 the newest): where it ended.
    pub(crate) fn end_of(&self, i: usize) -> i64 {
        self.p[i].end
    }

    /// The frequency of sample `i`; true when a sync has just ended that
    /// makes a run long enough to ask `found`.
    pub(crate) fn push(&mut self, i: i64, f: f32) -> bool {
        self.f[i as usize % KEEP] = f;
        let mut avg = 0.0;
        for k in 0..AVG {
            avg += self.f[(i as usize).wrapping_sub(k) % KEEP];
        }
        avg /= AVG as f32;
        if avg < LOW {
            match self.from {
                None => {
                    self.from = Some(i);
                    self.sum_tone = 0.0;
                    self.n_tone = 0;
                }
                // The average's own edge gone by.
                Some(a) if i - a > 20 => {
                    self.sum_tone += f;
                    self.n_tone += 1;
                }
                _ => {}
            }
            return false;
        }
        let end = i - AVG as i64 / 2;
        if let Some(a) = self.from.take() {
            let len = i - a;
            if len <= 24 {
                self.odd += len; // a click
                return false;
            }
            let kind = kind_of(len);
            if kind == 0 || kind != self.kind || self.odd > (end - self.end) / 8 {
                self.n = 0;
            }
            self.kind = kind;
            let off = self.sum_tone / self.n_tone.max(1) as f32 - F_SYNC;
            if kind != 0 && off.abs() <= 100.0 {
                self.p.copy_within(0..RUN_R36 - 1, 1);
                self.p[0] = Pulse {
                    end,
                    off,
                    sep: self.sum_sep / self.n_sep.max(1) as f32,
                };
                self.n = (self.n + 1).min(RUN_R36);
            } else {
                self.n = 0;
            }
            self.end = end;
            self.odd = 0;
            self.sum_sep = 0.0;
            self.n_sep = 0;
            return self.n >= RUN;
        }
        if avg > 2450.0 {
            self.odd += 1;
        }
        // Robot 36's separator: 91 to 95.5 ms after the sync.
        if (1092 + 8..1146 - 8).contains(&(i - self.end)) {
            self.sum_sep += f;
            self.n_sep += 1;
        }
        false
    }

    /// The mode of `enabled` (a bit per code) the run is a picture of.
    pub(crate) fn found(&self, enabled: u32) -> Option<Found> {
        // Modes that share their syncs: the first, or none if it is off.
        ALL_MODES
            .iter()
            .find_map(|m| self.is(*m))
            .filter(|f| enabled & (1 << (f.mode.code() - 1)) != 0)
    }

    fn is(&self, mode: Mode) -> Option<Found> {
        let r36 = mode.family() == Family::Robot36;
        let need = if r36 { RUN_R36 } else { RUN };
        if self.n < need || kind_of(ns_to_samples(mode.sync_ns()) as i64) != self.kind {
            return None;
        }
        let gaps = need as i64 - 1;
        let line = sixteenths(mode.line_ns() as i64);
        let newest = self.p[0];
        let mean = (newest.end - self.p[need - 1].end) * 16 / gaps;
        if (mean - line).abs() > line / 1000 + 8 {
            return None;
        }
        for (i, p) in self.p[..need].iter().enumerate() {
            let at = (newest.end - p.end) * 16 - i as i64 * mean;
            if at.abs() > PLACE * 16 || (p.off - newest.off).abs() > 40.0 {
                return None;
            }
        }
        if r36 {
            // Its separators are 1500 and 2300 Hz by turns.
            for i in 0..need - 2 {
                let (a, b) = (self.p[i].sep, self.p[i + 1].sep);
                let up = (a > b) == (i % 2 == 0);
                if (a - b).abs() < 400.0 || up != (newest.sep > self.p[1].sep) {
                    return None;
                }
            }
        }
        Some(Found {
            mode,
            end: newest.end,
            // The line before that sync was an even one (1500 Hz).
            odd: r36 && newest.sep < self.p[1].sep,
            off: newest.off,
            n: need,
        })
    }
}

/// Blocks of 5 ms kept to find a VIS code during a picture.
const BLOCKS: usize = 80;
const BLOCK: u32 = 60;

/// The watch for a VIS code while a picture is on: 5 ms means of the
/// frequency, less 1700 Hz.
#[derive(Clone, Copy)]
pub(crate) struct VisWatch {
    b: [i16; BLOCKS],
    /// Blocks done since the picture began.
    n: u32,
    sum: f32,
    have: u32,
}

impl VisWatch {
    pub(crate) const NEW: VisWatch = VisWatch {
        b: [0; BLOCKS],
        n: 0,
        sum: 0.0,
        have: 0,
    };

    /// Mean of `len` blocks, the first of them `back` blocks ago.
    fn mean(&self, back: u32, len: u32) -> f32 {
        let mut s = 0i32;
        for k in 0..len {
            s += i32::from(self.b[(self.n - back + k) as usize % BLOCKS]);
        }
        s as f32 / len as f32 + crate::FC
    }

    /// The frequency of the next sample; the VIS code and the tuning error,
    /// when its stop bit is ending now.
    pub(crate) fn push(&mut self, f: f32) -> Option<(u8, f32)> {
        self.sum += f - crate::FC;
        self.have += 1;
        if self.have < BLOCK {
            return None;
        }
        self.b[self.n as usize % BLOCKS] = (self.sum / BLOCK as f32) as i16;
        self.sum = 0.0;
        self.have = 0;
        self.n += 1;
        // As many as the code and 90 ms of leader take, all of this picture's
        // time: the code that started it is not read again.
        if self.n < 78 {
            return None;
        }
        // Each bit is six blocks: its middle four.
        let bit = |k: u32| self.mean(60 - 6 * k - 1, 4);
        let (start, stop) = (bit(0), bit(9));
        let tune = (start + stop) / 2.0 - F_SYNC;
        if tune.abs() > 100.0
            || (start - stop).abs() > 80.0
            || (self.mean(77, 8) - 1900.0 - tune).abs() > 50.0
            || (self.mean(69, 8) - 1900.0 - tune).abs() > 50.0
        {
            return None;
        }
        let (mut v, mut ones) = (0u8, 0);
        for k in 0..8 {
            let m = bit(k + 1) - tune - F_SYNC;
            if (m.abs() - 100.0).abs() > 60.0 {
                return None;
            }
            if m < 0.0 {
                ones += 1;
                if k < 7 {
                    v |= 1 << k;
                }
            }
        }
        (ones % 2 == 0).then_some((v, tune))
    }
}
