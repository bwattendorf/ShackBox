//! Starting emergency mode: a quick run of key presses, then a confirm
//! screen that cancels itself.
//!
//! Like a phone's emergency SOS, the operator presses one key quickly
//! [`PressConfig::presses`] times (4 or 5, a setting). The rules:
//!
//! - A press counts only if it is released within
//!   [`PressConfig::max_press_ms`]. A longer hold (power-off, or holding
//!   POWER to start the stock firmware) never counts: it clears the run, and
//!   the run is judged at each release, so four taps followed by a hold do
//!   nothing.
//! - Presses must follow each other within [`PressConfig::max_gap_ms`]
//!   (release to next press), and the first to the last press must start
//!   within [`PressConfig::window_ms`].
//! - Contact bounce: an edge closer than [`PressConfig::debounce_ms`] to the
//!   last accepted edge is ignored, so a chattering press is one press.
//!
//! The detector only asks for the confirm screen. [`Emergency`] then waits:
//! the operator must confirm deliberately (not before
//! [`ConfirmConfig::arm_ms`], so the end of a pocket-press burst cannot
//! confirm), and with no answer within [`ConfirmConfig::timeout_ms`] it
//! goes back to normal. Cancel is the default.
//!
//! Entering the mode yields [`Effects`]: what the caller should change on
//! screen and in power use. **There is no transmit field and no transmit
//! call here**: emergency mode never turns transmit on, and anything that
//! keys still goes through the firmware's transmit switch, power cap and
//! watchdog.
//!
//! Times are milliseconds from any free-running clock; wrap-around of the
//! `u32` is handled.

/// Settings for the press detector.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct PressConfig {
    /// Presses needed: 4 or 5.
    pub presses: u8,
    /// First press to last press (starts), at most this long.
    pub window_ms: u32,
    /// A press held longer than this is a hold, not a press.
    pub max_press_ms: u32,
    /// Release to the next press, at most this long.
    pub max_gap_ms: u32,
    /// Edges closer than this to the last accepted edge are bounce.
    pub debounce_ms: u32,
}

impl PressConfig {
    /// 5 presses in 3 s, each at most 400 ms, gaps at most 800 ms, 15 ms
    /// of bounce.
    pub const DEFAULT: PressConfig = PressConfig {
        presses: 5,
        window_ms: 3000,
        max_press_ms: 400,
        max_gap_ms: 800,
        debounce_ms: 15,
    };
}

impl Default for PressConfig {
    fn default() -> Self {
        Self::DEFAULT
    }
}

/// Why settings were refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ConfigError {
    /// `presses` is not 4 or 5.
    Presses,
    /// The times do not make sense together (zero, or bounce longer than
    /// a press, or a window too short for the presses).
    Times,
}

impl PressConfig {
    pub fn validate(&self) -> Result<(), ConfigError> {
        if !(4..=5).contains(&self.presses) {
            return Err(ConfigError::Presses);
        }
        let ok = self.debounce_ms > 0
            && self.debounce_ms < self.max_press_ms
            && self.max_gap_ms > self.debounce_ms
            && self.window_ms > self.max_press_ms
            && self.window_ms <= 10_000
            && self.max_press_ms <= 2_000
            && self.max_gap_ms <= 2_000;
        if ok {
            Ok(())
        } else {
            Err(ConfigError::Times)
        }
    }
}

const MAX_PRESSES: usize = 5;

/// Counts quick presses of one key.
#[derive(Clone, Debug)]
pub struct PressDetector {
    cfg: PressConfig,
    down: bool,
    down_at: u32,
    last_edge: Option<u32>,
    last_up: u32,
    starts: [u32; MAX_PRESSES],
    count: usize,
}

impl PressDetector {
    /// A detector with checked settings.
    pub fn new(cfg: PressConfig) -> Result<Self, ConfigError> {
        cfg.validate()?;
        Ok(PressDetector {
            cfg,
            down: false,
            down_at: 0,
            last_edge: None,
            last_up: 0,
            starts: [0; MAX_PRESSES],
            count: 0,
        })
    }

    pub fn config(&self) -> PressConfig {
        self.cfg
    }

    /// Presses counted so far in the current run.
    pub fn count(&self) -> usize {
        self.count
    }

