//! Grayline: the world with day, night and the band between them, where a
//! path at both ends in twilight often opens on the low bands.
//!
//! The only time this radio knows is its own clock's, so the operator says
//! how far that is ahead of UTC (UTC- and UTC+), and where home is (W, E,
//! S, N). The sun's place is from the usual short series (as in NOAA's
//! solar calculator), good to a minute or so of sunrise. Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use hamclock::time::days;
use kit::gfx::{Rect, AMBER, W, WHITE};
use kit::{world, App, Clock, Ctl, Gfx, Text};

const DEG: f32 = core::f32::consts::PI / 180.0;
/// Twilight: the sun within 6 degrees below the horizon or 6 above.
const TWILIGHT: f32 = 0.104_5;
/// Sunrise and sunset: the top of the sun on the horizon.
const HORIZON: f32 = -0.014_54;
const MAP: Rect = Rect::new(0, 38, W, 160);
const ZONE_STEP: i32 = 30;
const PLACE_STEP: i32 = 2;

/// Where the sun is overhead, and what sunrise needs of it.
#[derive(Clone, Copy, Default)]
pub struct Sun {
    /// Declination, radians.
    pub dec: f32,
    /// Longitude under the sun, radians east.
    pub lon: f32,
}

impl Sun {
    /// At `minute` of the UTC day `doy` (1 = January 1st). The minute may be
    /// outside the day.
    pub fn at(doy: i32, minute: i32) -> Sun {
        let g = 2.0 * core::f32::consts::PI / 365.0
            * ((doy - 1) as f32 + (minute - 720) as f32 / 1440.0);
        let (s1, c1) = (libm::sinf(g), libm::cosf(g));
        let (s2, c2) = (libm::sinf(2.0 * g), libm::cosf(2.0 * g));
        let (s3, c3) = (libm::sinf(3.0 * g), libm::cosf(3.0 * g));
        let eqtime =
            229.18 * (0.000075 + 0.001868 * c1 - 0.032077 * s1 - 0.014615 * c2 - 0.040849 * s2);
        let dec = 0.006918 - 0.399912 * c1 + 0.070257 * s1 - 0.006758 * c2 + 0.000907 * s2
            - 0.002697 * c3
            + 0.00148 * s3;
        let lon = -(minute as f32 + eqtime - 720.0) / 4.0;
        Sun {
            dec,
            lon: lon * DEG,
        }
    }

    /// The sine of the sun's height at a place (radians).
    pub fn height(&self, lat: f32, lon: f32) -> f32 {
        libm::sinf(lat) * libm::sinf(self.dec)
            + libm::cosf(lat) * libm::cosf(self.dec) * libm::cosf(lon - self.lon)
    }
}

/// The next sunrise and sunset after `minute`, as minutes of the UTC day;
/// `None` if there is none within a day.
pub fn rise_set(doy: i32, minute: i32, lat: i32, lon: i32) -> (Option<u32>, Option<u32>) {
    let (lat, lon) = (lat as f32 * DEG, lon as f32 * DEG);
    let up = |m: i32| Sun::at(doy, m).height(lat, lon) > HORIZON;
    let (mut rise, mut set) = (None, None);
    let mut was = up(minute);
    for m in minute + 1..=minute + 1440 {
        let now = up(m);
        if now != was {
            let at = m.rem_euclid(1440) as u32;
            if now {
                rise = rise.or(Some(at));
            } else {
                set = set.or(Some(at));
            }
            was = now;
        }
    }
    (rise, set)
}

pub struct Grayline {
    /// The UTC day of the year and minute, once the clock was read.
    now: Option<(i32, i32)>,
    zone: i32,
    lat: i32,
    lon: i32,
    rise: Option<u32>,
    set: Option<u32>,
    /// The picture is out of date.
    stale: bool,
}

/// The UTC day of the year and minute of the radio's clock, `zone` minutes
/// ahead of UTC.
fn utc(t: &Clock, zone: i32) -> Option<(i32, i32)> {
    let day = days(t.year as i32, t.month as u32, t.day as u32)?;
    let all = day * 1440 + (t.hour as i64 * 60 + t.min as i64) - zone as i64;
    let (day, minute) = (all.div_euclid(1440), all.rem_euclid(1440));
    // Years are 365 or 366 days: the one whose January 1st is not after.
    let mut year = t.year as i32 + 1;
    let mut first = days(year, 1, 1)?;
    while first > day {
        year -= 1;
        first = days(year, 1, 1)?;
    }
    Some(((day - first + 1) as i32, minute as i32))
}

fn hhmm(t: &mut Text<41>, m: Option<u32>) {
    match m {
        Some(m) => {
            t.two(m / 60).two(m % 60);
        }
        None => {
            t.put("NONE");
        }
    }
}

impl Grayline {
    /// The clock or home changed.
    fn work_out(&mut self) {
        if let Some((doy, minute)) = self.now {
            (self.rise, self.set) = rise_set(doy, minute, self.lat, self.lon);
        }
        self.stale = true;
    }
}

