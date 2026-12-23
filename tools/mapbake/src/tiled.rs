//! Version 2 (tiled) map files: the area cut into tiles at up to four zoom
//! levels, simpler lines and fewer kinds at the coarser ones, an index and a
//! CRC-32 per tile (docs/MAP_FORMAT.md). The records inside a tile are
//! version 1's, so the reader shares its record code.
//!
//! Lines are simplified once per level (Douglas-Peucker, our own code, in
//! grid units), then cut at tile edges. The cut point is computed with the
//! same arithmetic from both sides of an edge, so neighbouring tiles meet
//! exactly.

use crate::{ascii_label, clip_param, put_record, put_varint, zigzag, Area, BakeError, Osm};
use mapfile::tiles::{
    self, Level, ENTRY_LEN, HEADER2_CRC_AT, HEADER2_LEN, MAX_CREDIT, MAX_LEVELS, MAX_SHIFT,
    MIN_SHIFT, VERSION_TILED,
};
use mapfile::{crc32, Kind, MAGIC, MAX_POINTS, MAX_RECORD, REC_LABEL, REC_LINE};
use std::collections::BTreeMap;

/// One zoom level to bake.
#[derive(Clone, Debug, PartialEq)]
pub struct LevelSpec {
    /// Used from this many metres per pixel up (the first level: 0).
    pub min_m_per_px: u32,
    /// Wanted tile side in metres (rounded to a power of two in grid units,
    /// 256..65536 units).
    pub tile_m: f64,
    /// Line kinds kept (bit n = kind n).
    pub kinds: u8,
    /// Label kinds kept (bit n = kind n).
    pub labels: u8,
    /// Simplification tolerance in metres (0: none).
    pub tolerance_m: f64,
}

/// How to bake a tiled file.
#[derive(Clone, Debug, PartialEq)]
pub struct TileOptions {
    pub levels: Vec<LevelSpec>,
    /// Shown with the map; ODbL wants OpenStreetMap credited.
    pub credit: String,
}

const K_MINOR: u8 = 1 << 0;
const K_MAJOR: u8 = 1 << 1;
const K_HWY: u8 = 1 << 2;
const K_WATER: u8 = 1 << 3;
const K_COAST: u8 = 1 << 4;
const L_CITY: u8 = 1 << tiles::LABEL_CITY;
const L_TOWN: u8 = 1 << tiles::LABEL_TOWN;
const L_VILLAGE: u8 = 1 << tiles::LABEL_VILLAGE;
const L_HAMLET: u8 = 1 << tiles::LABEL_HAMLET;

impl Default for TileOptions {
    /// Four levels. The radio's screen is 480 x 272: at level 0 (a street
    /// view, under 16 m a pixel) everything; from 16 m/px no minor roads or
    /// hamlets and half-pixel simplification; from 128 m/px highways, major
    /// roads, coast, towns and cities; from 1024 m/px highways, coast and
    /// cities. Tile sides 2, 8, 64 km and the whole area.
    fn default() -> Self {
        TileOptions {
            levels: vec![
                LevelSpec {
                    min_m_per_px: 0,
                    tile_m: 2_000.0,
                    kinds: K_MINOR | K_MAJOR | K_HWY | K_WATER | K_COAST,
                    labels: L_CITY | L_TOWN | L_VILLAGE | L_HAMLET,
                    tolerance_m: 0.0,
                },
                LevelSpec {
                    min_m_per_px: 16,
                    tile_m: 8_000.0,
                    kinds: K_MAJOR | K_HWY | K_WATER | K_COAST,
                    labels: L_CITY | L_TOWN | L_VILLAGE,
                    tolerance_m: 8.0,
                },
                LevelSpec {
                    min_m_per_px: 128,
                    tile_m: 64_000.0,
                    kinds: K_MAJOR | K_HWY | K_COAST,
                    labels: L_CITY | L_TOWN,
                    tolerance_m: 64.0,
                },
                LevelSpec {
                    min_m_per_px: 1024,
                    tile_m: 1.0e9,
                    kinds: K_HWY | K_COAST,
                    labels: L_CITY,
                    tolerance_m: 512.0,
                },
            ],
            credit: "(c) OpenStreetMap contributors".to_string(),
        }
    }
}