    /// Forget the current run (the key's state is kept).
    pub fn reset(&mut self) {
        self.count = 0;
    }

    /// A key edge at `t_ms`. Returns true when the run is complete: show
    /// the confirm screen. Never true on a press that has not been
    /// released.
    pub fn key(&mut self, t_ms: u32, down: bool) -> bool {
        if let Some(e) = self.last_edge {
            if t_ms.wrapping_sub(e) < self.cfg.debounce_ms {
                return false;
            }
        }
        if down == self.down {
            // A repeated edge (a lost one, or bounce): nothing changes.
            return false;
        }
        self.last_edge = Some(t_ms);
        self.down = down;
        if down {
            self.down_at = t_ms;
            if self.count > 0 && t_ms.wrapping_sub(self.last_up) > self.cfg.max_gap_ms {
                self.count = 0;
            }
            return false;
        }
        // Released.
        if t_ms.wrapping_sub(self.down_at) > self.cfg.max_press_ms {
            // A hold: never part of a run.
            self.count = 0;
            return false;
        }
        self.last_up = t_ms;
        if self.count == MAX_PRESSES {
            self.drop_oldest();
        }
        if let Some(s) = self.starts.get_mut(self.count) {
            *s = self.down_at;
            self.count += 1;
        }
        while self.count > 1 && self.down_at.wrapping_sub(self.starts[0]) > self.cfg.window_ms {
            self.drop_oldest();
        }
        if self.count >= self.cfg.presses as usize {
            self.count = 0;
            return true;
        }
        false
    }

    fn drop_oldest(&mut self) {
        self.starts.copy_within(1.., 0);
        self.count = self.count.saturating_sub(1);
    }
}

/// Settings for the confirm screen.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct ConfirmConfig {
    /// No answer within this long: cancel.
    pub timeout_ms: u32,
    /// A confirm sooner than this after the screen appears is ignored.
    pub arm_ms: u32,
}

impl ConfirmConfig {
    /// Cancel after 10 s; ignore a confirm in the first 1 s.
    pub const DEFAULT: ConfirmConfig = ConfirmConfig {
        timeout_ms: 10_000,
        arm_ms: 1_000,
    };
}

impl Default for ConfirmConfig {
    fn default() -> Self {
        Self::DEFAULT
    }
}

impl ConfirmConfig {
    pub fn validate(&self) -> Result<(), ConfigError> {
        if self.arm_ms < self.timeout_ms && self.timeout_ms <= 60_000 && self.timeout_ms >= 2_000 {
            Ok(())
        } else {
            Err(ConfigError::Times)
        }
    }
}

/// Where emergency mode stands.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum State {
    /// Not in emergency mode.
    Normal,
    /// The confirm screen is up.
    Asking,
    /// In emergency mode.
    Active,
}

/// What changed, for the screen.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Change {
    /// Show the "Emergency mode?" screen with Confirm and Cancel.
    ShowConfirm,
    /// Nobody answered: back to normal, close the screen.
    TimedOut,
}

/// Why a confirm was not taken.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ConfirmError {
    /// No confirm screen is up.
    NotAsking,
    /// Too soon after the screen appeared; still asking.
    TooSoon,
    /// Too late: the screen timed out and mode is back to normal.
    TimedOut,
}

/// What the caller does on entering emergency mode (and undoes on
/// leaving, from the operator's own settings it saved). Deliberately has
/// no transmit item: see the module notes.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Effects {
    /// Dim the screen to the power-saving level.
    pub dim_screen: bool,
    /// Turn off what is not needed (the caller's power-saving profile).
    pub power_save: bool,
    /// Load the operator's net list from the card.
    pub load_net_list: bool,
    /// Open the check-in log page.
    pub open_log: bool,
    /// Show the battery estimate.
    pub show_battery: bool,
}

impl Effects {
    pub const ENTER: Effects = Effects {
        dim_screen: true,
        power_save: true,
        load_net_list: true,
        open_log: true,
        show_battery: true,
    };
}

/// The press detector plus the confirm screen.
#[derive(Clone, Debug)]
pub struct Emergency {
    det: PressDetector,
    ccfg: ConfirmConfig,
    state: State,
    asked_at: u32,
}

