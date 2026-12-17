//! How long the battery will last.
//!
//! [`Estimator`] takes battery level samples (per mille, 0..=1000) with a
//! time in seconds, keeps up to [`SLOTS`] of them spread over the last
//! [`BatteryConfig::window_s`], fits a straight line (least squares) and
//! reads the time left from its slope. The fit smooths the steps of a
//! level that is only reported in whole percent and the noise of a level
//! read from voltage under changing load.
//!
//! It says [`Estimate::Unknown`] until there is enough data: at least
//! [`BatteryConfig::min_samples`] samples over at least
//! [`BatteryConfig::min_span_s`]. If the level has not fallen by
//! [`BatteryConfig::min_drop_permille`] by then, the answer is only a
//! lower bound ([`Estimate::AtLeast`]). A rise (charger connected,
//! battery swapped) starts over.
//!
//! No hardware figures are built in. A level from a voltage needs the
//! operator's own [`VoltageCurve`], and the effect of a power-saving
//! profile ([`Profile`], [`scale_minutes`]) needs current-draw figures
//! measured on the radio with a meter. These are inputs here, never
//! guesses.

/// Samples kept.
pub const SLOTS: usize = 32;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct BatteryConfig {
    /// Samples older than this (from the newest) are dropped.
    pub window_s: u32,
    /// The kept samples must span at least this long.
    pub min_span_s: u32,
    pub min_samples: u8,
    /// The fitted fall over the span needed before giving a time.
    pub min_drop_permille: u16,
    /// A level this much above the last kept sample means charging or a
    /// new battery: start over.
    pub rise_permille: u16,
}

impl BatteryConfig {
    pub const DEFAULT: BatteryConfig = BatteryConfig {
        window_s: 7200,
        min_span_s: 900,
        min_samples: 6,
        min_drop_permille: 20,
        rise_permille: 30,
    };
}

impl Default for BatteryConfig {
    fn default() -> Self {
        Self::DEFAULT
    }
}

/// The answer.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Estimate {
    /// Not enough data yet.
    Unknown,
    /// The level went up: charging or a fresh battery. Estimates start
    /// again once it falls.
    Charging,
    /// The level is falling too slowly to measure yet: at least this many
    /// minutes.
    AtLeast(u32),
    /// About this many minutes left at the present rate.
    Minutes(u32),
}

/// Fits the level over time.
#[derive(Clone, Debug)]
pub struct Estimator {
    cfg: BatteryConfig,
    t: [u32; SLOTS],
    lvl: [u16; SLOTS],
    len: usize,
    charging: bool,
}

impl Estimator {
    pub const fn new(cfg: BatteryConfig) -> Self {
        Estimator {
            cfg,
            t: [0; SLOTS],
            lvl: [0; SLOTS],
            len: 0,
            charging: false,
        }
    }

    pub fn reset(&mut self) {
        self.len = 0;
        self.charging = false;
    }

    /// Samples kept now.
    pub fn kept(&self) -> usize {
        self.len
    }

    /// A level sample. `t_s` is seconds from any fixed start; a time that
    /// goes backwards starts over. Levels over 1000 are ignored.
    pub fn sample(&mut self, t_s: u32, permille: u16) {
        if permille > 1000 {
            return;
        }
        if self.len > 0 {
            let last_t = self.t[self.len - 1];
            let last_l = self.lvl[self.len - 1];
            if t_s < last_t {
                self.reset();
            } else if permille >= last_l.saturating_add(self.cfg.rise_permille) {
                self.reset();
                self.charging = true;
            } else if t_s - last_t < self.cfg.window_s / SLOTS as u32 {
                // Too close to the last kept one: keep the newer level in
                // its place only if the slot is the only one.
                if self.len == 1 {
                    self.lvl[0] = permille;
                }
                if permille < last_l {
                    self.charging = false;
                }
                return;
            }
        }
        if self.len > 0 && permille < self.lvl[self.len - 1] {
            self.charging = false;
        }
        if self.len == SLOTS {
            self.drop_oldest();
        }
        self.t[self.len] = t_s;
        self.lvl[self.len] = permille;
        self.len += 1;
        while self.len > 1 && t_s - self.t[0] > self.cfg.window_s {
            self.drop_oldest();
        }
    }

