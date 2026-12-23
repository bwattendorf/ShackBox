//! Why the page has no (fresh) data. Never a bare "no data": the page
//! shows one reason from here and, when there is one, the last good
//! forecast with its age.

use crate::store::{Pos, PosSrc};

/// The position to ask about: the GPS fix if there is one, else the
/// middle of the operator's grid square, else none. A fix outside the
/// globe is treated as no fix.
pub fn position(fix: Option<(i32, i32)>, grid: &[u8]) -> Option<Pos> {
    if let Some((lat, lon)) = fix {
        if (-90_000_000..=90_000_000).contains(&lat) && (-180_000_000..=180_000_000).contains(&lon)
        {
            return Some(Pos {
                lat_e6: lat,
                lon_e6: lon,
                src: PosSrc::Gps,
            });
        }
    }
    let (lat, lon) = hamclock::grid::centre(grid)?;
    Some(Pos {
        lat_e6: lat,
        lon_e6: lon,
        src: PosSrc::Grid,
    })
}

/// How the last request went.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum LastErr {
    #[default]
    None,
    /// No answer at all (DNS, connect or TLS failed, or timed out).
    NoInternet,
    /// Answered with an error (4xx other than 404/429, or 5xx).
    Refused,
    /// 429, or a 503 with Retry-After.
    RateLimited,
    /// `/points` answered 404: no NWS forecast here (outside the US).
    Outside,
    /// Answered, but not in a form we can read.
    Parse,
}

/// The reason shown. Codes are the C interface's `SBX_WX_WHY_*`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reason {
    Ok = 0,
    WifiOff = 1,
    NotJoined = 2,
    NoPosition = 3,
    NoInternet = 4,
    RateLimited = 5,
    Refused = 6,
    OutsideCoverage = 7,
    ParseError = 8,
    /// Nothing wrong found, but the data is old (page not opened, or
    /// background fetching OFF).
    Stale = 9,
    /// Nothing fetched yet and nothing wrong found: the first fetch is due.
    Waiting = 10,
}

impl Reason {
    /// One line for the page (ASCII).
    pub fn text(self) -> &'static str {
        match self {
            Reason::Ok => "",
            Reason::WifiOff => "Wi-Fi is off",
            Reason::NotJoined => "Wi-Fi is not joined to a network",
            Reason::NoPosition => "No position: no GPS fix and no grid square set",
            Reason::NoInternet => "No internet through this Wi-Fi",
            Reason::RateLimited => "Weather service busy (rate limit), will retry",
            Reason::Refused => "Weather service refused the request",
            Reason::OutsideCoverage => "No NWS forecast for this position (US only)",
            Reason::ParseError => "Weather answer could not be read",
            Reason::Stale => "Forecast is old: open the page on Wi-Fi to refresh",
            Reason::Waiting => "Getting the forecast",
        }
    }
}

/// What the radio knows when the page asks.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Inputs {
    pub now: u32,
    pub wifi_on: bool,
    pub joined: bool,
    pub pos: Option<Pos>,
    pub last_err: LastErr,
    /// When the last good forecast was fetched.
    pub last_good: Option<u32>,
    /// Older than this (seconds) is stale.
    pub stale_after: u32,
}

/// Default: a forecast more than 6 hours old is stale (the NWS updates
/// them about hourly, and at least every few hours).
pub const STALE_AFTER: u32 = 6 * 3600;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Status {
    pub reason: Reason,
    /// Age of the last good forecast in seconds, if there is one.
    pub age: Option<u32>,
    /// Where the position came from (none: no position).
    pub pos_src: Option<PosSrc>,
}