impl Emergency {
    /// With [`PressConfig::DEFAULT`] and [`ConfirmConfig::DEFAULT`] (both
    /// pass their checks: see the tests). Usable in a `static`.
    pub const DEFAULT: Emergency = Emergency {
        det: PressDetector {
            cfg: PressConfig::DEFAULT,
            down: false,
            down_at: 0,
            last_edge: None,
            last_up: 0,
            starts: [0; MAX_PRESSES],
            count: 0,
        },
        ccfg: ConfirmConfig::DEFAULT,
        state: State::Normal,
        asked_at: 0,
    };

    pub fn new(press: PressConfig, confirm: ConfirmConfig) -> Result<Self, ConfigError> {
        confirm.validate()?;
        Ok(Emergency {
            det: PressDetector::new(press)?,
            ccfg: confirm,
            state: State::Normal,
            asked_at: 0,
        })
    }

    pub fn state(&self) -> State {
        self.state
    }

    /// A key edge of the activation key. Only in `Normal` can a run open
    /// the confirm screen.
    pub fn key(&mut self, t_ms: u32, down: bool) -> Option<Change> {
        let fired = self.det.key(t_ms, down);
        if fired && self.state == State::Normal {
            self.state = State::Asking;
            self.asked_at = t_ms;
            return Some(Change::ShowConfirm);
        }
        None
    }

    /// Call often (every 100 ms or so): closes an unanswered screen.
    pub fn tick(&mut self, t_ms: u32) -> Option<Change> {
        if self.state == State::Asking && t_ms.wrapping_sub(self.asked_at) >= self.ccfg.timeout_ms {
            self.state = State::Normal;
            self.det.reset();
            return Some(Change::TimedOut);
        }
        None
    }

    /// The operator pressed Confirm on the screen.
    pub fn confirm(&mut self, t_ms: u32) -> Result<Effects, ConfirmError> {
        if self.state != State::Asking {
            return Err(ConfirmError::NotAsking);
        }
        let waited = t_ms.wrapping_sub(self.asked_at);
        if waited >= self.ccfg.timeout_ms {
            self.state = State::Normal;
            self.det.reset();
            return Err(ConfirmError::TimedOut);
        }
        if waited < self.ccfg.arm_ms {
            return Err(ConfirmError::TooSoon);
        }
        self.state = State::Active;
        Ok(Effects::ENTER)
    }

    /// The operator pressed Cancel (or anything but Confirm). True if a
    /// screen was closed.
    pub fn cancel(&mut self) -> bool {
        let was = self.state == State::Asking;
        if was {
            self.state = State::Normal;
            self.det.reset();
        }
        was
    }