    fn drop_oldest(&mut self) {
        self.t.copy_within(1..self.len, 0);
        self.lvl.copy_within(1..self.len, 0);
        self.len -= 1;
    }

    pub fn estimate(&self) -> Estimate {
        let n = self.len;
        if n < (self.cfg.min_samples as usize).max(2) {
            return if self.charging {
                Estimate::Charging
            } else {
                Estimate::Unknown
            };
        }
        let t0 = self.t[0];
        let span = self.t[n - 1] - t0;
        if span < self.cfg.min_span_s {
            return if self.charging {
                Estimate::Charging
            } else {
                Estimate::Unknown
            };
        }
        let (mut sx, mut sy, mut sxx, mut sxy) = (0i128, 0i128, 0i128, 0i128);
        for i in 0..n {
            let x = i128::from(self.t[i] - t0);
            let y = i128::from(self.lvl[i]);
            sx += x;
            sy += y;
            sxx += x * x;
            sxy += x * y;
        }
        let nn = n as i128;
        let num = nn * sxy - sx * sy; // slope = num / den, per mille a second
        let den = nn * sxx - sx * sx;
        if den <= 0 {
            return Estimate::Unknown;
        }
        let x_last = i128::from(span);
        // Fitted level now, times n*den.
        let fit_scaled = sy * den + num * (nn * x_last - sx);
        let fit_level = (fit_scaled / (nn * den)).clamp(0, 1000);
        // Fitted fall over the span.
        let drop = -num * x_last / den;
        if drop < i128::from(self.cfg.min_drop_permille) || num >= 0 {
            // Falls by less than min_drop in `span`: at least
            // level * span / min_drop seconds left.
            let floor = fit_level * x_last / i128::from(self.cfg.min_drop_permille.max(1)) / 60;
            return Estimate::AtLeast(clamp_u32(floor));
        }
        // seconds = fit_level / (-slope) = fit_level * den / -num
        let secs = fit_level * den / -num;
        Estimate::Minutes(clamp_u32(secs / 60))
    }
}

fn clamp_u32(v: i128) -> u32 {
    v.clamp(0, i128::from(u32::MAX)) as u32
}

/// The operator's voltage-to-level table, from their own measurements of
/// their own battery (rest voltage against capacity used). Points must
/// rise in voltage and not fall in level.
#[derive(Clone, Copy, Debug)]
pub struct VoltageCurve<'a> {
    points: &'a [(u16, u16)],
}

impl<'a> VoltageCurve<'a> {
    /// `points` are (millivolts, per mille). `None` unless there are at
    /// least two, voltages strictly rising, levels not falling, levels
    /// at most 1000.
    pub fn new(points: &'a [(u16, u16)]) -> Option<Self> {
        let ok = points.len() >= 2
            && points.iter().all(|p| p.1 <= 1000)
            && points
                .windows(2)
                .all(|w| w[0].0 < w[1].0 && w[0].1 <= w[1].1);
        ok.then_some(VoltageCurve { points })
    }

    /// Level for a voltage, linear between points, held at the ends.
    pub fn permille(&self, mv: u16) -> u16 {
        let (first, last) = match (self.points.first(), self.points.last()) {
            (Some(f), Some(l)) => (*f, *l),
            _ => return 0,
        };
        if mv <= first.0 {
            return first.1;
        }
        if mv >= last.0 {
            return last.1;
        }
        for w in self.points.windows(2) {
            let (a, b) = (w[0], w[1]);
            if mv <= b.0 {
                let dv = u32::from(mv - a.0);
                let span = u32::from(b.0 - a.0);
                let dl = u32::from(b.1 - a.1);
                return a.1 + (dl * dv / span) as u16;
            }
        }
        last.1
    }
}

/// What draws current, as measured by the operator (milliamps).
/// Example use: one `Profile` for normal operation and one for the
/// emergency power-saving settings; [`Profile::draw_ma`] of each goes to
/// [`scale_minutes`].
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Profile {
    /// Receiving with the screen off, everything optional off.
    pub base_ma: u32,
    /// The screen's backlight at full brightness.
    pub screen_full_ma: u32,
    /// Brightness used, 0..=100 percent (backlight draw taken as
    /// proportional: check this on the radio).
    pub brightness_pct: u8,
    pub gps_ma: u32,
    pub gps_on: bool,
    pub wifi_ma: u32,
    pub wifi_on: bool,
    pub bluetooth_ma: u32,
    pub bluetooth_on: bool,
}