/// The reason to show. Fresh data is `Ok` whatever else is wrong (it can
/// be shown as it is), unless the last answer said the place is outside
/// the NWS's area. Otherwise the first cause found, in the order the
/// operator would fix them: Wi-Fi off, not joined, no position, then what
/// the last request said, then stale or waiting.
pub fn diagnose(i: &Inputs) -> Status {
    let age = i.last_good.map(|t| i.now.saturating_sub(t));
    let st = |reason| Status {
        reason,
        age,
        pos_src: i.pos.map(|p| p.src),
    };
    let fresh = age.is_some_and(|a| a <= i.stale_after);
    if fresh && i.last_err != LastErr::Outside {
        return st(Reason::Ok);
    }
    if !i.wifi_on {
        return st(Reason::WifiOff);
    }
    if !i.joined {
        return st(Reason::NotJoined);
    }
    if i.pos.is_none() {
        return st(Reason::NoPosition);
    }
    match i.last_err {
        LastErr::NoInternet => st(Reason::NoInternet),
        LastErr::RateLimited => st(Reason::RateLimited),
        LastErr::Refused => st(Reason::Refused),
        LastErr::Outside => st(Reason::OutsideCoverage),
        LastErr::Parse => st(Reason::ParseError),
        LastErr::None if age.is_some() => st(Reason::Stale),
        LastErr::None => st(Reason::Waiting),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const NOW: u32 = 1_800_000_000;
    // A made-up place (not anybody's home): 40.5 N, 75.5 W.
    const POS: Pos = Pos {
        lat_e6: 40_500_000,
        lon_e6: -75_500_000,
        src: PosSrc::Gps,
    };

    fn base() -> Inputs {
        Inputs {
            now: NOW,
            wifi_on: true,
            joined: true,
            pos: Some(POS),
            last_err: LastErr::None,
            last_good: Some(NOW - 600),
            stale_after: STALE_AFTER,
        }
    }

    fn why(f: impl Fn(&mut Inputs)) -> Status {
        let mut i = base();
        f(&mut i);
        diagnose(&i)
    }

    #[test]
    fn every_reason() {
        let old = Some(NOW - STALE_AFTER - 1);
        assert_eq!(why(|_| {}).reason, Reason::Ok);
        assert_eq!(why(|_| {}).age, Some(600));
        assert_eq!(why(|i| i.last_good = old).reason, Reason::Stale);
        assert_eq!(why(|i| i.last_good = old).age, Some(STALE_AFTER + 1));
        assert_eq!(why(|i| i.last_good = None).reason, Reason::Waiting);
        assert_eq!(why(|i| i.last_good = None).age, None);
        assert_eq!(
            why(|i| {
                i.last_good = old;
                i.wifi_on = false
            })
            .reason,
            Reason::WifiOff
        );
        assert_eq!(
            why(|i| {
                i.last_good = old;
                i.joined = false
            })
            .reason,
            Reason::NotJoined
        );
        assert_eq!(
            why(|i| {
                i.last_good = None;
                i.pos = None
            })
            .reason,
            Reason::NoPosition
        );
        assert_eq!(
            why(|i| {
                i.last_good = None;
                i.pos = None
            })
            .pos_src,
            None
        );
        let e = |err| {
            why(move |i| {
                i.last_good = old;
                i.last_err = err
            })
            .reason
        };
        assert_eq!(e(LastErr::NoInternet), Reason::NoInternet);
        assert_eq!(e(LastErr::RateLimited), Reason::RateLimited);
        assert_eq!(e(LastErr::Refused), Reason::Refused);
        assert_eq!(e(LastErr::Outside), Reason::OutsideCoverage);
        assert_eq!(e(LastErr::Parse), Reason::ParseError);
        // Outside shows even with a fresh forecast from the last place.
        assert_eq!(
            why(|i| i.last_err = LastErr::Outside).reason,
            Reason::OutsideCoverage
        );
        // Fresh data is fine even with Wi-Fi off or a failed refresh.
        assert_eq!(why(|i| i.wifi_on = false).reason, Reason::Ok);
        assert_eq!(why(|i| i.last_err = LastErr::NoInternet).reason, Reason::Ok);
        // Every reason has a line, and only Ok's is empty.
        for r in [
            Reason::WifiOff,
            Reason::NotJoined,
            Reason::NoPosition,
            Reason::NoInternet,
            Reason::RateLimited,
            Reason::Refused,
            Reason::OutsideCoverage,
            Reason::ParseError,
            Reason::Stale,
            Reason::Waiting,
        ] {
            assert!(!r.text().is_empty() && r.text().is_ascii());
        }
        assert!(Reason::Ok.text().is_empty());
        // A clock behind the fetch time reads as age 0, not a huge age.
        assert_eq!(why(|i| i.last_good = Some(NOW + 50)).age, Some(0));
    }

    #[test]
    fn earlier_causes_win() {
        let s = why(|i| {
            i.last_good = None;
            i.wifi_on = false;
            i.joined = false;
            i.pos = None;
            i.last_err = LastErr::Parse;
        });
        assert_eq!(s.reason, Reason::WifiOff);
        let s = why(|i| {
            i.last_good = None;
            i.pos = None;
            i.last_err = LastErr::Parse;
        });
        assert_eq!(s.reason, Reason::NoPosition);
    }

    #[test]
    fn position_falls_back_to_the_grid_centre() {
        assert_eq!(
            position(Some((40_500_000, -75_500_000)), b"FN20"),
            Some(POS)
        );
        let g = position(None, b"FN20").unwrap();
        assert_eq!(g.src, PosSrc::Grid);
        // FN20 spans 40-41 N, 76-74 W: its middle is 40.5 N, 75 W.
        assert_eq!((g.lat_e6, g.lon_e6), (40_500_000, -75_000_000));
        assert_eq!(
            position(Some((91_000_000, 0)), b"FN20").map(|p| p.src),
            Some(PosSrc::Grid)
        );
        assert_eq!(position(None, b""), None);
        assert_eq!(position(None, b"ZZ99"), None);
    }
}
