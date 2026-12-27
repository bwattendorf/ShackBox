//! The fetch planner: what to ask for next, and when.
//!
//! Rules:
//! - Nothing is fetched unless the page is open, or the background
//!   setting is ON (it is OFF by default).
//! - With the page open each resource is refreshed after its interval
//!   ([`Res::interval`]); in the background at most once an hour each.
//! - Never sooner than the answer's `Cache-Control: max-age` said (capped
//!   at a day), never sooner than [`MIN_INTERVAL`] after the last try of
//!   the same resource, and never two requests within [`MIN_GAP`].
//! - A rate-limit answer holds every request to that service until its
//!   `Retry-After` (or a back-off if none, at least 5 s, as the NWS
//!   suggests); other failures back off 1, 2, 4 ... 60 minutes.
//! - With the page open, moving more than [`Planner::move_m`] from where
//!   the forecast grid was looked up (an RV on the road) looks it up
//!   again at once, and the forecast and current conditions follow;
//!   alerts are asked for the new position too. Sitting still asks for
//!   nothing new until the intervals run out. The NWS asks that
//!   `/points` be looked up again now and then (grids change), so it is
//!   also refreshed daily.
//! - One request at a time: the next waits for the last one's outcome
//!   (or [`IN_FLIGHT_TIMEOUT`]).

use crate::store::{Pos, Weather};
use crate::why::LastErr;

/// The things fetched, in the order they are asked for when several are
/// due. Codes are the C interface's `SBX_WX_RES_*`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Res {
    Points = 1,
    Alerts = 2,
    Forecast = 3,
    Stations = 4,
    Obs = 5,
    Scales = 6,
    Kp = 7,
    F107 = 8,
    Geomag = 9,
    /// Open-Meteo: current conditions, the daily forecast and the
    /// hour-by-hour forecast in one answer, used outside NWS coverage
    /// (see [`Planner::world`]).
    World = 10,
}

pub const ALL: [Res; 10] = [
    Res::Points,
    Res::Alerts,
    Res::Forecast,
    Res::Stations,
    Res::Obs,
    Res::World,
    Res::Scales,
    Res::Kp,
    Res::F107,
    Res::Geomag,
];

impl Res {
    pub fn from_code(c: i32) -> Option<Res> {
        ALL.iter().copied().find(|r| *r as i32 == c)
    }

    pub fn is_nws(self) -> bool {
        matches!(
            self,
            Res::Points | Res::Alerts | Res::Forecast | Res::Stations | Res::Obs
        )
    }

    /// How long an answer is used before asking again, with the page open.
    pub fn interval(self) -> u32 {
        match self {
            Res::Points | Res::Stations => 24 * 3600,
            Res::Alerts => 5 * 60,
            Res::Forecast => 3600,
            Res::Obs => 20 * 60,
            // SWPC: Kp changes every 3 hours, the flux once a day, the
            // daily file is read for the A index (twice a day is plenty).
            Res::Scales => 3600,
            Res::Kp | Res::F107 => 3 * 3600,
            Res::Geomag => 12 * 3600,
            // Open-Meteo updates about hourly.
            Res::World => 3600,
        }
    }

    fn idx(self) -> usize {
        (self as usize).saturating_sub(1)
    }
}

/// How a request went, as the firmware saw it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Outcome {
    /// Answered and read. `max_age` from `Cache-Control`, if any.
    Ok { max_age: Option<u32> },
    /// 429 (or 503 with Retry-After).
    RateLimited { retry_after: Option<u32> },
    /// Another error status.
    Refused,
    /// `/points` said 404: not an NWS place.
    Outside,
    /// Answered, but could not be read.
    Parse,
    /// No answer (no route, DNS, TLS or a time-out).
    NoAnswer,
}

