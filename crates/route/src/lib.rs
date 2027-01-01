//! Repeaters along a route.
//!
//! Given a route (a GPX track or a list of lat/lon waypoints, see
//! [`gpx`] and [`waypoints`]) and the user's repeater directory (the
//! `repeaters` crate's CSV), this finds every repeater within `N` km of
//! the route and lists them **in travel order**: by how far along the
//! route their nearest approach is. Each one carries its distance from
//! the route (the shortest distance to any leg, not just to a waypoint)
//! and its along-route position, so a long drive can be read as "next up".
//!
//! The distance is the great-circle cross-track distance to each leg
//! (clamped to the leg's ends), the same spherical maths the radar view
//! (`aprs::radar`) uses, so it is right across the date line and near the
//! poles. A repeater that comes close to two legs is listed once, at its
//! single nearest approach.
//!
//! No list ships with ShackBox (published directories have their own
//! terms): the user brings a CSV they may use. Nothing here tunes or
//! transmits; turning the chosen repeaters into one-tap presets
//! ([`to_presets`]) only tunes and opens a page, like every preset.
//!
//! `no_std`, allocation-free (the caller lends the route and the result
//! buffers), no panics; every size is bounded.
#![no_std]

pub mod gpx;

use repeaters::Repeater;

/// Earth radius, km (the mean the rest of ShackBox uses).
const R_KM: f64 = 6371.0088;
/// Half the Earth's circumference, metres: the farthest anything can be.
const MAX_M: u64 = 20_040_000;

/// One route point. Integer coordinates, 1e-7 degree (as the GPS and the
/// repeater directory use).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Point {
    pub lat_e7: i32,
    pub lon_e7: i32,
}

impl Point {
    pub const fn new(lat_e7: i32, lon_e7: i32) -> Point {
        Point { lat_e7, lon_e7 }
    }
    fn lat(self) -> f64 {
        f64::from(self.lat_e7) / 1e7
    }
    fn lon(self) -> f64 {
        f64::from(self.lon_e7) / 1e7
    }
    /// A coordinate on the globe.
    pub fn valid(self) -> bool {
        self.lat_e7.unsigned_abs() <= 900_000_000 && self.lon_e7.unsigned_abs() <= 1_800_000_000
    }
}

/// Where a point lies relative to the route.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Approach {
    /// Shortest distance from the point to the route, metres.
    pub dist_m: u32,
    /// Distance along the route, from its start to the nearest approach,
    /// metres.
    pub along_m: u64,
}

/// A repeater placed on the route.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Hit {
    pub rpt: Repeater,
    /// Shortest distance from the route, metres.
    pub dist_m: u32,
    /// Position along the route of the nearest approach, metres.
    pub along_m: u64,
}

/// Total great-circle length of the route, metres. 0 for fewer than two
/// points.
pub fn length_m(route: &[Point]) -> u64 {
    let mut total = 0u64;
    for w in route.windows(2) {
        let (a, b) = (w[0], w[1]);
        let (d_km, _) = aprs::stations::distance_bearing(a.lat(), a.lon(), b.lat(), b.lon());
        total = total.saturating_add(km_to_m(d_km));
    }
    total.min(MAX_M)
}

fn km_to_m(km: f64) -> u64 {
    if !km.is_finite() || km <= 0.0 {
        return 0;
    }
    let m = libm::round(km * 1000.0);
    if m >= MAX_M as f64 {
        MAX_M
    } else {
        m as u64
    }
}

