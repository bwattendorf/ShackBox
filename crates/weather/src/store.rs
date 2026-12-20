//! Everything the page shows, with when each part was fetched. This is
//! what the cache record holds ([`crate::cache`]).

use crate::alerts::Alerts;
use crate::nws::{Forecast, Obs, Point};
use crate::swpc::SpaceWx;
use crate::text::Text;

/// Forecast periods kept: 14 twelve-hour periods is the NWS's 7 days;
/// the page shows today and the next 3 days from them.
pub const FC_N: usize = 14;
/// Alerts kept (most important first).
pub const AL_N: usize = 8;

/// Where a position came from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PosSrc {
    /// The GPS.
    Gps = 1,
    /// The middle of the operator's grid square (no GPS fix).
    Grid = 2,
}

/// A position in microdegrees.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Pos {
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub src: PosSrc,
}

/// The last good data and the radio time (seconds since 1970 UTC) each
/// part was fetched; a time of 0 means never.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Weather {
    /// The position the NWS data is for.
    pub pos: Option<Pos>,
    pub point: Option<Point>,
    pub point_at: u32,
    pub forecast: Forecast<FC_N>,
    pub forecast_at: u32,
    pub station: Text<8>,
    pub obs: Option<Obs>,
    pub obs_at: u32,
    pub alerts: Alerts<AL_N>,
    pub alerts_at: u32,
    pub space: SpaceWx,
    pub space_at: u32,
}

impl Default for Weather {
    fn default() -> Self {
        Self::new()
    }
}

impl Weather {
    pub const fn new() -> Self {
        Weather {
            pos: None,
            point: None,
            point_at: 0,
            forecast: Forecast::new(),
            forecast_at: 0,
            station: Text::new(),
            obs: None,
            obs_at: 0,
            alerts: Alerts::new(),
            alerts_at: 0,
            space: SpaceWx::new(),
            space_at: 0,
        }
    }

    /// Forget the NWS data that belongs to one place (after a move to a
    /// new forecast grid); space weather is the same everywhere and stays.
    pub fn forget_place(&mut self) {
        let space = self.space;
        let space_at = self.space_at;
        *self = Weather::new();
        self.space = space;
        self.space_at = space_at;
    }

    /// When the forecast (the page's main data) was last fetched, if ever.
    pub fn last_good(&self) -> Option<u32> {
        (self.forecast_at != 0 && self.forecast.n > 0).then_some(self.forecast_at)
    }
}