/// Never ask for the same resource again within this many seconds.
pub const MIN_INTERVAL: u32 = 60;
/// Never two requests within this many seconds.
pub const MIN_GAP: u32 = 2;
/// A request with no outcome after this long is taken as lost.
pub const IN_FLIGHT_TIMEOUT: u32 = 90;
/// In the background, each resource at most this often.
pub const BACKGROUND_INTERVAL: u32 = 3600;
/// A `max-age` longer than this is cut to it.
pub const MAX_FRESH: u32 = 24 * 3600;
/// Back-off after failures: 1, 2, 4 ... minutes, up to this.
pub const MAX_BACKOFF: u32 = 3600;
/// Moving farther than this (metres) looks the place up again.
pub const MOVE_M: u32 = 5_000;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
struct Slot {
    /// Last good answer (0 never).
    last_ok: u32,
    /// Not before this (floor and back-off).
    not_before: u32,
    /// The answer said it is good until this.
    fresh_until: u32,
    fails: u8,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Planner {
    slots: [Slot; 10],
    in_flight: Option<(Res, u32, Option<Pos>)>,
    last_request: Option<u32>,
    nws_hold: u32,
    swpc_hold: u32,
    world_hold: u32,
    /// This place is served by the world source (Open-Meteo), not the NWS:
    /// set when `/points` says the place is outside NWS coverage, cleared
    /// when `/points` later answers (an RV driven back into the US). While
    /// it is set the NWS resources are not asked for (only `/points` on a
    /// far move, to re-check coverage) and [`Res::World`] is fetched.
    world: bool,
    /// Fetch once an hour with the page closed (the SET switch; OFF by
    /// default).
    pub background: bool,
    /// Moving farther than this (metres) looks the place up again.
    pub move_m: u32,
    point_pos: Option<Pos>,
    alerts_pos: Option<Pos>,
    have_point: bool,
    have_station: bool,
    /// How the last NWS request went (for the "why no data" line).
    pub last_err: LastErr,
    /// Wi-Fi on and joined to a network ([`Planner::set_net`]); down
    /// until told otherwise.
    net_up: bool,
}

impl Default for Planner {
    fn default() -> Self {
        Self::new()
    }
}

/// Distance in metres between two positions (equirectangular: plenty for
/// "has it moved a few km").
pub fn distance_m(a: &Pos, b: &Pos) -> u32 {
    let to_rad = |e6: i32| f64::from(e6) * 1e-6 * core::f64::consts::PI / 180.0;
    let (la1, la2) = (to_rad(a.lat_e6), to_rad(b.lat_e6));
    let mut dlon = to_rad(b.lon_e6) - to_rad(a.lon_e6);
    if dlon > core::f64::consts::PI {
        dlon -= 2.0 * core::f64::consts::PI;
    } else if dlon < -core::f64::consts::PI {
        dlon += 2.0 * core::f64::consts::PI;
    }
    let x = dlon * libm::cos((la1 + la2) / 2.0);
    let y = la2 - la1;
    let d = libm::sqrt(x * x + y * y) * 6_371_000.0;
    if d.is_finite() && d < f64::from(u32::MAX) {
        d as u32
    } else {
        u32::MAX
    }
}

fn backoff(fails: u8) -> u32 {
    let shift = u32::from(fails.saturating_sub(1)).min(6);
    (60u32 << shift).min(MAX_BACKOFF)
}

impl Planner {
    pub const fn new() -> Self {
        Planner {
            slots: [Slot {
                last_ok: 0,
                not_before: 0,
                fresh_until: 0,
                fails: 0,
            }; 10],
            in_flight: None,
            last_request: None,
            nws_hold: 0,
            swpc_hold: 0,
            world_hold: 0,
            world: false,
            background: false,
            move_m: MOVE_M,
            point_pos: None,
            alerts_pos: None,
            have_point: false,
            have_station: false,
            last_err: LastErr::None,
            net_up: false,
        }
    }

    /// The Wi-Fi state: nothing is asked for unless Wi-Fi is on and
    /// joined to a network.
    pub fn set_net(&mut self, wifi_on: bool, joined: bool) {
        self.net_up = wifi_on && joined;
    }

