//! The radio's optional on-radio DVRef refresh: a **planner** that decides
//! which network list to fetch next and holds DVRef's one-per-6-hours
//! limit. Offline logic only.
//!
//! **There is no network code here.** The firmware owns the Wi-Fi socket
//! and the SD card; this picks a list, builds its request path, and keeps
//! the rate limit. The fetched bytes go back through [`crate::parse`] and
//! [`crate::Builder`] to rebuild `\SHACKBOX\CONFIG\DVDIR.BIN`, exactly as
//! the PC tool `tools/dvdir_fetch.py` does.
//!
//! DVRef (<https://dvref.com/>) took over the YSF registry in June 2025 and
//! also lists DMR networks, M17 (MREFD), P25 and NXDN reflectors. Its
//! public data is CC BY 4.0 (<https://dvref.com/aup/>); Bruce read the AUP
//! on 2026-12-23 and approved its use with the credit kept and the fetch
//! limit obeyed. DVRef's anonymous tier allows one retrieval per list per
//! source IP every six hours (<https://dvref.com/docs/api-guide/>), so a
//! failed try waits its six hours too (mirroring the PC tool), and the
//! planner never returns the same list again inside that window.
//!
//! The feature is OFF by default (a new outbound service; see
//! `docs/SERVICES.md`): the firmware only drives the planner once the
//! operator turns the refresh on. DVRef's anonymous tier asks for a
//! software User-Agent plus the operator's call sign and a contact; those
//! are sent to DVRef only, exactly as the operator typed them, never
//! stored and never logged.
//!
//! `no_std`, no allocation, no panics; integers only.

use crate::Kind;

/// DVRef's anonymous tier: one retrieval per list per six hours.
pub const MIN_REFETCH_S: u32 = 6 * 3600;

/// DVRef's v2 API base (every list path is relative to this).
pub const API_BASE: &str = "https://dvref.com/api/v2/";

/// The User-Agent the firmware sends (DVRef asks for a software name).
pub const USER_AGENT: &str = "ShackBox-dvdir/1.0";

/// The credit the directory reader shows for DVRef data.
pub const CREDIT: &str = "Directory data: DVRef (CC BY 4.0)";

/// The attribution line for the docs and the About page.
pub const ATTRIBUTION: &str = "Reflector data provided by DVRef - https://dvref.com/ (CC BY 4.0)";

/// How many DVRef lists the planner knows.
pub const LISTS: usize = 5;

/// One DVRef list the radio can refresh. The order is fixed; the numbers
/// are the planner's own (not written to any file), so they may be
/// reordered only with the tests, never relied on across versions.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum List {
    /// YSF reflectors (the former YSF registry).
    Ysf = 0,
    /// DMR networks (master host files; passwords are never kept).
    Dmr = 1,
    /// M17 reflectors (MREFD).
    M17 = 2,
    /// P25 reflectors.
    P25 = 3,
    /// NXDN reflectors.
    Nxdn = 4,
}

impl List {
    /// The list for index `i` (`0..LISTS`), or `None`.
    pub fn from_index(i: usize) -> Option<List> {
        match i {
            0 => Some(List::Ysf),
            1 => Some(List::Dmr),
            2 => Some(List::M17),
            3 => Some(List::P25),
            4 => Some(List::Nxdn),
            _ => None,
        }
    }

    /// This list's index (`0..LISTS`).
    pub fn index(self) -> usize {
        self as usize
    }

    /// The API path relative to [`API_BASE`] (the request the firmware
    /// builds is `API_BASE` + this).
    pub fn path(self) -> &'static str {
        match self {
            List::Ysf => "ysf/reflectors/",
            List::Dmr => "dmr/networks/",
            List::M17 => "mrefd/reflectors/",
            List::P25 => "p25/reflectors/",
            List::Nxdn => "nxdn/reflectors/",
        }
    }

    /// The directory [`Kind`] the list's records become.
    pub fn kind(self) -> Kind {
        match self {
            List::Ysf => Kind::YsfReflector,
            List::Dmr => Kind::DmrMaster,
            List::M17 => Kind::M17Reflector,
            List::P25 => Kind::P25Reflector,
            List::Nxdn => Kind::NxdnReflector,
        }
    }

    /// A short name for the screen (`"YSF"`, `"DMR"`, ...).
    pub fn name(self) -> &'static str {
        self.kind().label()
    }
}

/// The refresh planner: which enabled list is due to fetch, and when each
/// may be fetched again. One per radio; the firmware keeps it across a
/// run (not across a power-off: a fresh boot may fetch once, which is well
/// inside DVRef's per-IP window over a day).
///
/// `now_s` is seconds from any steady clock. `enabled` is a bit per list
/// (`1 << List::index`); only enabled lists are ever returned.
#[derive(Clone, Copy, Debug)]
pub struct Planner {
    enabled: u8,
    tried: u8,
    last_try: [u32; LISTS],
}

impl Default for Planner {
    fn default() -> Self {
        Planner::new()
    }
}

impl Planner {
    /// A planner with no list enabled and nothing yet tried.
    pub const fn new() -> Self {
        Planner {
            enabled: 0,
            tried: 0,
            last_try: [0; LISTS],
        }
    }

    /// Enable exactly the lists in `mask` (bit `List::index`); bits above
    /// [`LISTS`] are ignored.
    pub fn set_enabled(&mut self, mask: u8) {
        self.enabled = mask & ((1 << LISTS) - 1);
    }

    /// Turn one list on or off.
    pub fn enable(&mut self, list: List, on: bool) {
        let bit = 1u8 << list.index();
        if on {
            self.enabled |= bit;
        } else {
            self.enabled &= !bit;
        }
    }

    /// Whether a list is enabled.
    pub fn is_enabled(&self, list: List) -> bool {
        self.enabled & (1 << list.index()) != 0
    }

    /// Seconds until `list` may be fetched again: `0` when it is due now
    /// (never tried, overdue, or the clock went backwards), else the wait.
    /// `None` when the list is not enabled.
    pub fn due_in(&self, list: List, now_s: u32) -> Option<u32> {
        if !self.is_enabled(list) {
            return None;
        }
        let i = list.index();
        if self.tried & (1 << i) == 0 {
            return Some(0); // never tried: due now
        }
        let last = self.last_try[i];
        if now_s < last {
            return Some(0); // a power-off reset the clock backwards: let it fetch
        }
        let waited = now_s - last;
        Some(MIN_REFETCH_S.saturating_sub(waited))
    }

    /// The next enabled list that is due to fetch at `now_s` (the lowest
    /// index that is due), or `None` when none is due yet.
    pub fn next_due(&self, now_s: u32) -> Option<List> {
        for i in 0..LISTS {
            let list = List::from_index(i)?;
            if self.due_in(list, now_s) == Some(0) {
                return Some(list);
            }
        }
        None
    }

    /// Record that a fetch of `list` was attempted at `now_s`. Call this
    /// whether the fetch succeeds or fails, so a failed try also waits its
    /// six hours (as DVRef's per-IP limit counts the request, not the
    /// result). Does nothing for a list out of range.
    pub fn record_try(&mut self, list: List, now_s: u32) {
        let i = list.index();
        if i < LISTS {
            self.tried |= 1 << i;
            self.last_try[i] = now_s;
        }
    }

    /// True once every enabled list has been tried at least once, so the
    /// firmware has a full set to rebuild `DVDIR.BIN` from. (With no list
    /// enabled this is false: there is nothing to rebuild.)
    pub fn all_enabled_tried(&self) -> bool {
        self.enabled != 0 && self.enabled & self.tried == self.enabled
    }
}