/// The nearest approach of a point to the route, or `None` for an empty
/// route or a point off the globe.
///
/// A one-point route is just that point (distance to it, along 0). For
/// more points, each leg A→B is a great-circle arc: the foot of the
/// perpendicular from the point, clamped to A or B when it falls beyond
/// the leg, and the shortest over every leg wins.
pub fn nearest_approach(route: &[Point], lat_e7: i32, lon_e7: i32) -> Option<Approach> {
    let p = Point { lat_e7, lon_e7 };
    if route.is_empty() || !p.valid() {
        return None;
    }
    // A single point: distance to it.
    if route.len() == 1 {
        let a = route.first()?;
        let (d_km, _) = aprs::stations::distance_bearing(a.lat(), a.lon(), p.lat(), p.lon());
        if !d_km.is_finite() {
            return None;
        }
        return Some(Approach {
            dist_m: m_u32(km_to_m(d_km)),
            along_m: 0,
        });
    }
    let mut best_dist_m: Option<u64> = None;
    let mut best_along_m = 0u64;
    let mut cum_m = 0u64;
    for w in route.windows(2) {
        let (a, b) = (w[0], w[1]);
        let (d_ab_km, brg_ab) =
            aprs::stations::distance_bearing(a.lat(), a.lon(), b.lat(), b.lon());
        let seg_m = km_to_m(d_ab_km);
        let (d_ap_km, brg_ap) =
            aprs::stations::distance_bearing(a.lat(), a.lon(), p.lat(), p.lon());
        if d_ap_km.is_finite() && brg_ap.is_finite() && brg_ab.is_finite() {
            let (dist_km, along_in_m) = if d_ab_km < 1e-6 {
                // A and B are the same point: distance to A.
                (d_ap_km, 0u64)
            } else {
                leg_approach(d_ap_km, brg_ap, brg_ab, seg_m, b, p)
            };
            let dist_m = km_to_m(dist_km);
            if best_dist_m.is_none_or(|best| dist_m < best) {
                best_dist_m = Some(dist_m);
                best_along_m = cum_m.saturating_add(along_in_m).min(MAX_M);
            }
        }
        cum_m = cum_m.saturating_add(seg_m);
    }
    best_dist_m.map(|d| Approach {
        dist_m: m_u32(d),
        along_m: best_along_m,
    })
}

/// Cross-track solution for one leg. Returns (distance km, along-leg m).
fn leg_approach(
    d_ap_km: f64,
    brg_ap: f64,
    brg_ab: f64,
    seg_m: u64,
    b: Point,
    p: Point,
) -> (f64, u64) {
    let delta13 = d_ap_km / R_KM;
    let bdiff = (brg_ap - brg_ab).to_radians();
    // Cross-track angular distance; clamp the asin argument against rounding.
    let xt_arg = clamp(libm::sin(delta13) * libm::sin(bdiff), -1.0, 1.0);
    let dxt = libm::asin(xt_arg);
    let cos_dxt = libm::cos(dxt);
    // Foot-of-perpendicular is behind A when the point is more than a right
    // angle off the leg's heading.
    if libm::cos(bdiff) < 0.0 {
        return (d_ap_km, 0);
    }
    // Along-track angular distance from A (magnitude; the branch above gives
    // the sign).
    let dat = if libm::fabs(cos_dxt) < 1e-12 {
        0.0
    } else {
        libm::acos(clamp(libm::cos(delta13) / cos_dxt, -1.0, 1.0))
    };
    let along_m = km_to_m(dat * R_KM);
    if along_m >= seg_m {
        // Beyond B: distance to B, at the leg's end.
        let (d_bp_km, _) = aprs::stations::distance_bearing(b.lat(), b.lon(), p.lat(), p.lon());
        let d = if d_bp_km.is_finite() {
            d_bp_km
        } else {
            d_ap_km
        };
        (d, seg_m)
    } else {
        (libm::fabs(dxt) * R_KM, along_m)
    }
}

fn clamp(v: f64, lo: f64, hi: f64) -> f64 {
    if v < lo {
        lo
    } else if v > hi {
        hi
    } else {
        v
    }
}

fn m_u32(m: u64) -> u32 {
    m.min(u64::from(u32::MAX)) as u32
}

/// Whether two repeaters are the same station (to list it once even if the
/// directory holds the row twice). The nearest-approach test already lists
/// a repeater near two legs once; this folds duplicate rows.
fn same(a: &Repeater, b: &Repeater) -> bool {
    a.out_khz == b.out_khz && a.mode == b.mode && a.call == b.call
}