/// Which kind of line a way is in a tiled file: version 1's kinds plus sea
/// coast.
fn classify2(tags: &[(String, String)]) -> Option<Kind> {
    if tags.iter().any(|(k, v)| k == "natural" && v == "coastline") {
        return Some(Kind::Coastline);
    }
    crate::classify(tags)
}

/// Is this way kept by either version's baker?
pub(crate) fn keeps(tags: &[(String, String)]) -> bool {
    classify2(tags).is_some()
}

/// Metres per microdegree of latitude.
const M_PER_E6: f64 = 0.111_195;

/// Tile shift for a wanted side in metres at this grid step.
fn shift_for(tile_m: f64, step_e6: u32) -> u8 {
    let units = tile_m / (f64::from(step_e6) * M_PER_E6);
    let s = if units.is_finite() && units > 1.0 {
        units.log2().round()
    } else {
        0.0
    };
    s.clamp(f64::from(MIN_SHIFT), f64::from(MAX_SHIFT)) as u8
}

/// Douglas-Peucker: the points to keep (first and last always).
fn simplify(pts: &[(f64, f64)], tol: f64) -> Vec<(f64, f64)> {
    if tol <= 0.0 || pts.len() < 3 {
        return pts.to_vec();
    }
    let mut keep = vec![false; pts.len()];
    keep[0] = true;
    keep[pts.len() - 1] = true;
    let mut stack = vec![(0usize, pts.len() - 1)];
    while let Some((a, b)) = stack.pop() {
        if b <= a + 1 {
            continue;
        }
        let (p, q) = (pts[a], pts[b]);
        let (dx, dy) = (q.0 - p.0, q.1 - p.1);
        let len = (dx * dx + dy * dy).sqrt();
        let mut best = (0.0f64, a);
        for (i, r) in pts.iter().enumerate().take(b).skip(a + 1) {
            let d = if len == 0.0 {
                ((r.0 - p.0).powi(2) + (r.1 - p.1).powi(2)).sqrt()
            } else {
                ((r.0 - p.0) * dy - (r.1 - p.1) * dx).abs() / len
            };
            if d > best.0 {
                best = (d, i);
            }
        }
        if best.0 > tol {
            keep[best.1] = true;
            stack.push((a, best.1));
            stack.push((best.1, b));
        }
    }
    pts.iter()
        .zip(keep)
        .filter(|(_, k)| *k)
        .map(|(p, _)| *p)
        .collect()
}

/// The point `t` of the way from `a` to `b`; exactly `a` and `b` at the
/// ends, so a run is not broken by rounding where two segments meet.
fn lerp(a: (f64, f64), b: (f64, f64), t: f64) -> (f64, f64) {
    if t <= 0.0 {
        a
    } else if t >= 1.0 {
        b
    } else {
        (a.0 + (b.0 - a.0) * t, a.1 + (b.1 - a.1) * t)
    }
}

/// Line records for a run of grid points, cut so each record holds at most
/// `MAX_POINTS` points and `MAX_RECORD` bytes; pieces share end points.
fn put_line2(out: &mut Vec<u8>, kind: Kind, pts: &[(i64, i64)]) {
    let mut start = 0;
    while start + 1 < pts.len() {
        let mut body = vec![kind.code(), 0, 0];
        put_varint(&mut body, pts[start].0 as u32);
        put_varint(&mut body, pts[start].1 as u32);
        let mut n = 1usize;
        let mut end = start;
        while end + 1 < pts.len() && n < MAX_POINTS {
            let (a, b) = (pts[end], pts[end + 1]);
            let mut d = Vec::with_capacity(10);
            put_varint(&mut d, zigzag(b.0 - a.0));
            put_varint(&mut d, zigzag(b.1 - a.1));
            if body.len() + d.len() > MAX_RECORD {
                break;
            }
            body.extend_from_slice(&d);
            n += 1;
            end += 1;
        }
        // Two points always fit (at most 3 + 4 x 5 bytes).
        let count = (n as u16).to_le_bytes();
        body[1] = count[0];
        body[2] = count[1];
        put_record(out, REC_LINE, &body);
        start = end;
    }
}

/// The pieces of one level: tile index -> records.
struct LevelOut {
    tiles: BTreeMap<u32, Vec<u8>>,
}