    /// A planner that knows what a cache record (or the data in memory)
    /// already holds, so a restart does not fetch everything again.
    pub fn from_weather(w: &Weather) -> Self {
        let mut p = Planner::new();
        let mut seed = |r: Res, t: u32| {
            if let Some(s) = p.slots.get_mut(r.idx()) {
                s.last_ok = t;
            }
        };
        seed(Res::Points, if w.point.is_some() { w.point_at } else { 0 });
        seed(Res::Forecast, w.forecast_at);
        seed(
            Res::Stations,
            if w.station.is_empty() { 0 } else { w.point_at },
        );
        seed(Res::Obs, w.obs_at);
        seed(Res::Alerts, w.alerts_at);
        for r in [Res::Scales, Res::Kp, Res::F107, Res::Geomag] {
            seed(r, w.space_at);
        }
        p.point_pos = w.pos;
        p.alerts_pos = if w.alerts_at != 0 { w.pos } else { None };
        p.have_point = w.point.is_some();
        p.have_station = !w.station.is_empty();
        p
    }

    fn slot(&self, r: Res) -> Slot {
        self.slots.get(r.idx()).copied().unwrap_or_default()
    }

    fn slot_mut(&mut self, r: Res) -> Option<&mut Slot> {
        self.slots.get_mut(r.idx())
    }

    fn moved(&self, from: Option<Pos>, pos: Option<&Pos>) -> bool {
        match (from, pos) {
            (Some(f), Some(p)) => distance_m(&f, p) > self.move_m,
            _ => false,
        }
    }

    fn due(&self, r: Res, now: u32, page_open: bool, pos: Option<&Pos>) -> bool {
        // The source in use gates which resources are asked for. On the
        // world source the NWS is not asked for, except `/points` on a far
        // move (to re-check whether the new place is in NWS coverage);
        // off it, the world source is not asked for. SWPC (space weather)
        // is global and is asked for either way.
        let moved_point = self.moved(self.point_pos, pos);
        if r == Res::World && !self.world {
            return false;
        }
        if r.is_nws() && self.world && !(r == Res::Points && moved_point) {
            return false;
        }
        let s = self.slot(r);
        if now < s.not_before {
            return false;
        }
        let hold = if r.is_nws() {
            self.nws_hold
        } else if r == Res::World {
            self.world_hold
        } else {
            self.swpc_hold
        };
        if now < hold {
            return false;
        }
        let ready = match r {
            Res::Points | Res::Alerts | Res::World => pos.is_some(),
            Res::Forecast | Res::Stations => self.have_point,
            Res::Obs => self.have_station,
            _ => true,
        };
        if !ready {
            return false;
        }
        if s.last_ok == 0 {
            return true;
        }
        let age = now.saturating_sub(s.last_ok);
        if !page_open {
            // Background: once an hour each, moving or not.
            return age >= r.interval().max(BACKGROUND_INTERVAL) && now >= s.fresh_until;
        }
        let moved = match r {
            Res::Points | Res::World => moved_point,
            Res::Alerts => self.moved(self.alerts_pos, pos),
            _ => false,
        };
        moved || (age >= r.interval() && now >= s.fresh_until)
    }

    /// Whether the current place is served by the world source (Open-Meteo)
    /// rather than the NWS.
    pub fn is_world(&self) -> bool {
        self.world
    }

    /// What to fetch now, if anything. `pos` is where the radio is (from
    /// [`crate::why::position`]).
    pub fn next(&mut self, now: u32, page_open: bool, pos: Option<&Pos>) -> Option<Res> {
        if !self.net_up || (!page_open && !self.background) {
            return None;
        }
        if let Some((_, started, _)) = self.in_flight {
            if now.saturating_sub(started) < IN_FLIGHT_TIMEOUT {
                return None;
            }
            self.in_flight = None;
        }
        if self
            .last_request
            .is_some_and(|t| now.saturating_sub(t) < MIN_GAP)
        {
            return None;
        }
        ALL.iter()
            .copied()
            .find(|r| self.due(*r, now, page_open, pos))
    }

    /// The firmware has sent the request for `r` (asked for `pos`).
    pub fn started(&mut self, r: Res, now: u32, pos: Option<&Pos>) {
        self.in_flight = Some((r, now, pos.copied()));
        self.last_request = Some(now);
        if let Some(s) = self.slot_mut(r) {
            s.not_before = s.not_before.max(now.saturating_add(MIN_INTERVAL));
        }
    }