impl Profile {
    pub fn draw_ma(&self) -> u32 {
        let pct = u32::from(self.brightness_pct.min(100));
        let on = |b: bool, ma: u32| if b { ma } else { 0 };
        self.base_ma
            .saturating_add(self.screen_full_ma.saturating_mul(pct) / 100)
            .saturating_add(on(self.gps_on, self.gps_ma))
            .saturating_add(on(self.wifi_on, self.wifi_ma))
            .saturating_add(on(self.bluetooth_on, self.bluetooth_ma))
    }
}

/// Minutes left if the draw changes from `draw_now_ma` (what the estimate
/// was measured under) to `draw_new_ma`: the same charge at the new rate.
/// `None` if either draw is zero.
pub fn scale_minutes(minutes: u32, draw_now_ma: u32, draw_new_ma: u32) -> Option<u32> {
    if draw_now_ma == 0 || draw_new_ma == 0 {
        return None;
    }
    let m = u64::from(minutes) * u64::from(draw_now_ma) / u64::from(draw_new_ma);
    Some(m.min(u64::from(u32::MAX)) as u32)
}

/// Minutes from a known capacity: level (per mille) of `capacity_mah` at
/// `draw_ma`. `None` if the draw is zero.
pub fn minutes_from_capacity(permille: u16, capacity_mah: u32, draw_ma: u32) -> Option<u32> {
    if draw_ma == 0 {
        return None;
    }
    let mah = u64::from(capacity_mah) * u64::from(permille.min(1000)) / 1000;
    Some((mah * 60 / u64::from(draw_ma)).min(u64::from(u32::MAX)) as u32)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A battery falling at `rate` per mille an hour, read in whole
    /// percent with +-1 % noise, sampled every `step` s for `secs`.
    struct Sim {
        seed: u32,
    }

    impl Sim {
        fn noise(&mut self) -> i32 {
            self.seed = self
                .seed
                .wrapping_mul(1_664_525)
                .wrapping_add(1_013_904_223);
            (self.seed >> 16) as i32 % 3 - 1
        }
        fn level(&mut self, start: i32, rate_ph: i32, t: u32) -> u16 {
            let true_pm = start - rate_ph * t as i32 / 3600;
            let pct = (true_pm / 10 + self.noise()).clamp(0, 100);
            (pct * 10) as u16
        }
    }

    #[test]
    fn unknown_until_enough_then_converges() {
        // 100 % to empty in 10 h: 100 per mille an hour.
        let mut e = Estimator::new(BatteryConfig::default());
        let mut s = Sim { seed: 7 };
        let mut t = 0u32;
        while t < 900 {
            e.sample(t, s.level(1000, 100, t));
            assert_eq!(e.estimate(), Estimate::Unknown, "at {t} s");
            t += 30;
        }
        let mut errs = Vec::new();
        while t <= 5 * 3600 {
            e.sample(t, s.level(1000, 100, t));
            if t >= 3600 && t.is_multiple_of(600) {
                let truth = (1000 - 100 * t as i64 / 3600) * 60 / 100; // minutes
                match e.estimate() {
                    Estimate::Minutes(m) => {
                        let err = (m as i64 - truth).abs() * 100 / truth;
                        errs.push(err);
                        // Within 20 % after an hour, 8 % once the window
                        // (2 h) is full.
                        let limit = if t >= 7200 { 8 } else { 20 };
                        assert!(err <= limit, "at {t} s: {m} min, truth {truth} min");
                        println!("at {t} s: {m} min, truth {truth} min, {err} %");
                    }
                    other => panic!("at {t} s: {other:?}"),
                }
            }
            t += 30;
        }
        assert!(!errs.is_empty());
        let worst = errs.iter().copied().max().unwrap_or(100);
        let mean = errs.iter().sum::<i64>() / errs.len() as i64;
        println!("worst {worst} %, mean {mean} %");
        assert!(mean <= 5, "worst {worst} %, mean {mean} %");
    }

    #[test]
    fn faster_drain_gives_shorter_time() {
        let run = |rate: i32| {
            let mut e = Estimator::new(BatteryConfig::default());
            let mut s = Sim { seed: 3 };
            for k in 0..=120 {
                let t = k * 30;
                e.sample(t, s.level(900, rate, t));
            }
            e.estimate()
        };
        match (run(100), run(300)) {
            (Estimate::Minutes(slow), Estimate::Minutes(fast)) => {
                assert!(fast * 2 < slow, "slow {slow} fast {fast}");
            }
            other => panic!("{other:?}"),
        }
    }

    #[test]
    fn flat_level_is_only_a_lower_bound() {
        let mut e = Estimator::new(BatteryConfig::default());
        for k in 0..=60 {
            e.sample(k * 60, 800);
        }
        match e.estimate() {
            // 800 per mille, under 20 per mille in 3600 s: at least 40 h.
            Estimate::AtLeast(m) => assert!(m >= 40 * 60, "{m}"),
            other => panic!("{other:?}"),
        }
    }

    #[test]
    fn rise_means_charging_and_starts_over() {
        let mut e = Estimator::new(BatteryConfig::default());
        for k in 0..=60 {
            e.sample(k * 60, (900 - k * 3) as u16);
        }
        assert!(matches!(e.estimate(), Estimate::Minutes(_)));
        e.sample(3700, 1000);
        assert_eq!(e.estimate(), Estimate::Charging);
        assert_eq!(e.kept(), 1, "the old samples are gone, the new one starts");
        // Falling again: unknown until enough data, then a time.
        e.sample(3800, 990);
        assert_eq!(e.estimate(), Estimate::Unknown);
        for k in 1..=40 {
            e.sample(3800 + k * 60, (990 - k * 3) as u16);
        }
        assert!(matches!(e.estimate(), Estimate::Minutes(_)));
    }

    #[test]
    fn time_going_backwards_starts_over() {
        let mut e = Estimator::new(BatteryConfig::default());
        for k in 0..=60 {
            e.sample(10_000 + k * 60, (900 - k * 3) as u16);
        }
        assert!(matches!(e.estimate(), Estimate::Minutes(_)));
        e.sample(5, 700);
        assert_eq!(e.kept(), 1);
        assert_eq!(e.estimate(), Estimate::Unknown);
    }

    #[test]
    fn keeps_a_bounded_window() {
        let mut e = Estimator::new(BatteryConfig::default());
        for k in 0..10_000u32 {
            e.sample(k * 10, 1000 - (k / 20).min(1000) as u16);
            assert!(e.kept() <= SLOTS);
        }
    }

    #[test]
    fn voltage_curve() {
        // A made-up curve: the real one must be measured.
        let pts = [(6000u16, 0u16), (7000, 200), (7400, 600), (8200, 1000)];
        let c = match VoltageCurve::new(&pts) {
            Some(c) => c,
            None => panic!("curve refused"),
        };
        assert_eq!(c.permille(5000), 0);
        assert_eq!(c.permille(9000), 1000);
        assert_eq!(c.permille(7000), 200);
        assert_eq!(c.permille(7200), 400);
        let mut prev = 0;
        for mv in 5500..8500 {
            let p = c.permille(mv);
            assert!(p >= prev, "monotonic");
            prev = p;
        }
        assert!(VoltageCurve::new(&[(7000, 100)]).is_none());
        assert!(VoltageCurve::new(&[(7000, 100), (7000, 200)]).is_none());
        assert!(VoltageCurve::new(&[(7000, 300), (7100, 200)]).is_none());
        assert!(VoltageCurve::new(&[(7000, 300), (7100, 1001)]).is_none());
    }

    #[test]
    fn profile_and_scaling() {
        let normal = Profile {
            base_ma: 300,
            screen_full_ma: 200,
            brightness_pct: 100,
            gps_ma: 30,
            gps_on: true,
            wifi_ma: 100,
            wifi_on: true,
            bluetooth_ma: 20,
            bluetooth_on: true,
        };
        let saving = Profile {
            brightness_pct: 10,
            wifi_on: false,
            bluetooth_on: false,
            ..normal
        };
        assert_eq!(normal.draw_ma(), 650);
        assert_eq!(saving.draw_ma(), 350);
        assert!(saving.draw_ma() < normal.draw_ma());
        // Less draw, proportionally more time.
        assert_eq!(scale_minutes(350, 650, 350), Some(650));
        assert_eq!(scale_minutes(100, 0, 1), None);
        assert_eq!(minutes_from_capacity(500, 2000, 500), Some(120));
        assert_eq!(minutes_from_capacity(500, 2000, 0), None);
    }
}