    /// Leave emergency mode (from its own menu). True if it was active.
    pub fn leave(&mut self) -> bool {
        let was = self.state == State::Active;
        if was {
            self.state = State::Normal;
            self.det.reset();
        }
        was
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Press at `t` for `len` ms; returns whether it completed a run.
    fn press(d: &mut PressDetector, t: u32, len: u32) -> bool {
        let a = d.key(t, true);
        let b = d.key(t + len, false);
        assert!(!a, "a key-down never completes a run");
        b
    }

    fn det(presses: u8) -> PressDetector {
        let cfg = PressConfig {
            presses,
            ..PressConfig::default()
        };
        match PressDetector::new(cfg) {
            Ok(d) => d,
            Err(e) => panic!("{e:?}"),
        }
    }

    #[test]
    fn right_count_in_window_fires_once_on_the_last_release() {
        for n in [4u8, 5] {
            let mut d = det(n);
            let mut fired = 0;
            for i in 0..n as u32 {
                let f = press(&mut d, 1000 + i * 300, 100);
                if f {
                    fired += 1;
                    assert_eq!(i, n as u32 - 1, "fires on the Nth press only");
                }
            }
            assert_eq!(fired, 1);
            assert_eq!(d.count(), 0, "run cleared after firing");
        }
    }

    #[test]
    fn one_too_few_does_nothing() {
        let mut d = det(5);
        for i in 0..4 {
            assert!(!press(&mut d, i * 300, 100));
        }
        assert_eq!(d.count(), 4);
    }

    #[test]
    fn too_slow_gap_restarts_the_run() {
        let mut d = det(5);
        for i in 0..3 {
            assert!(!press(&mut d, i * 300, 100));
        }
        // Gap from release (700) to next press longer than max_gap.
        let t = 700 + d.config().max_gap_ms + 1;
        assert!(!press(&mut d, t, 100));
        assert_eq!(d.count(), 1, "the slow press starts a new run");
        // Four more quick ones complete the new run.
        let mut fired = false;
        for i in 1..5 {
            fired = press(&mut d, t + i * 300, 100);
        }
        assert!(fired);
    }

    #[test]
    fn whole_run_longer_than_window_does_not_fire() {
        // Gaps just inside max_gap, but five presses take more than the
        // window: each start 700 ms apart = 2800 ms from first to fifth,
        // window set to 2500.
        let cfg = PressConfig {
            window_ms: 2500,
            ..PressConfig::default()
        };
        let mut d = match PressDetector::new(cfg) {
            Ok(d) => d,
            Err(e) => panic!("{e:?}"),
        };
        let mut any = false;
        for i in 0..5 {
            any |= press(&mut d, i * 700, 100);
        }
        assert!(!any);
        // The run slides: a sixth press makes presses 2..6 span 2800 too,
        // still no; but tighter presses after it do fire.
        let mut t = 5 * 700;
        let mut fired_at = None;
        for k in 0..6 {
            if press(&mut d, t, 100) {
                fired_at = Some(k);
                break;
            }
            t += 400;
        }
        assert!(fired_at.is_some(), "a sliding window recovers");
    }

    #[test]
    fn a_long_hold_never_counts_and_clears_the_run() {
        let mut d = det(5);
        for i in 0..4 {
            assert!(!press(&mut d, i * 300, 100));
        }
        // Fifth press is a hold (power-off): no trigger, run cleared.
        let hold = d.config().max_press_ms + 1;
        assert!(!press(&mut d, 1200, hold));
        assert_eq!(d.count(), 0);
        // Holds of any length, interleaved with taps, never trigger.
        let mut t = 10_000;
        for _ in 0..20 {
            for _ in 0..4 {
                assert!(!press(&mut d, t, 80));
                t += 250;
            }
            assert!(!press(&mut d, t, 3000));
            t += 3300;
        }
    }

    #[test]
    fn hold_for_stock_or_power_off_alone_does_nothing() {
        let mut d = det(4);
        for len in [401u32, 1000, 2000, 5000, 60_000] {
            assert!(!press(&mut d, 100_000 + len * 3, len));
            assert_eq!(d.count(), 0);
        }
    }

    #[test]
    fn bounce_makes_one_press_of_each_chattering_press() {
        let mut d = det(5);
        let mut fired = 0;
        for i in 0..5u32 {
            let t = 2000 + i * 300;
            // down, chatter, final up.
            assert!(!d.key(t, true));
            assert!(!d.key(t + 3, false));
            assert!(!d.key(t + 6, true));
            assert!(!d.key(t + 9, false));
            assert!(!d.key(t + 11, true));
            if d.key(t + 90, false) {
                fired += 1;
            }
            // Release bounce.
            assert!(!d.key(t + 93, true));
            assert!(!d.key(t + 96, false));
        }
        assert_eq!(fired, 1);
    }

    #[test]
    fn clock_wrap_is_handled() {
        let mut d = det(4);
        let start = u32::MAX - 500;
        let mut fired = false;
        for i in 0..4u32 {
            fired = press(&mut d, start.wrapping_add(i * 300), 100);
        }
        assert!(fired);
    }

    #[test]
    fn defaults_pass_their_checks() {
        assert_eq!(PressConfig::DEFAULT.validate(), Ok(()));
        assert_eq!(ConfirmConfig::DEFAULT.validate(), Ok(()));
        assert_eq!(Emergency::DEFAULT.state(), State::Normal);
    }

    #[test]
    fn bad_settings_are_refused() {
        for p in [0u8, 3, 6, 9] {
            let c = PressConfig {
                presses: p,
                ..PressConfig::default()
            };
            assert_eq!(c.validate(), Err(ConfigError::Presses));
        }
        let c = PressConfig {
            debounce_ms: 500,
            ..PressConfig::default()
        };
        assert_eq!(c.validate(), Err(ConfigError::Times));
        let c = ConfirmConfig {
            timeout_ms: 500,
            arm_ms: 1000,
        };
        assert_eq!(c.validate(), Err(ConfigError::Times));
    }

    fn emg() -> Emergency {
        match Emergency::new(PressConfig::default(), ConfirmConfig::default()) {
            Ok(e) => e,
            Err(e) => panic!("{e:?}"),
        }
    }

    fn open(e: &mut Emergency, t: u32) {
        let mut ch = None;
        for i in 0..5 {
            assert_eq!(ch, None);
            assert_eq!(e.key(t + i * 300, true), None);
            ch = e.key(t + i * 300 + 100, false);
        }
        assert_eq!(ch, Some(Change::ShowConfirm));
        assert_eq!(e.state(), State::Asking);
    }

    #[test]
    fn unanswered_confirm_times_out_to_normal() {
        let mut e = emg();
        open(&mut e, 0);
        let asked = 1300;
        assert_eq!(e.tick(asked + 9_999), None);
        assert_eq!(e.state(), State::Asking);
        assert_eq!(e.tick(asked + 10_000), Some(Change::TimedOut));
        assert_eq!(e.state(), State::Normal);
        // A late confirm does nothing.
        assert_eq!(e.confirm(asked + 10_500), Err(ConfirmError::NotAsking));
        assert_eq!(e.state(), State::Normal);
    }

    #[test]
    fn late_confirm_without_tick_is_also_cancel() {
        let mut e = emg();
        open(&mut e, 0);
        assert_eq!(e.confirm(1300 + 10_000), Err(ConfirmError::TimedOut));
        assert_eq!(e.state(), State::Normal);
    }

    #[test]
    fn confirm_too_soon_is_ignored_then_works() {
        let mut e = emg();
        open(&mut e, 0);
        assert_eq!(e.confirm(1300 + 10), Err(ConfirmError::TooSoon));
        assert_eq!(e.state(), State::Asking);
        assert_eq!(e.confirm(1300 + 1500), Ok(Effects::ENTER));
        assert_eq!(e.state(), State::Active);
        assert!(e.leave());
        assert_eq!(e.state(), State::Normal);
    }

    #[test]
    fn cancel_and_more_presses_while_asking() {
        let mut e = emg();
        open(&mut e, 0);
        // A second burst while asking does not stack or confirm.
        for i in 0..5 {
            e.key(2000 + i * 300, true);
            assert_eq!(e.key(2000 + i * 300 + 100, false), None);
        }
        assert_eq!(e.state(), State::Asking);
        assert!(e.cancel());
        assert_eq!(e.state(), State::Normal);
        assert!(!e.cancel());
        // In Active, a burst does not reopen anything.
        open(&mut e, 10_000);
        assert!(e.confirm(11_300 + 2000).is_ok());
        for i in 0..5 {
            e.key(20_000 + i * 300, true);
            assert_eq!(e.key(20_000 + i * 300 + 100, false), None);
        }
        assert_eq!(e.state(), State::Active);
    }

    /// Emergency mode has no way to change transmit settings: the effects
    /// it hands out name no transmit item, and this module's public calls
    /// name none either.
    #[test]
    fn no_transmit_control_anywhere() {
        let bad = [
            "tx",
            "transmit",
            "ptt",
            "key_up",
            "keyup",
            "power_limit",
            "rf_power",
        ];
        let shown = format!("{:?}", Effects::ENTER).to_ascii_lowercase();
        for b in bad {
            assert!(!shown.contains(b), "Effects mentions {b}: {shown}");
        }
        let src = include_str!("activate.rs");
        let code = src.split("#[cfg(test)]").next().unwrap_or("");
        for line in code.lines() {
            let l = line.trim_start();
            if l.starts_with("//") {
                continue;
            }
            if let Some(mut rest) = l.strip_prefix("pub ") {
                for kw in ["fn ", "struct ", "enum ", "const ", "mod "] {
                    rest = rest.strip_prefix(kw).unwrap_or(rest);
                }
                let name: String = rest
                    .chars()
                    .take_while(|c| c.is_alphanumeric() || *c == '_')
                    .collect::<String>()
                    .to_ascii_lowercase();
                for b in bad {
                    assert!(!name.contains(b), "public item {name} mentions {b}");
                }
            }
        }
    }
}