    /// The request for `r` ended so. Returns true when the place changed
    /// (the caller should forget the old place's data).
    pub fn done(&mut self, r: Res, now: u32, outcome: Outcome) -> bool {
        let asked_pos = match self.in_flight {
            Some((f, _, p)) if f == r => p,
            _ => None,
        };
        self.in_flight = None;
        let nws = r.is_nws();
        let mut place_changed = false;
        let err = match outcome {
            Outcome::Ok { max_age } => {
                if let Some(s) = self.slot_mut(r) {
                    s.last_ok = now;
                    s.fails = 0;
                    s.fresh_until = now.saturating_add(max_age.unwrap_or(0).min(MAX_FRESH));
                }
                match r {
                    Res::Points => {
                        // `/points` answered: this place is in NWS
                        // coverage, so leave the world source.
                        self.world = false;
                        place_changed = self.point_pos.is_none()
                            || self.moved(self.point_pos, asked_pos.as_ref())
                            || !self.have_point;
                        if asked_pos.is_some() {
                            self.point_pos = asked_pos;
                        }
                        self.have_point = true;
                        if place_changed {
                            self.have_station = false;
                            for d in [Res::Forecast, Res::Stations, Res::Obs] {
                                if let Some(s) = self.slot_mut(d) {
                                    s.last_ok = 0;
                                    s.fresh_until = 0;
                                    s.not_before = s.not_before.min(now);
                                }
                            }
                        }
                    }
                    Res::Alerts => self.alerts_pos = asked_pos.or(self.alerts_pos),
                    Res::Stations => self.have_station = true,
                    // The world source's place, for move detection.
                    Res::World => self.point_pos = asked_pos.or(self.point_pos),
                    _ => {}
                }
                LastErr::None
            }
            Outcome::Outside => {
                // `/points` 404: the place is outside NWS coverage. Switch
                // to the world source (Open-Meteo) rather than give up.
                // Treated as an answer for the place: ask `/points` again
                // only on a far move (to re-check coverage).
                if let Some(s) = self.slot_mut(r) {
                    s.last_ok = now;
                    s.fails = 0;
                }
                if r == Res::Points {
                    self.world = true;
                    if asked_pos.is_some() {
                        self.point_pos = asked_pos;
                    }
                    self.have_point = false;
                    self.have_station = false;
                    // The world forecast is due now.
                    if let Some(s) = self.slot_mut(Res::World) {
                        s.last_ok = 0;
                        s.fresh_until = 0;
                        s.not_before = s.not_before.min(now);
                    }
                }
                LastErr::None
            }
            Outcome::RateLimited { retry_after } => {
                let fails = self.slot(r).fails.saturating_add(1);
                let wait = retry_after.unwrap_or(backoff(fails)).clamp(5, MAX_BACKOFF);
                let until = now.saturating_add(wait);
                if let Some(s) = self.slot_mut(r) {
                    s.fails = fails;
                    s.not_before = s.not_before.max(until);
                }
                if nws {
                    self.nws_hold = until;
                } else if r == Res::World {
                    self.world_hold = until;
                } else {
                    self.swpc_hold = until;
                }
                LastErr::RateLimited
            }
            Outcome::Refused | Outcome::Parse | Outcome::NoAnswer => {
                let fails = self.slot(r).fails.saturating_add(1);
                if let Some(s) = self.slot_mut(r) {
                    s.fails = fails;
                    s.not_before = s.not_before.max(now.saturating_add(backoff(fails)));
                }
                match outcome {
                    Outcome::Refused => LastErr::Refused,
                    Outcome::Parse => LastErr::Parse,
                    _ => LastErr::NoInternet,
                }
            }
        };
        // The "why no data" line follows whichever source gives the page's
        // main forecast: the NWS, or the world source while it is in use.
        if nws || r == Res::World {
            self.last_err = err;
        }
        place_changed
    }

