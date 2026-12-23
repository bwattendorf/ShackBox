//! A reception spot as a point for the map, and a [`Collector`] that keeps
//! the newest ones in a buffer the caller lends.
//!
//! The collector sorts newest first, drops anything older than a settable
//! age, and when the buffer is full keeps the newer spots and drops the
//! oldest. It never allocates: every spot lives in the slice the caller
//! gave.

use crate::callsign::MAX_CALL;
use crate::geo::distance_bearing_e6;
use crate::grid;

/// Which source a spot came from.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u8)]
pub enum Source {
    /// wspr.live (WSPR).
    WsprLive = 0,
    /// PSKReporter (FT8 and other reporting modes).
    PskReporter = 1,
}

/// One station that heard us, placed on the map.
///
/// `#[repr(C)]` with integers only, so the FFI can hand the same bytes to
/// C. Text fields are NUL-padded; `grid` is the 2/4/6/8-character locator
/// the source gave. `time_utc` is seconds since 1970 UTC, or `i64::MIN`
/// when the source gave no usable time.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(C)]
pub struct Spot {
    /// Transmit frequency in Hz (0 if not given).
    pub freq_hz: u64,
    /// Seconds since 1970 UTC, or `i64::MIN` if unknown.
    pub time_utc: i64,
    /// Receiver position, microdegrees, from its grid.
    pub lat_e6: i32,
    pub lon_e6: i32,
    /// Great-circle distance from our grid, metres.
    pub dist_m: u32,
    /// Initial bearing from our grid, degrees true (0..=359).
    pub bearing_deg: u16,
    /// Signal-to-noise ratio in dB (valid only if `has_snr` != 0).
    pub snr_db: i16,
    /// WSPR band code from the source, else 0.
    pub band: i16,
    /// `Source as u8`.
    pub source: u8,
    /// 1 if `snr_db` is a real reading.
    pub has_snr: u8,
    /// 1 if `time_utc` is a real time.
    pub has_time: u8,
    pub _pad: u8,
    /// Receiver callsign, NUL-padded.
    pub call: [u8; MAX_CALL],
    /// Receiver grid, NUL-padded.
    pub grid: [u8; 8],
}

impl Spot {
    /// A zeroed spot, for filling a buffer before collecting into it.
    pub fn blank() -> Spot {
        Spot {
            freq_hz: 0,
            time_utc: i64::MIN,
            lat_e6: 0,
            lon_e6: 0,
            dist_m: 0,
            bearing_deg: 0,
            snr_db: 0,
            band: 0,
            source: Source::WsprLive as u8,
            has_snr: 0,
            has_time: 0,
            _pad: 0,
            call: [0; MAX_CALL],
            grid: [0; 8],
        }
    }

    /// The receiver callsign as bytes (without the NUL padding).
    pub fn call(&self) -> &[u8] {
        let n = self
            .call
            .iter()
            .position(|&c| c == 0)
            .unwrap_or(self.call.len());
        self.call.get(..n).unwrap_or(&[])
    }

    /// The receiver grid as bytes (without the NUL padding).
    pub fn grid(&self) -> &[u8] {
        let n = self
            .grid
            .iter()
            .position(|&c| c == 0)
            .unwrap_or(self.grid.len());
        self.grid.get(..n).unwrap_or(&[])
    }
}

/// A spot read from a source before it is placed: the fields the parsers
/// hand to the collector.
#[derive(Clone, Copy, Debug)]
pub struct Raw<'a> {
    pub call: &'a [u8],
    pub grid: &'a [u8],
    pub freq_hz: u64,
    pub time_utc: Option<i64>,
    pub snr_db: Option<i16>,
    pub band: i16,
    pub source: Source,
}

/// Fills a caller-lent slice with the newest spots, newest first.
///
/// `own_lat_e6`/`own_lon_e6` is where distance and bearing are measured
/// from. A spot whose time is known and older than `now_utc - max_age_s`
/// is dropped (0 turns the age-out off). A spot whose grid does not parse
/// is dropped. When more spots arrive than the slice holds, the oldest are
/// dropped.
pub struct Collector<'a> {
    out: &'a mut [Spot],
    len: usize,
    own_lat_e6: i32,
    own_lon_e6: i32,
    now_utc: i64,
    max_age_s: u32,
    seen: u32,
    dropped_grid: u32,
    dropped_age: u32,
}