/// Keeps the repeaters near a route, in travel order, in memory the caller
/// lends. Feed the directory CSV one line at a time, or offer parsed
/// [`Repeater`]s, then read [`Collector::hits`].
///
/// The buffer the caller lends bounds how many are kept: when it is full,
/// the ones earliest in travel order are kept (a later repeater past a full
/// buffer is dropped), so it reads as "the next N coming up".
pub struct Collector<'a> {
    route: &'a [Point],
    route_len_m: u64,
    /// Farthest from the route to keep, metres (0: no limit).
    max_m: u32,
    hits: &'a mut [Option<Hit>],
    /// Reads the directory CSV.
    pub reader: repeaters::Reader,
    /// Repeaters that passed the distance test (before the buffer bound).
    pub matched: u32,
}

impl<'a> Collector<'a> {
    /// `max_m` 0 keeps every repeater (sorted by travel order); otherwise
    /// only those within `max_m` metres of the route. `None` for an empty
    /// route or a route with a point off the globe.
    pub fn new(
        route: &'a [Point],
        max_m: u32,
        hits: &'a mut [Option<Hit>],
    ) -> Option<Collector<'a>> {
        if route.is_empty() || route.iter().any(|p| !p.valid()) {
            return None;
        }
        for h in hits.iter_mut() {
            *h = None;
        }
        Some(Collector {
            route,
            route_len_m: length_m(route),
            max_m,
            hits,
            reader: repeaters::Reader::new(),
            matched: 0,
        })
    }

    /// The whole route's length, metres.
    pub fn route_len_m(&self) -> u64 {
        self.route_len_m
    }

    /// One CSV line (without its end of line; a trailing CR is fine).
    pub fn line(&mut self, raw: &[u8]) {
        if let Ok(Some(r)) = self.reader.line(raw.strip_suffix(b"\r").unwrap_or(raw)) {
            self.offer(r);
        }
    }

    /// Consider one already-parsed repeater.
    pub fn offer(&mut self, r: Repeater) {
        if !r.has_pos() {
            return; // nobody knows whether it is near the route
        }
        let Some(ap) = nearest_approach(self.route, r.lat_e7, r.lon_e7) else {
            return;
        };
        if self.max_m != 0 && ap.dist_m > self.max_m {
            return;
        }
        self.matched = self.matched.wrapping_add(1);
        self.insert(Hit {
            rpt: r,
            dist_m: ap.dist_m,
            along_m: ap.along_m,
        });
    }

    fn insert(&mut self, hit: Hit) {
        insert_hit(self.hits, hit);
    }

    /// How many repeaters are kept.
    pub fn count(&self) -> usize {
        self.hits.iter().take_while(|s| s.is_some()).count()
    }

    /// The kept repeaters, closest-along (first in travel order) first.
    pub fn hits(&self) -> impl Iterator<Item = &Hit> {
        self.hits.iter().map_while(|s| s.as_ref())
    }

    /// The `i`-th kept repeater (0 = first in travel order).
    pub fn get(&self, i: usize) -> Option<&Hit> {
        self.hits.get(i).and_then(|s| s.as_ref())
    }
}

/// Insert a hit into a travel-ordered buffer the caller lends, folding a
/// duplicate row (same station) to whichever copy is nearer the route and,
/// when the buffer is full, keeping the ones earliest in travel order.
/// The buffer holds `Some(..)` at its front and `None` after.
pub fn insert_hit(hits: &mut [Option<Hit>], hit: Hit) {
    // Fold a duplicate row: keep whichever is nearer the route.
    for slot in hits.iter_mut() {
        if let Some(h) = slot {
            if same(&h.rpt, &hit.rpt) {
                if hit.dist_m < h.dist_m {
                    *slot = Some(hit);
                    resort(hits);
                }
                return;
            }
        }
    }
    // Insert in travel order, dropping the farthest-along when full.
    let pos = hits
        .iter()
        .position(|s| s.is_none_or(|x| hit.along_m < x.along_m));
    let Some(pos) = pos else { return };
    let mut carry = Some(hit);
    for slot in hits.iter_mut().skip(pos) {
        carry = core::mem::replace(slot, carry);
        if carry.is_none() {
            break;
        }
    }
}

