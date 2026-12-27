//! When was a sample heard? And dates, from seconds since 1970.

use wwv::code::TimeCode;

pub const MINUTE_MS: i64 = 60_000;
/// Sound this much later than it should be means some went missing.
const GAP_MS: i64 = 2_000;
/// A sound card's clock may be this much off, in parts per million.
const DRIFT_PPM: i64 = 200;

/// The computer's time for each sample of a live sound.
///
/// Sound comes in lumps, each some time after it was heard, never before. So
/// the lump that came soonest gives the best time, and the others follow from
/// counting samples. The best time ages slowly, for sound cards that run slow.
#[derive(Default)]
pub struct Timeline {
    samples: u64,
    /// Time of sample 0 (ms), and the sample count when that was found.
    zero: Option<(i64, u64)>,
}

impl Timeline {
    /// `n` more samples at `rate`, the last of them in hand at `now` (ms since
    /// 1970). Gives the time of the first of them, and whether sound went
    /// missing (or the computer's clock was set) before them.
    pub fn block(&mut self, n: usize, rate: u32, now: i64) -> (i64, bool) {
        let ms = |samples: u64| {
            i64::try_from(samples.saturating_mul(1000) / u64::from(rate.max(1))).unwrap_or(i64::MAX)
        };
        let first = self.samples;
        self.samples += n as u64;
        let seen = now - ms(self.samples);
        let Some((zero, at)) = self.zero else {
            self.zero = Some((seen, self.samples));
            return (seen + ms(first), false);
        };
        let aged = zero + ms(self.samples.saturating_sub(at)) * DRIFT_PPM / 1_000_000;
        if (seen - aged).abs() > GAP_MS {
            self.zero = Some((seen, self.samples));
            return (seen + ms(first), true);
        }
        if seen <= aged {
            self.zero = Some((seen, self.samples));
        }
        (seen.min(aged) + ms(first), false)
    }
}

/// Days since 1970-01-01 of 1 January of `year` (1970 or later).
fn new_year(year: i64) -> i64 {
    let y = year - 1;
    365 * (year - 1970) + (y / 4 - y / 100 + y / 400) - (1969 / 4 - 1969 / 100 + 1969 / 400)
}

/// The start of a WWV minute, ms since 1970.
pub fn unix_ms(tc: &TimeCode) -> i64 {
    let days = new_year(i64::from(tc.year)) + i64::from(tc.day_of_year) - 1;
    ((days * 24 + i64::from(tc.hour)) * 60 + i64::from(tc.minute)) * MINUTE_MS
}

/// "20:08" in UTC.
pub fn hhmm(ms: i64) -> String {
    let m = ms.div_euclid(MINUTE_MS).rem_euclid(24 * 60);
    format!("{:02}:{:02}", m / 60, m % 60)
}
