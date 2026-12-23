//! Pass prediction and sky-plot tracks.
//!
//! A pass is the time the satellite is above a minimum elevation. The
//! search samples the elevation every [`STEP_S`] seconds, finds each
//! crossing of the minimum by bisection to about 0.1 s, and the highest
//! point by golden-section search. A pass too short to show above the
//! minimum at any sample is still found: where a sample is a local peak
//! below the minimum but within [`PEAK_MARGIN_DEG`] of it, the true peak
//! between the neighbouring samples is searched for.

use crate::look::Observer;
use crate::sgp4::{Error, Sgp4};

/// Coarse step, seconds.
pub const STEP_S: f64 = 30.0;
/// How close (degrees) a sampled local peak below the minimum must be to
/// be looked at more closely.
pub const PEAK_MARGIN_DEG: f64 = 5.0;
const SEC: f64 = 1.0 / 86_400.0;
/// Refinement tolerance, days (0.05 s).
const TOL: f64 = 0.05 * SEC;

/// One pass. Times are days since 1970-01-01 UTC.
#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct Pass {
    /// Acquisition of signal: rises through the minimum elevation.
    pub aos: f64,
    /// Time of closest approach (highest elevation).
    pub tca: f64,
    /// Loss of signal: sets through the minimum elevation.
    pub los: f64,
    pub max_el_deg: f64,
    pub aos_az_deg: f64,
    pub tca_az_deg: f64,
    pub los_az_deg: f64,
    /// Already up at the start of the window (`aos` is the window start).
    pub up_at_start: bool,
    /// Still up at the end of the window (`los` is the window end).
    pub up_at_end: bool,
}

/// The result of a search: how many passes were written, and why it
/// stopped early if it did (a decayed satellite, say).
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Search {
    pub found: usize,
    pub stopped: Option<Error>,
}

struct Ctx<'a> {
    sat: &'a Sgp4,
    obs: &'a Observer,
    min_el: f64,
}