/// Put the kept hits back into travel order after a duplicate replaced one
/// (its distance, not its position, changed, so a resort is cheap and
/// rarely needed). Insertion sort on the filled front of the buffer.
fn resort(hits: &mut [Option<Hit>]) {
    let n = hits.iter().take_while(|s| s.is_some()).count();
    for i in 1..n {
        let mut j = i;
        while j > 0 {
            let a = hits.get(j - 1).copied().flatten();
            let b = hits.get(j).copied().flatten();
            match (a, b) {
                (Some(a), Some(b)) if b.along_m < a.along_m => {
                    if let Some(s) = hits.get_mut(j - 1) {
                        *s = Some(b);
                    }
                    if let Some(s) = hits.get_mut(j) {
                        *s = Some(a);
                    }
                    j -= 1;
                }
                _ => break,
            }
        }
    }
}

/// Turn the kept repeaters into one-tap presets (in travel order), using
/// the shared `presets` builder: each tunes to the repeater's output with
/// its offset and tone and opens the right page, and never transmits.
/// Repeaters that cannot become a preset (unknown mode, no call) are
/// skipped. How many were written into `out`.
pub fn to_presets<const M: usize>(hits: &[&Hit], out: &mut presets::List<M>) -> usize {
    let mut added = 0;
    for h in hits {
        let found = repeaters::Found {
            rpt: h.rpt,
            dist_m: h.dist_m,
            bearing: 0,
        };
        if let Some(p) = presets::rpt::from_found(&found) {
            if out.add(p).is_ok() {
                added += 1;
            }
        }
    }
    added
}

/// Parse a plain waypoint list: one `lat,lon` (decimal degrees, north and
/// east positive) a line, into `out`. Blank lines and `#` comments are
/// skipped; a line that cannot be read is skipped and counted. Returns
/// (points written, lines skipped). Stops writing when `out` is full (the
/// rest count as skipped).
pub fn waypoints(text: &[u8], out: &mut [Point]) -> (usize, usize) {
    let mut written = 0;
    let mut skipped = 0;
    for line in text.split(|c| *c == b'\n') {
        let line = trim(line.strip_suffix(b"\r").unwrap_or(line));
        if line.is_empty() || line.first() == Some(&b'#') {
            continue;
        }
        match parse_latlon(line) {
            Some(p) => match out.get_mut(written) {
                Some(slot) => {
                    *slot = p;
                    written += 1;
                }
                None => skipped += 1,
            },
            None => skipped += 1,
        }
    }
    (written, skipped)
}

/// `lat,lon` to a point, both decimal degrees on the globe.
pub fn parse_latlon(line: &[u8]) -> Option<Point> {
    let comma = line.iter().position(|c| *c == b',')?;
    let lat = decimal_e7(trim(line.get(..comma)?))?;
    let lon = decimal_e7(trim(line.get(comma + 1..)?))?;
    let p = Point {
        lat_e7: lat,
        lon_e7: lon,
    };
    p.valid().then_some(p)
}

/// A decimal-degree string to 1e-7 degrees.
pub(crate) fn decimal_e7(s: &[u8]) -> Option<i32> {
    repeaters::fixed(s, 7).and_then(|v| i32::try_from(v).ok())
}

pub(crate) fn trim(s: &[u8]) -> &[u8] {
    let a = s
        .iter()
        .position(|c| !c.is_ascii_whitespace())
        .unwrap_or(s.len());
    let b = s
        .iter()
        .rposition(|c| !c.is_ascii_whitespace())
        .map_or(a, |i| i + 1);
    s.get(a..b).unwrap_or(&[])
}