/// Make a version 2 file.
pub fn bake_tiled(
    osm: &Osm,
    area: Area,
    step_e6: Option<u32>,
    opts: &TileOptions,
) -> Result<Vec<u8>, BakeError> {
    if area.min_lat_e6 >= area.max_lat_e6
        || area.min_lon_e6 >= area.max_lon_e6
        || area.min_lat_e6 < -90_000_000
        || area.max_lat_e6 > 90_000_000
        || area.min_lon_e6 < -180_000_000
        || area.max_lon_e6 > 180_000_000
    {
        return Err(BakeError::BadArea);
    }
    let credit = opts.credit.as_bytes();
    if opts.levels.is_empty()
        || opts.levels.len() > MAX_LEVELS
        || credit.is_empty()
        || credit.len() > MAX_CREDIT
        || credit.iter().any(|b| !(0x20..0x7F).contains(b))
    {
        return Err(BakeError::BadOptions);
    }
    let span = (area.max_lat_e6 - area.min_lat_e6).max(area.max_lon_e6 - area.min_lon_e6) as u32;
    let step = step_e6
        .unwrap_or_else(|| span.div_ceil(65_000).max(10))
        .max(span.div_ceil(65_535))
        .max(1);
    if step > 100_000 {
        return Err(BakeError::BadArea);
    }
    // The levels as the file will state them.
    let mut levels = [Level::default(); MAX_LEVELS];
    let mut last_shift = MIN_SHIFT;
    for (i, spec) in opts.levels.iter().enumerate() {
        if spec.kinds & !tiles::KINDS_MASK != 0
            || spec.labels & !tiles::LABELS_MASK != 0
            || !spec.tolerance_m.is_finite()
            || spec.tolerance_m < 0.0
        {
            return Err(BakeError::BadOptions);
        }
        if (i == 0 && spec.min_m_per_px != 0)
            || (i > 0 && spec.min_m_per_px <= levels[i - 1].min_m_per_px)
        {
            return Err(BakeError::BadOptions);
        }
        let shift = shift_for(spec.tile_m, step).max(last_shift);
        last_shift = shift;
        levels[i] = Level {
            min_m_per_px: spec.min_m_per_px,
            shift,
            kinds: spec.kinds,
            labels: spec.labels,
        };
    }
    let units = |lo: i32, hi: i32| -> u32 {
        ((i64::from(hi) - i64::from(lo) + i64::from(step) - 1) / i64::from(step)).min(65_535) as u32
    };
    let (ux, uy) = (
        units(area.min_lon_e6, area.max_lon_e6),
        units(area.min_lat_e6, area.max_lat_e6),
    );
    // The area in grid units (exact edges, at most 65535).
    let gx_hi =
        ((f64::from(area.max_lon_e6) - f64::from(area.min_lon_e6)) / f64::from(step)).min(65_535.0);
    let gy_hi =
        ((f64::from(area.max_lat_e6) - f64::from(area.min_lat_e6)) / f64::from(step)).min(65_535.0);
    let to_grid = |lat: f64, lon: f64| -> (f64, f64) {
        (
            (lon * 1e6 - f64::from(area.min_lon_e6)) / f64::from(step),
            (lat * 1e6 - f64::from(area.min_lat_e6)) / f64::from(step),
        )
    };
    let q = |v: f64| -> i64 { (v.round() as i64).clamp(0, 65_535) };
    let step_m = f64::from(step) * M_PER_E6;

    // Each kept way, as runs of grid points inside the area.
    let mut runs: Vec<(Kind, Vec<(f64, f64)>)> = Vec::new();
    for way in &osm.ways {
        let Some(kind) = classify2(&way.tags) else {
            continue;
        };
        let pts: Vec<(f64, f64)> = way
            .nodes
            .iter()
            .filter_map(|n| osm.nodes.get(n))
            .map(|&(lat, lon)| to_grid(lat, lon))
            .collect();
        let mut run: Vec<(f64, f64)> = Vec::new();
        for w in pts.windows(2) {
            match clip_param(w[0], w[1], (0.0, 0.0), (gx_hi, gy_hi)) {
                Some((t0, t1)) => {
                    let at = |t: f64| lerp(w[0], w[1], t);
                    let a = at(t0);
                    if run.last() != Some(&a) {
                        if !run.is_empty() {
                            runs.push((kind, std::mem::take(&mut run)));
                        }
                        run.push(a);
                    }
                    run.push(at(t1));
                    if t1 < 1.0 {
                        runs.push((kind, std::mem::take(&mut run)));
                    }
                }
                None => {
                    if !run.is_empty() {
                        runs.push((kind, std::mem::take(&mut run)));
                    }
                }
            }
        }
        if !run.is_empty() {
            runs.push((kind, run));
        }
    }
    runs.retain(|r| r.1.len() >= 2);

    let mut outs: Vec<LevelOut> = Vec::new();
    let mut any = false;
    for (li, spec) in opts.levels.iter().enumerate() {
        let shift = levels[li].shift;
        let size = f64::from(1u32 << shift);
        let (nx, ny) = ((ux >> shift) + 1, (uy >> shift) + 1);
        let mut out = LevelOut {
            tiles: BTreeMap::new(),
        };
        let tol = spec.tolerance_m / step_m;
        for (kind, run) in &runs {
            if spec.kinds & (1 << kind.code()) == 0 {
                continue;
            }
            let simple = simplify(run, tol);
            // Open pieces of this run, by tile.
            let mut open: BTreeMap<u32, Vec<(i64, i64)>> = BTreeMap::new();
            let flush = |open: &mut BTreeMap<u32, Vec<(i64, i64)>>, t: u32, out: &mut LevelOut| {
                if let Some(mut piece) = open.remove(&t) {
                    piece.dedup();
                    if piece.len() >= 2 {
                        put_line2(out.tiles.entry(t).or_default(), *kind, &piece);
                    }
                }
            };
            for w in simple.windows(2) {
                let (a, b) = (w[0], w[1]);
                let tx0 = ((a.0.min(b.0) / size).floor().max(0.0) as u32).min(nx - 1);
                let tx1 = ((a.0.max(b.0) / size).floor().max(0.0) as u32).min(nx - 1);
                let ty0 = ((a.1.min(b.1) / size).floor().max(0.0) as u32).min(ny - 1);
                let ty1 = ((a.1.max(b.1) / size).floor().max(0.0) as u32).min(ny - 1);
                for ty in ty0..=ty1 {
                    for tx in tx0..=tx1 {
                        let t = ty * nx + tx;
                        let lo = (f64::from(tx) * size, f64::from(ty) * size);
                        let hi = (f64::from(tx + 1) * size, f64::from(ty + 1) * size);
                        let Some((t0, t1)) = clip_param(a, b, lo, hi) else {
                            continue;
                        };
                        let (p0, p1) = (lerp(a, b, t0), lerp(a, b, t1));
                        let (g0, g1) = ((q(p0.0), q(p0.1)), (q(p1.0), q(p1.1)));
                        // A piece that does not end where this one starts is finished.
                        if open.get(&t).is_some_and(|p| p.last() != Some(&g0)) {
                            flush(&mut open, t, &mut out);
                        }
                        let piece = open.entry(t).or_default();
                        if piece.is_empty() {
                            piece.push(g0);
                        }
                        piece.push(g1);
                        if t1 < 1.0 {
                            flush(&mut open, t, &mut out);
                        }
                    }
                }
            }
            let keys: Vec<u32> = open.keys().copied().collect();
            for t in keys {
                flush(&mut open, t, &mut out);
            }
        }
        for pl in &osm.places {
            if spec.labels & (1 << pl.class) == 0 {
                continue;
            }
            let (gx, gy) = to_grid(pl.lat, pl.lon);
            if !(0.0..=gx_hi).contains(&gx) || !(0.0..=gy_hi).contains(&gy) {
                continue;
            }
            let text = ascii_label(&pl.name);
            if text.is_empty() {
                continue;
            }
            let (x, y) = (q(gx), q(gy));
            let t = ((y as u32) >> shift).min(ny - 1) * nx + ((x as u32) >> shift).min(nx - 1);
            let mut body = vec![pl.class];
            body.extend_from_slice(&(x as u16).to_le_bytes());
            body.extend_from_slice(&(y as u16).to_le_bytes());
            body.push(text.len() as u8);
            body.extend_from_slice(&text);
            put_record(out.tiles.entry(t).or_default(), REC_LABEL, &body);
        }
        any |= !out.tiles.is_empty();
        outs.push(out);
    }
    if !any {
        return Err(BakeError::Empty);
    }

    // Index and data.
    let mut index = Vec::new();
    let mut data: Vec<u8> = Vec::new();
    for (li, out) in outs.iter().enumerate() {
        let shift = levels[li].shift;
        let n = ((ux >> shift) + 1) * ((uy >> shift) + 1);
        for t in 0..n {
            let off = u32::try_from(data.len()).map_err(|_| BakeError::TooBig)?;
            let tile = out.tiles.get(&t).map_or(&[][..], |v| v.as_slice());
            index.extend_from_slice(&off.to_le_bytes());
            index.extend_from_slice(&crc32(0, tile).to_le_bytes());
            data.extend_from_slice(tile);
        }
        let off = u32::try_from(data.len()).map_err(|_| BakeError::TooBig)?;
        index.extend_from_slice(&off.to_le_bytes());
        index.extend_from_slice(&0u32.to_le_bytes());
    }
    debug_assert_eq!(index.len() % ENTRY_LEN, 0);
    let data_len = u32::try_from(data.len()).map_err(|_| BakeError::TooBig)?;
    u32::try_from(HEADER2_LEN + index.len() + data.len()).map_err(|_| BakeError::TooBig)?;
    let mut h = Vec::with_capacity(HEADER2_LEN);
    h.extend_from_slice(&MAGIC);
    h.push(VERSION_TILED);
    h.push(opts.levels.len() as u8);
    h.push(credit.len() as u8);
    h.push(0);
    for v in [
        area.min_lat_e6,
        area.min_lon_e6,
        area.max_lat_e6,
        area.max_lon_e6,
    ] {
        h.extend_from_slice(&v.to_le_bytes());
    }
    h.extend_from_slice(&step.to_le_bytes());
    h.extend_from_slice(&data_len.to_le_bytes());
    for (i, l) in levels.iter().enumerate() {
        if i < opts.levels.len() {
            h.extend_from_slice(&l.min_m_per_px.to_le_bytes());
            h.extend_from_slice(&[l.shift, l.kinds, l.labels, 0]);
        } else {
            h.extend_from_slice(&[0; 8]);
        }
    }
    let mut c = [0u8; MAX_CREDIT];
    c[..credit.len()].copy_from_slice(credit);
    h.extend_from_slice(&c);
    h.extend_from_slice(&crc32(0, &index).to_le_bytes());
    debug_assert_eq!(h.len(), HEADER2_CRC_AT);
    let hc = crc32(0, &h);
    h.extend_from_slice(&hc.to_le_bytes());
    h.extend_from_slice(&index);
    h.extend_from_slice(&data);
    Ok(h)
}