impl Ctx<'_> {
    /// Elevation above the minimum, degrees, and the azimuth.
    fn f(&self, t: f64) -> Result<(f64, f64), Error> {
        let l = self.obs.look(self.sat, t)?;
        Ok((l.el_deg - self.min_el, l.az_deg))
    }

    /// The crossing between `lo` (value sign `lo_up`) and `hi`.
    fn crossing(&self, mut lo: f64, mut hi: f64, lo_up: bool) -> Result<f64, Error> {
        while hi - lo > TOL {
            let mid = 0.5 * (lo + hi);
            let up = self.f(mid)?.0 >= 0.0;
            if up == lo_up {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        Ok(0.5 * (lo + hi))
    }

    /// Highest elevation in [a, b], by golden-section search.
    fn peak(&self, mut a: f64, mut b: f64) -> Result<(f64, f64), Error> {
        let g = 0.618_033_988_749_894_8;
        let mut c = b - g * (b - a);
        let mut d = a + g * (b - a);
        let mut fc = self.f(c)?.0;
        let mut fd = self.f(d)?.0;
        while b - a > TOL {
            if fc > fd {
                b = d;
                d = c;
                fd = fc;
                c = b - g * (b - a);
                fc = self.f(c)?.0;
            } else {
                a = c;
                c = d;
                fc = fd;
                d = a + g * (b - a);
                fd = self.f(d)?.0;
            }
        }
        let t = 0.5 * (a + b);
        Ok((t, self.f(t)?.0))
    }

    /// `best` is the highest coarse sample in the pass: the peak is looked
    /// for within one step of it, so a long low pass whose elevation is
    /// not a single smooth hump still gets its highest point.
    fn finish(
        &self,
        aos: f64,
        los: f64,
        best: f64,
        step: f64,
        up_at_start: bool,
        up_at_end: bool,
    ) -> Result<Pass, Error> {
        let (mut tca, mut top) = self.peak((best - step).max(aos), (best + step).min(los))?;
        // A pass cut by the window can peak right at its edge, which the
        // golden-section search only approaches.
        for (t, cut) in [(aos, up_at_start), (los, up_at_end)] {
            if cut {
                let v = self.f(t)?.0;
                if v > top {
                    (tca, top) = (t, v);
                }
            }
        }
        Ok(Pass {
            aos,
            tca,
            los,
            max_el_deg: top + self.min_el,
            aos_az_deg: self.f(aos)?.1,
            tca_az_deg: self.f(tca)?.1,
            los_az_deg: self.f(los)?.1,
            up_at_start,
            up_at_end,
        })
    }
}

/// Find the passes between `start` and `end` (days since 1970) above
/// `min_el_deg`, in time order, writing at most `out.len()`.
pub fn find_passes(
    sat: &Sgp4,
    obs: &Observer,
    start: f64,
    end: f64,
    min_el_deg: f64,
    out: &mut [Pass],
) -> Search {
    let ctx = Ctx {
        sat,
        obs,
        min_el: min_el_deg,
    };
    let mut found = 0;
    let stopped = search(&ctx, start, end, out, &mut found).err();
    Search { found, stopped }
}

fn search(
    ctx: &Ctx,
    start: f64,
    end: f64,
    out: &mut [Pass],
    found: &mut usize,
) -> Result<(), Error> {
    if end <= start || out.is_empty() {
        return Ok(());
    }
    let step = STEP_S * SEC;
    let mut push = |p: Pass, found: &mut usize| -> bool {
        if *found < out.len() {
            out[*found] = p;
            *found += 1;
        }
        *found < out.len()
    };

    let mut t0 = start;
    let mut f0 = ctx.f(t0)?.0;
    let mut prev: Option<(f64, f64)> = None; // the sample before t0
    let mut aos: Option<(f64, bool)> = if f0 >= 0.0 { Some((start, true)) } else { None };
    // Highest sample of the pass in progress: (time, value).
    let mut best = (start, f0);
    while t0 < end {
        let t1 = (t0 + step).min(end);
        let f1 = ctx.f(t1)?.0;
        match aos {
            None if f1 >= 0.0 => {
                aos = Some((ctx.crossing(t0, t1, false)?, false));
                best = (t1, f1);
            }
            None => {
                // A short pass hidden between samples: t0 a local peak
                // below the minimum but close to it.
                if let Some((tp, fp)) = prev {
                    if fp < f0 && f0 >= f1 && f0 > -PEAK_MARGIN_DEG {
                        let (tm, top) = ctx.peak(tp, t1)?;
                        if top >= 0.0 {
                            let a = ctx.crossing(tp, tm, false)?;
                            let l = ctx.crossing(tm, t1, true)?;
                            if !push(ctx.finish(a, l, tm, step, false, false)?, found) {
                                return Ok(());
                            }
                        }
                    }
                }
            }
            Some((a, up_start)) if f1 < 0.0 => {
                let l = ctx.crossing(t0, t1, true)?;
                aos = None;
                if !push(ctx.finish(a, l, best.0, step, up_start, false)?, found) {
                    return Ok(());
                }
            }
            Some(_) => {
                if f1 > best.1 {
                    best = (t1, f1);
                }
            }
        }
        prev = Some((t0, f0));
        t0 = t1;
        f0 = f1;
    }
    if let Some((a, up_start)) = aos {
        push(ctx.finish(a, end, best.0, step, up_start, true)?, found);
    }
    Ok(())
}

/// One point of a sky-plot track.
#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct TrackPoint {
    pub t: f64,
    pub az_deg: f64,
    pub el_deg: f64,
}

/// Points from `from` to `to` every `step_s` seconds (the last one at
/// `to`), at most `out.len()`. Returns how many were written.
pub fn track(
    sat: &Sgp4,
    obs: &Observer,
    from: f64,
    to: f64,
    step_s: f64,
    out: &mut [TrackPoint],
) -> Result<usize, Error> {
    if step_s <= 0.0 || to < from {
        return Ok(0);
    }
    let step = step_s * SEC;
    let mut n = 0;
    let mut i = 0u32;
    while n < out.len() {
        let mut t = from + f64::from(i) * step;
        let last = t >= to;
        if last {
            t = to;
        }
        let l = obs.look(sat, t)?;
        out[n] = TrackPoint {
            t,
            az_deg: l.az_deg,
            el_deg: l.el_deg,
        };
        n += 1;
        i += 1;
        if last {
            break;
        }
    }
    Ok(n)
}

/// Polar sky-plot position: the zenith in the centre, the horizon at
/// `radius`, north up and east to the right (as seen looking up from
/// below a map: the usual satellite-tracker view). Returns (x, y) from
/// the centre, y down as on a screen. Below the horizon is clamped to
/// the rim.
pub fn sky_xy(az_deg: f64, el_deg: f64, radius: f64) -> (f64, f64) {
    let el = el_deg.clamp(0.0, 90.0);
    let r = radius * (90.0 - el) / 90.0;
    let a = az_deg * core::f64::consts::PI / 180.0;
    (r * libm::sin(a), -r * libm::cos(a))
}