impl<'a> Collector<'a> {
    /// A collector writing into `out`, measuring from `own_lat_e6`/
    /// `own_lon_e6`, with `now_utc` the current UTC second and `max_age_s`
    /// the oldest spot to keep (0 = keep all).
    pub fn new(
        out: &'a mut [Spot],
        own_lat_e6: i32,
        own_lon_e6: i32,
        now_utc: i64,
        max_age_s: u32,
    ) -> Collector<'a> {
        Collector {
            out,
            len: 0,
            own_lat_e6,
            own_lon_e6,
            now_utc,
            max_age_s,
            seen: 0,
            dropped_grid: 0,
            dropped_age: 0,
        }
    }

    /// Offer one raw spot. Returns true if it was placed.
    pub fn add(&mut self, r: Raw<'_>) -> bool {
        self.seen = self.seen.saturating_add(1);

        let Some((lat, lon)) = grid::centre(r.grid) else {
            self.dropped_grid = self.dropped_grid.saturating_add(1);
            return false;
        };

        if self.max_age_s != 0 {
            if let Some(t) = r.time_utc {
                // now - t > max_age  (saturating, so a future time is kept).
                let age = self.now_utc.saturating_sub(t);
                if age > i64::from(self.max_age_s) {
                    self.dropped_age = self.dropped_age.saturating_add(1);
                    return false;
                }
            }
        }

        let mut s = Spot::blank();
        let (d, b) = distance_bearing_e6(self.own_lat_e6, self.own_lon_e6, lat, lon);
        s.lat_e6 = lat;
        s.lon_e6 = lon;
        s.dist_m = d;
        s.bearing_deg = b;
        s.freq_hz = r.freq_hz;
        s.band = r.band;
        s.source = r.source as u8;
        if let Some(sn) = r.snr_db {
            s.snr_db = sn;
            s.has_snr = 1;
        }
        match r.time_utc {
            Some(t) => {
                s.time_utc = t;
                s.has_time = 1;
            }
            None => s.time_utc = i64::MIN,
        }
        let n = r.call.len().min(MAX_CALL);
        if let (Some(dst), Some(src)) = (s.call.get_mut(..n), r.call.get(..n)) {
            dst.copy_from_slice(src);
        }
        let gn = r.grid.len().min(s.grid.len());
        if let (Some(dst), Some(src)) = (s.grid.get_mut(..gn), r.grid.get(..gn)) {
            dst.copy_from_slice(src);
        }

        self.insert_sorted(s)
    }

    /// Insert keeping the slice sorted newest first; when full, keep the
    /// newer spots. A spot with no time (`i64::MIN`) sorts after all timed
    /// spots.
    fn insert_sorted(&mut self, s: Spot) -> bool {
        if self.out.is_empty() {
            return false;
        }
        // If the buffer is full and this spot is not newer than the oldest
        // kept, drop it.
        if self.len == self.out.len() {
            let last = self
                .out
                .get(self.len - 1)
                .map(|x| x.time_utc)
                .unwrap_or(i64::MIN);
            if s.time_utc <= last {
                return false;
            }
        }
        // Find the insertion point (first slot whose time is < this one's).
        let mut i = 0;
        while i < self.len {
            let ti = self.out.get(i).map(|x| x.time_utc).unwrap_or(i64::MIN);
            if ti < s.time_utc {
                break;
            }
            i += 1;
        }
        let end = self.out.len();
        // Shift [i..] down by one, within the buffer, dropping the last if
        // it is now full.
        let top = if self.len < end { self.len } else { end - 1 };
        let mut j = top;
        while j > i {
            let prev = match self.out.get(j - 1) {
                Some(&p) => p,
                None => return false,
            };
            if let Some(slot) = self.out.get_mut(j) {
                *slot = prev;
            }
            j -= 1;
        }
        if i >= end {
            return false;
        }
        if let Some(slot) = self.out.get_mut(i) {
            *slot = s;
        }
        if self.len < end {
            self.len += 1;
        }
        true
    }

    /// How many spots are placed.
    pub fn len(&self) -> usize {
        self.len
    }

    /// True if no spot is placed.
    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// How many raw spots were offered in all.
    pub fn seen(&self) -> u32 {
        self.seen
    }

    /// How many were dropped for a bad grid.
    pub fn dropped_grid(&self) -> u32 {
        self.dropped_grid
    }

    /// How many were dropped for being too old.
    pub fn dropped_age(&self) -> u32 {
        self.dropped_age
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn raw<'a>(call: &'a [u8], grid: &'a [u8], t: i64) -> Raw<'a> {
        Raw {
            call,
            grid,
            freq_hz: 14_097_000,
            time_utc: Some(t),
            snr_db: Some(-10),
            band: 14,
            source: Source::WsprLive,
        }
    }

    #[test]
    fn newest_first() {
        let mut buf = [Spot::blank(); 8];
        let mut c = Collector::new(&mut buf, 42_000_000, -72_000_000, 1000, 0);
        c.add(raw(b"K1ABC", b"FN42", 100));
        c.add(raw(b"K2DEF", b"EM10", 300));
        c.add(raw(b"K3GHI", b"JO01", 200));
        assert_eq!(c.len(), 3);
        assert_eq!(buf[0].time_utc, 300);
        assert_eq!(buf[1].time_utc, 200);
        assert_eq!(buf[2].time_utc, 100);
        // distance/bearing filled, grid kept.
        assert!(buf[0].dist_m > 0);
        assert_eq!(buf[1].grid(), b"JO01");
    }

    #[test]
    fn ages_out_old_spots() {
        let mut buf = [Spot::blank(); 8];
        let mut c = Collector::new(&mut buf, 0, 0, 10_000, 3600);
        assert!(c.add(raw(b"K1ABC", b"FN42", 9_000))); // 1000 s old, kept
        assert!(!c.add(raw(b"K2DEF", b"FN42", 1_000))); // 9000 s old, dropped
        assert_eq!(c.len(), 1);
        assert_eq!(c.dropped_age(), 1);
    }

    #[test]
    fn full_buffer_keeps_newest() {
        let mut buf = [Spot::blank(); 2];
        let mut c = Collector::new(&mut buf, 0, 0, 0, 0);
        c.add(raw(b"A1A", b"FN42", 10));
        c.add(raw(b"B1B", b"FN42", 20));
        // Buffer full; an older one is dropped, a newer one evicts the oldest.
        assert!(!c.add(raw(b"C1C", b"FN42", 5)));
        assert!(c.add(raw(b"D1D", b"FN42", 30)));
        assert_eq!(c.len(), 2);
        assert_eq!(buf[0].time_utc, 30);
        assert_eq!(buf[1].time_utc, 20);
    }

    #[test]
    fn bad_grid_dropped() {
        let mut buf = [Spot::blank(); 4];
        let mut c = Collector::new(&mut buf, 0, 0, 0, 0);
        assert!(!c.add(raw(b"K1ABC", b"ZZ99", 1)));
        assert_eq!(c.len(), 0);
        assert_eq!(c.dropped_grid(), 1);
    }
}