/// The sizes of every tile of a version 2 file, level by level (for the
/// summary and the measurements).
pub fn tile_sizes(file: &[u8]) -> Result<Vec<Vec<u32>>, mapfile::Error> {
    let map = mapfile::open_map(&mut mapfile::SliceSource(file))?;
    let mut out = Vec::new();
    let mut at = HEADER2_LEN;
    for l in 0..usize::from(map.nlevels) {
        let (nx, ny) = map.tiles(l);
        let n = (nx * ny) as usize;
        let off = |i: usize| -> u32 {
            let p = at + i * ENTRY_LEN;
            file.get(p..p + 4)
                .map_or(0, |b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
        };
        out.push((0..n).map(|i| off(i + 1).saturating_sub(off(i))).collect());
        at += (n + 1) * ENTRY_LEN;
    }
    Ok(out)
}

/// A few lines about a version 2 file: per level, its tiles and their sizes.
pub fn summary(file: &[u8]) -> Result<String, mapfile::Error> {
    let map = mapfile::open_map(&mut mapfile::SliceSource(file))?;
    let sizes = tile_sizes(file)?;
    let mut s = format!(
        "index {} bytes, tile data {} bytes, grid step {} microdegrees\n",
        map.index_len, map.data_len, map.info.step_e6
    );
    for (l, v) in sizes.iter().enumerate() {
        let (nx, ny) = map.tiles(l);
        let mut used: Vec<u32> = v.iter().copied().filter(|&b| b > 0).collect();
        used.sort_unstable();
        let median = used.get(used.len() / 2).copied().unwrap_or(0);
        let max = used.last().copied().unwrap_or(0);
        let lv = map.levels[l];
        let side_m = f64::from(1u32 << lv.shift) * f64::from(map.info.step_e6) * M_PER_E6;
        s += &format!(
            "level {l}: from {} m/px, tile {:.1} km, {nx} x {ny} tiles, {} with data, median {median} B, max {max} B, total {} B\n",
            lv.min_m_per_px,
            side_m / 1000.0,
            used.len(),
            used.iter().map(|&b| u64::from(b)).sum::<u64>()
        );
    }
    Ok(s)
}