impl App for Grayline {
    const NAME: &'static str = "GRAYLINE";
    const HELP: &'static [&'static str] = &[
        "DAY, NIGHT AND THE GRAYLINE (BROWN).",
        "LOW BANDS OFTEN OPEN BETWEEN PLACES",
        "THAT ARE BOTH ON THE GRAYLINE.",
        "1 TOUCH UTC- OR UTC+ UNTIL THE TIME",
        "BELOW IS UTC.",
        "2 TOUCH W E S N TO PUT THE WHITE DOT",
        "ON YOUR HOME.",
        "THE YELLOW DOT IS UNDER THE SUN.",
        "RISE AND SET: THE NEXT ONES AT HOME,",
        "IN UTC.",
    ];
    const BUTTONS: usize = 6;
    const STACK: u32 = 8192;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Grayline {
            now: None,
            zone: 0,
            lat: 0,
            lon: 0,
            rise: None,
            set: None,
            stale: false,
        })
    }

    fn start(&mut self, c: &mut Ctl) {
        self.now = None;
        self.rise = None;
        self.set = None;
        self.zone = c.setting(c"zone").clamp(-720, 840);
        self.lat = c.setting(c"lat").clamp(-89, 89);
        self.lon = c.setting(c"lon").clamp(-180, 180);
        self.stale = true;
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, _: &mut Ctl, _: u32, _: &[i16]) {}

    fn second(&mut self, _: &mut Ctl, _: u32, t: &Clock) {
        let now = utc(t, self.zone);
        if now != self.now {
            self.now = now;
            self.work_out();
        }
    }

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 | 1 => {
                let by = if b == 0 { -ZONE_STEP } else { ZONE_STEP };
                self.zone = (self.zone + by).clamp(-720, 840);
                c.set(c"zone", self.zone);
                let t = c.clock;
                self.now = utc(&t, self.zone);
            }
            2 | 3 => {
                let by = if b == 2 { -PLACE_STEP } else { PLACE_STEP };
                self.lon = (self.lon + by + 540).rem_euclid(360) - 180;
                c.set(c"lon", self.lon);
            }
            _ => {
                let by = if b == 4 { -PLACE_STEP } else { PLACE_STEP };
                self.lat = (self.lat + by).clamp(-89, 89);
                c.set(c"lat", self.lat);
            }
        }
        self.work_out();
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        w.put(match i {
            0 => "UTC-",
            1 => "UTC+",
            2 => "W",
            3 => "E",
            4 => "S",
            _ => "N",
        });
        false
    }

    fn status(&self, c: &Ctl, line: &mut Text<41>) {
        match self.now {
            Some((_, m)) => {
                line.put("UTC ");
                hhmm(line, Some(m as u32));
                line.put("  RISE ");
                hhmm(line, self.rise);
                line.put("  SET ");
                hhmm(line, self.set);
            }
            None => {
                // A date that can not be is a clock never set.
                line.put(if c.clock == Clock::default() {
                    "READING THE CLOCK"
                } else {
                    "SET THE RADIO'S CLOCK"
                });
            }
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        if !all && !self.stale {
            return;
        }
        self.stale = false;
        let sun = self.now.map(|(d, m)| Sun::at(d, m));
        // The height's sine for each cell is `a[row] + b[row] * c[col]`.
        let mut a = [0f32; world::ROWS as usize];
        let mut b = [0f32; world::ROWS as usize];
        let mut cols = [0f32; world::COLS as usize];
        if let Some(s) = sun {
            for (row, (a, b)) in a.iter_mut().zip(b.iter_mut()).enumerate() {
                let lat = world::lat_of(row as u32) as f32 / 100.0 * DEG;
                *a = libm::sinf(lat) * libm::sinf(s.dec);
                *b = libm::cosf(lat) * libm::cosf(s.dec);
            }
            for (col, c) in cols.iter_mut().enumerate() {
                let lon = world::lon_of(col as u32) as f32 / 100.0 * DEG;
                *c = libm::cosf(lon - s.lon);
            }
        }
        world::draw(g, MAP, |col, row, land| {
            let at = |x: &[f32], i: u32| x.get(i as usize).copied().unwrap_or(0.0);
            let h = match sun {
                Some(_) => at(&a, row) + at(&b, row) * at(&cols, col),
                None => 1.0,
            };
            let (l, s) = if h > TWILIGHT {
                (0xFF3C_8C50, 0xFF1E_5AA0)
            } else if h > -TWILIGHT {
                (0xFFA8_7830, 0xFF70_5038)
            } else {
                (0xFF20_4030, 0xFF0A_1430)
            };
            if land {
                l
            } else {
                s
            }
        });
        if let Some(s) = sun {
            let lat = (s.dec / DEG * 100.0) as i32;
            let lon = ((s.lon / DEG * 100.0) as i32 + 54_000).rem_euclid(36_000) - 18_000;
            world::dot(g, MAP, lat, lon, 8, AMBER);
        }
        world::dot(g, MAP, self.lat * 100, self.lon * 100, 6, WHITE);
    }
}

kit::app!(Grayline, 4096);