    /// The position the forecast grid was last looked up for.
    pub fn point_pos(&self) -> Option<Pos> {
        self.point_pos
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::store::PosSrc;

    const T0: u32 = 1_800_000_000;
    // Made-up positions (nobody's home): 40.5 N 75.5 W, and 1 km / 20 km
    // north of it.
    const A: Pos = Pos {
        lat_e6: 40_500_000,
        lon_e6: -75_500_000,
        src: PosSrc::Gps,
    };
    const NEAR: Pos = Pos {
        lat_e6: 40_509_000,
        lon_e6: -75_500_000,
        src: PosSrc::Gps,
    };
    const FAR: Pos = Pos {
        lat_e6: 40_680_000,
        lon_e6: -75_500_000,
        src: PosSrc::Gps,
    };

    /// Run the planner like the firmware would, every second from `from`
    /// for `secs`, answering every request with `outcome`; returns the
    /// requests made in order with their times.
    /// A planner with Wi-Fi on and joined.
    fn up() -> Planner {
        let mut p = Planner::new();
        p.set_net(true, true);
        p
    }

    fn run(
        p: &mut Planner,
        from: u32,
        secs: u32,
        open: bool,
        pos: Option<&Pos>,
        outcome: Outcome,
    ) -> Vec<(Res, u32)> {
        let mut out = vec![];
        for t in from..from + secs {
            if let Some(r) = p.next(t, open, pos) {
                p.started(r, t, pos);
                p.done(r, t, outcome);
                out.push((r, t));
            }
        }
        out
    }

    const OK: Outcome = Outcome::Ok { max_age: None };

    /// The resources asked for on the NWS path: everything but the world
    /// source, which is fetched only outside NWS coverage (its own tests).
    const NWS_PATH: [Res; 9] = [
        Res::Points,
        Res::Alerts,
        Res::Forecast,
        Res::Stations,
        Res::Obs,
        Res::Scales,
        Res::Kp,
        Res::F107,
        Res::Geomag,
    ];

    #[test]
    fn nothing_is_asked_for_while_wifi_is_down() {
        for (on, joined) in [(false, false), (false, true), (true, false)] {
            let mut p = Planner::new();
            p.background = true;
            p.set_net(on, joined);
            assert!(
                run(&mut p, T0, 2 * 3600, true, Some(&A), OK).is_empty(),
                "wifi {on} joined {joined}"
            );
            assert!(run(&mut p, T0 + 2 * 3600, 2 * 3600, false, Some(&A), OK).is_empty());
        }
        // Up: everything is asked for; down again: nothing more.
        let mut p = Planner::new();
        p.set_net(true, true);
        assert_eq!(
            run(&mut p, T0, 120, true, Some(&A), OK).len(),
            NWS_PATH.len()
        );
        p.set_net(true, false);
        assert!(run(&mut p, T0 + 3600, 4 * 3600, true, Some(&A), OK).is_empty());
    }

    #[test]
    fn distances() {
        assert!((990..=1010).contains(&distance_m(&A, &NEAR)));
        assert!((19_900..=20_100).contains(&distance_m(&A, &FAR)));
        let w = Pos {
            lat_e6: 0,
            lon_e6: 179_990_000,
            src: PosSrc::Gps,
        };
        let e = Pos {
            lat_e6: 0,
            lon_e6: -179_990_000,
            src: PosSrc::Gps,
        };
        assert!(distance_m(&w, &e) < 3_000, "across the date line");
    }

    #[test]
    fn page_closed_and_background_off_fetches_nothing() {
        let mut p = up();
        assert!(run(&mut p, T0, 4 * 3600, false, Some(&A), OK).is_empty());
    }

    #[test]
    fn page_open_fetches_everything_once_in_order_then_waits() {
        let mut p = up();
        let got = run(&mut p, T0, 120, true, Some(&A), OK);
        let order: Vec<_> = got.iter().map(|g| g.0).collect();
        assert_eq!(order, NWS_PATH);
        // Requests at least MIN_GAP apart.
        assert!(got.windows(2).all(|w| w[1].1 - w[0].1 >= MIN_GAP));
        // Sitting still: nothing new until the alerts' 5 minutes run out.
        assert!(run(&mut p, T0 + 120, 150, true, Some(&A), OK).is_empty());
    }

    #[test]
    fn no_position_fetches_only_space_weather() {
        let mut p = up();
        let got: Vec<_> = run(&mut p, T0, 120, true, None, OK)
            .iter()
            .map(|g| g.0)
            .collect();
        assert_eq!(got, [Res::Scales, Res::Kp, Res::F107, Res::Geomag]);
    }

    fn count(got: &[(Res, u32)], r: Res) -> usize {
        got.iter().filter(|g| g.0 == r).count()
    }

    #[test]
    fn each_resource_no_more_often_than_its_interval() {
        let mut p = up();
        let got = run(&mut p, T0, 6 * 3600, true, Some(&A), OK);
        for r in NWS_PATH {
            let n = count(&got, r);
            let most = 6 * 3600 / r.interval() + 1;
            assert!(n >= 1 && n as u32 <= most, "{r:?}: {n}");
            let times: Vec<_> = got.iter().filter(|g| g.0 == r).map(|g| g.1).collect();
            assert!(
                times.windows(2).all(|w| w[1] - w[0] >= r.interval()),
                "{r:?}"
            );
        }
        // Alerts more often than the forecast, the forecast more often
        // than the grid lookup.
        assert!(count(&got, Res::Alerts) > count(&got, Res::Forecast));
        assert!(count(&got, Res::Forecast) > count(&got, Res::Points));
    }

    #[test]
    fn background_is_once_an_hour_at_most() {
        let mut p = up();
        p.background = true;
        let got = run(&mut p, T0, 6 * 3600, false, Some(&A), OK);
        for r in NWS_PATH {
            let times: Vec<_> = got.iter().filter(|g| g.0 == r).map(|g| g.1).collect();
            assert!(!times.is_empty(), "{r:?}");
            assert!(
                times.windows(2).all(|w| w[1] - w[0] >= BACKGROUND_INTERVAL),
                "{r:?}"
            );
        }
        // The page open fetches more often than the background.
        let mut q = up();
        let open = run(&mut q, T0, 6 * 3600, true, Some(&A), OK);
        assert!(count(&open, Res::Alerts) > count(&got, Res::Alerts));
        // Moving in the background does not beat the hour.
        let mut b = up();
        b.background = true;
        run(&mut b, T0, 60, false, Some(&A), OK);
        assert!(run(&mut b, T0 + 60, 1800, false, Some(&FAR), OK).is_empty());
    }

    #[test]
    fn moving_far_triggers_a_new_lookup_sitting_still_does_not() {
        let mut p = up();
        run(&mut p, T0, 120, true, Some(&A), OK);
        // 1 km: nothing.
        assert!(run(&mut p, T0 + 120, 120, true, Some(&NEAR), OK).is_empty());
        // 20 km: the grid, alerts, then forecast, stations and current
        // conditions for the new place.
        let got: Vec<_> = run(&mut p, T0 + 240, 120, true, Some(&FAR), OK)
            .iter()
            .map(|g| g.0)
            .collect();
        assert_eq!(
            got,
            [
                Res::Points,
                Res::Alerts,
                Res::Forecast,
                Res::Stations,
                Res::Obs
            ]
        );
        // And settled there: nothing more for a few minutes.
        assert!(run(&mut p, T0 + 360, 150, true, Some(&FAR), OK).is_empty());
        // Farther moves trigger, nearer ones do not, whatever the move_m.
        let mut q = up();
        q.move_m = 25_000;
        run(&mut q, T0, 120, true, Some(&A), OK);
        assert!(run(&mut q, T0 + 120, 120, true, Some(&FAR), OK).is_empty());
    }

    #[test]
    fn max_age_is_honoured_and_capped() {
        let mut p = up();
        let long = Outcome::Ok {
            max_age: Some(3 * 3600),
        };
        run(&mut p, T0, 120, true, None, long);
        // The scales' interval is an hour, but the answer said 3 h.
        let got = run(&mut p, T0 + 120, 3 * 3600 - 200, true, None, long);
        assert_eq!(count(&got, Res::Scales), 0);
        let got = run(&mut p, T0 + 3 * 3600 - 80, 200, true, None, OK);
        assert_eq!(count(&got, Res::Scales), 1);
        // A silly max-age is cut to a day.
        let mut q = up();
        run(
            &mut q,
            T0,
            120,
            true,
            None,
            Outcome::Ok {
                max_age: Some(u32::MAX),
            },
        );
        assert!(run(&mut q, T0 + MAX_FRESH - 200, 120, true, None, OK).is_empty());
        let got = run(&mut q, T0 + MAX_FRESH, 120, true, None, OK);
        assert_eq!(count(&got, Res::Scales), 1);
    }

    #[test]
    fn rate_limit_holds_the_whole_service() {
        let mut p = up();
        assert_eq!(p.next(T0, true, Some(&A)), Some(Res::Points));
        p.started(Res::Points, T0, Some(&A));
        p.done(
            Res::Points,
            T0,
            Outcome::RateLimited {
                retry_after: Some(300),
            },
        );
        assert_eq!(p.last_err, LastErr::RateLimited);
        // Only SWPC until the hold ends.
        let got = run(&mut p, T0 + 1, 298, true, Some(&A), OK);
        assert!(got.iter().all(|g| !g.0.is_nws()), "{got:?}");
        let got = run(&mut p, T0 + 300, 60, true, Some(&A), OK);
        assert_eq!(got.first().map(|g| g.0), Some(Res::Points));
        assert_eq!(p.last_err, LastErr::None);
        // A zero Retry-After still waits 5 s.
        let mut q = up();
        q.next(T0, true, Some(&A));
        q.started(Res::Points, T0, Some(&A));
        q.done(
            Res::Points,
            T0,
            Outcome::RateLimited {
                retry_after: Some(0),
            },
        );
        assert_eq!(q.next(T0 + 4, true, Some(&A)).map(Res::is_nws), Some(false));
    }

    #[test]
    fn failures_back_off_and_grow() {
        let mut p = up();
        let got = run(&mut p, T0, 3 * 3600, true, None, Outcome::NoAnswer);
        let times: Vec<_> = got
            .iter()
            .filter(|g| g.0 == Res::Scales)
            .map(|g| g.1)
            .collect();
        let gaps: Vec<_> = times.windows(2).map(|w| w[1] - w[0]).collect();
        assert!(gaps.len() >= 4);
        assert!(gaps.windows(2).all(|w| w[1] >= w[0]), "{gaps:?}");
        assert!(gaps.iter().all(|g| *g <= MAX_BACKOFF + MIN_GAP * 9));
        assert_eq!(backoff(1), 60);
        assert_eq!(backoff(2), 120);
        assert_eq!(backoff(200), MAX_BACKOFF);
    }

    /// Run the planner answering `/points` with [`Outcome::Outside`] and
    /// everything else with `Ok`, so a place outside NWS coverage falls
    /// onto the world source.
    fn run_world(
        p: &mut Planner,
        from: u32,
        secs: u32,
        open: bool,
        pos: Option<&Pos>,
    ) -> Vec<(Res, u32)> {
        let mut out = vec![];
        for t in from..from + secs {
            if let Some(r) = p.next(t, open, pos) {
                p.started(r, t, pos);
                let outcome = if r == Res::Points {
                    Outcome::Outside
                } else {
                    OK
                };
                p.done(r, t, outcome);
                out.push((r, t));
            }
        }
        out
    }

    #[test]
    fn outside_the_us_falls_onto_the_world_source() {
        let mut p = up();
        // First `/points` says the place is outside NWS coverage.
        p.next(T0, true, Some(&A));
        p.started(Res::Points, T0, Some(&A));
        p.done(Res::Points, T0, Outcome::Outside);
        assert!(p.is_world());
        // Outside is no longer an error to show: the world source answers.
        assert_eq!(p.last_err, LastErr::None);
        // The world forecast is fetched; the NWS forecast/obs/alerts are
        // not asked for while on the world source.
        let got = run_world(&mut p, T0 + 1, 3600, true, Some(&A));
        assert!(count(&got, Res::World) >= 1);
        assert_eq!(count(&got, Res::Points), 0);
        assert_eq!(count(&got, Res::Forecast), 0);
        assert_eq!(count(&got, Res::Alerts), 0);
        // Space weather is still fetched (global).
        assert!(count(&got, Res::Scales) >= 1);
    }

    #[test]
    fn world_forecast_refreshes_hourly_and_on_a_far_move() {
        let mut p = up();
        p.next(T0, true, Some(&A));
        p.started(Res::Points, T0, Some(&A));
        p.done(Res::Points, T0, Outcome::Outside);
        // One world fetch, then nothing for an hour.
        let got = run_world(&mut p, T0 + 1, 3600, true, Some(&A));
        assert_eq!(count(&got, Res::World), 1);
        // After an hour, refreshed.
        let got = run_world(&mut p, T0 + 3700, 120, true, Some(&A));
        assert_eq!(count(&got, Res::World), 1);
        // A far move re-checks NWS coverage (/points) and refetches the
        // world forecast for the new place.
        let got = run_world(&mut p, T0 + 4000, 120, true, Some(&FAR));
        assert_eq!(count(&got, Res::Points), 1);
        assert!(count(&got, Res::World) >= 1);
        assert!(p.is_world());
    }

    #[test]
    fn driving_into_the_us_returns_to_the_nws() {
        let mut p = up();
        p.next(T0, true, Some(&A));
        p.started(Res::Points, T0, Some(&A));
        p.done(Res::Points, T0, Outcome::Outside);
        assert!(p.is_world());
        run_world(&mut p, T0 + 1, 100, true, Some(&A));
        // A far move: /points now answers (back in NWS coverage).
        let r = p.next(T0 + 200, true, Some(&FAR)).unwrap();
        assert_eq!(r, Res::Points);
        p.started(Res::Points, T0 + 200, Some(&FAR));
        p.done(Res::Points, T0 + 200, OK);
        assert!(!p.is_world());
        // Now the NWS forecast is fetched and the world source is not.
        let got = run(&mut p, T0 + 201, 300, true, Some(&FAR), OK);
        assert!(count(&got, Res::Forecast) >= 1);
        assert_eq!(count(&got, Res::World), 0);
    }

    #[test]
    fn a_failed_world_fetch_shows_a_reason() {
        let mut p = up();
        p.next(T0, true, Some(&A));
        p.started(Res::Points, T0, Some(&A));
        p.done(Res::Points, T0, Outcome::Outside);
        p.started(Res::World, T0 + 3, Some(&A));
        p.done(Res::World, T0 + 3, Outcome::NoAnswer);
        assert_eq!(p.last_err, LastErr::NoInternet);
        p.started(Res::World, T0 + 100, Some(&A));
        p.done(
            Res::World,
            T0 + 100,
            Outcome::RateLimited {
                retry_after: Some(30),
            },
        );
        assert_eq!(p.last_err, LastErr::RateLimited);
    }

    #[test]
    fn one_request_at_a_time() {
        let mut p = up();
        let r = p.next(T0, true, Some(&A)).unwrap();
        p.started(r, T0, Some(&A));
        for t in T0..T0 + IN_FLIGHT_TIMEOUT {
            assert_eq!(p.next(t, true, Some(&A)), None);
        }
        assert!(p.next(T0 + IN_FLIGHT_TIMEOUT, true, Some(&A)).is_some());
    }

    #[test]
    fn a_restored_planner_does_not_refetch_fresh_data() {
        let mut w = Weather::new();
        w.pos = Some(A);
        w.point = Some(crate::nws::Point::default());
        w.point_at = T0;
        w.station = crate::text::Text::from_plain(b"KXYZ");
        w.forecast_at = T0;
        w.obs_at = T0;
        w.alerts_at = T0;
        w.space_at = T0;
        let mut p = Planner::from_weather(&w);
        p.set_net(true, true);
        assert!(run(&mut p, T0 + 60, 200, true, Some(&A), OK).is_empty());
        let got = run(&mut p, T0 + 3600, 200, true, Some(&A), OK);
        assert_eq!(count(&got, Res::Forecast), 1);
        assert_eq!(count(&got, Res::Points), 0);
    }
}
