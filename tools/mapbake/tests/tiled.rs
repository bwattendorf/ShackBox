//! Version 2 (tiled) files: the baker and the reader against each other, the
//! projection, the format description (an independent decoder below), and
//! damaged files. All data is made up (tests/ocean.osm, open water at 30 N
//! 40 W; tests/fixture.osm).

use aprs::map::View;
use mapbake::{bake, bake_tiled, tiled::tile_sizes, Area, BakeError, LevelSpec, Osm, TileOptions};
use mapfile::tiles::{self, Map, Stats, TileReader, HEADER2_LEN, MIN_WORK};
use mapfile::{crc32, open, open_map, Drawer, Error, Item, Kind, SliceSource, Source};

const OCEAN: &str = include_str!("ocean.osm");
const FIXTURE: &str = include_str!("fixture.osm");

fn area() -> Area {
    Area {
        min_lat_e6: 30_000_000,
        min_lon_e6: -40_060_000,
        max_lat_e6: 30_060_000,
        max_lon_e6: -40_000_000,
    }
}

fn ocean() -> Osm {
    Osm::parse(OCEAN)
}

fn tiled() -> Vec<u8> {
    bake_tiled(&ocean(), area(), Some(10), &TileOptions::default()).unwrap()
}

fn map(f: &[u8]) -> Map {
    open_map(&mut SliceSource(f)).unwrap()
}

#[derive(Debug, Clone, PartialEq)]
enum Got {
    Seg(Kind, i16, i16, i16, i16),
    Label(u8, i16, i16, Vec<u8>),
}

fn draw_with(f: &[u8], view: &View, work: usize) -> (Vec<Got>, Stats) {
    let m = map(f);
    let mut buf = vec![0u8; work];
    let mut r = TileReader::new(&mut buf).unwrap();
    let mut got = Vec::new();
    let st = r
        .draw(&mut SliceSource(f), &m, view, |it| match it {
            Item::Segment {
                kind,
                x0,
                y0,
                x1,
                y1,
            } => got.push(Got::Seg(kind, x0, y0, x1, y1)),
            Item::Label { kind, x, y, text } => got.push(Got::Label(kind, x, y, text.to_vec())),
        })
        .unwrap();
    (got, st)
}

fn draw(f: &[u8], view: &View) -> Vec<Got> {
    draw_with(f, view, 4096).0
}

fn whole(m_per_px: u32) -> View {
    View::new(30_030_000, -40_030_000, m_per_px, 480, 272).unwrap()
}

// ---- an independent decoder of the format description ----------------------

/// A decoded line: kind and grid points; a label: kind, x, y, text.
type Line = (u8, Vec<(i64, i64)>);
type Label = (u8, u16, u16, Vec<u8>);

struct Decoded {
    /// Per level, per tile: the lines (kind, grid points) and labels (kind, x, y, text).
    lines: Vec<Vec<Vec<Line>>>,
    labels: Vec<Vec<Vec<Label>>>,
    shifts: Vec<u8>,
    nx: Vec<u32>,
}

fn u32le(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes(b[at..at + 4].try_into().unwrap())
}

fn decode(f: &[u8]) -> Decoded {
    assert_eq!(&f[0..4], b"O7MP");
    assert_eq!(f[4], 2);
    let nlev = usize::from(f[5]);
    let step = i64::from(u32le(f, 24));
    let span = |lo: usize, hi: usize| {
        ((i64::from(u32le(f, hi) as i32) - i64::from(u32le(f, lo) as i32) + step - 1) / step)
            .min(65_535) as u32
    };
    let (ux, uy) = (span(12, 20), span(8, 16));
    let data_len = u32le(f, 28) as usize;
    assert_eq!(crc32(0, &f[..132]), u32le(f, 132), "header CRC");
    let mut at = HEADER2_LEN;
    let mut idx = Vec::new();
    let mut d = Decoded {
        lines: vec![],
        labels: vec![],
        shifts: vec![],
        nx: vec![],
    };
    for l in 0..nlev {
        let shift = f[32 + l * 8 + 4];
        let (nx, ny) = ((ux >> shift) + 1, (uy >> shift) + 1);
        let n = (nx * ny) as usize;
        idx.push((at, n));
        at += (n + 1) * 8;
        d.shifts.push(shift);
        d.nx.push(nx);
    }
    assert_eq!(crc32(0, &f[HEADER2_LEN..at]), u32le(f, 128), "index CRC");
    let data = &f[at..];
    assert_eq!(data.len(), data_len);
    for (iat, n) in idx {
        let mut lv_lines = Vec::new();
        let mut lv_labels = Vec::new();
        for t in 0..n {
            let (a, b) = (
                u32le(f, iat + t * 8) as usize,
                u32le(f, iat + t * 8 + 8) as usize,
            );
            let tile = &data[a..b];
            assert_eq!(crc32(0, tile), u32le(f, iat + t * 8 + 4));
            let (mut ls, mut lb) = (Vec::new(), Vec::new());
            let mut p = 0;
            while p < tile.len() {
                let (ty, len) = (
                    tile[p],
                    usize::from(u16::from_le_bytes([tile[p + 1], tile[p + 2]])),
                );
                let r = &tile[p + 3..p + 3 + len];
                assert!(len <= 1024);
                if ty == 1 {
                    let n = usize::from(u16::from_le_bytes([r[1], r[2]]));
                    let mut q = 3;
                    let mut var = || {
                        let mut v = 0u64;
                        let mut s = 0;
                        loop {
                            let b = r[q];
                            q += 1;
                            v |= u64::from(b & 0x7F) << s;
                            s += 7;
                            if b & 0x80 == 0 {
                                return v as i64;
                            }
                        }
                    };
                    let mut pts = vec![(var(), var())];
                    for _ in 1..n {
                        let (a, b) = (var(), var());
                        let z = |v: i64| (v >> 1) ^ -(v & 1);
                        let last = *pts.last().unwrap();
                        pts.push((last.0 + z(a), last.1 + z(b)));
                    }
                    assert_eq!(q, r.len());
                    ls.push((r[0], pts));
                } else if ty == 2 {
                    let tl = usize::from(r[5]);
                    lb.push((
                        r[0],
                        u16::from_le_bytes([r[1], r[2]]),
                        u16::from_le_bytes([r[3], r[4]]),
                        r[6..6 + tl].to_vec(),
                    ));
                }
                p += 3 + len;
            }
            lv_lines.push(ls);
            lv_labels.push(lb);
        }
        d.lines.push(lv_lines);
        d.labels.push(lv_labels);
    }
    d
}

// ---- the file, as the description says --------------------------------------

#[test]
fn the_baker_still_makes_the_golden_file() {
    // tests/ocean-tiles.o7m pins the format (the C test reads it too):
    // `mapbake --tiles tests/ocean.osm tests/ocean-tiles.o7m --bbox 30.0 -40.06 30.06 -40.0 10`
    assert_eq!(tiled(), include_bytes!("ocean-tiles.o7m").to_vec());
}

#[test]
fn every_point_is_inside_its_tile_and_lines_meet_at_tile_edges() {
    let f = tiled();
    let d = decode(&f);
    let mut cuts = 0;
    for (l, tiles) in d.lines.iter().enumerate() {
        let s = d.shifts[l];
        for (t, lines) in tiles.iter().enumerate() {
            let (tx, ty) = (t as i64 % i64::from(d.nx[l]), t as i64 / i64::from(d.nx[l]));
            let (x0, y0) = (tx << s, ty << s);
            for (_, pts) in lines {
                assert!(pts.len() >= 2);
                for &(x, y) in pts {
                    assert!(
                        (x0..=x0 + (1 << s)).contains(&x) && (y0..=y0 + (1 << s)).contains(&y),
                        "level {l} tile {t}: {x},{y}"
                    );
                }
                // An end on a tile edge (not the area's edge) is matched
                // exactly by an end of a piece in the neighbouring tile.
                for &(x, y) in [pts[0], *pts.last().unwrap()].iter() {
                    let on_edge = (x == x0 || x == x0 + (1 << s)) && x > 0 && x < 6000
                        || (y == y0 || y == y0 + (1 << s)) && y > 0 && y < 6000;
                    if !on_edge {
                        continue;
                    }
                    let elsewhere = tiles
                        .iter()
                        .enumerate()
                        .filter(|(u, _)| *u != t)
                        .flat_map(|(_, ls)| ls.iter())
                        .any(|(_, q)| q[0] == (x, y) || *q.last().unwrap() == (x, y));
                    assert!(
                        elsewhere,
                        "level {l} tile {t}: cut end {x},{y} has no partner"
                    );
                    cuts += 1;
                }
            }
        }
    }
    assert!(cuts > 10, "the fixture should cross tile edges ({cuts})");
}

#[test]
fn coarser_levels_hold_fewer_points_fewer_kinds_and_fewer_labels() {
    let d = decode(&tiled());
    let points: Vec<usize> = d
        .lines
        .iter()
        .map(|t| t.iter().flatten().map(|(_, p)| p.len()).sum())
        .collect();
    for w in points.windows(2) {
        assert!(w[1] < w[0], "points per level {points:?}");
    }
    // The same kind (the winding primary road) has fewer points at each
    // coarser level: simplified, not only filtered.
    let major: Vec<usize> = d
        .lines
        .iter()
        .map(|t| {
            t.iter()
                .flatten()
                .filter(|(k, _)| *k == 1)
                .map(|(_, p)| p.len())
                .sum()
        })
        .collect();
    assert!(
        major[1] * 2 < major[0] && major[2] < major[1],
        "major-road points per level {major:?}"
    );
    let kinds = |l: usize| -> Vec<u8> {
        let mut k: Vec<u8> = d.lines[l].iter().flatten().map(|(k, _)| *k).collect();
        k.sort_unstable();
        k.dedup();
        k
    };
    assert_eq!(kinds(0), vec![0, 1, 2, 3, 4]);
    assert_eq!(kinds(1), vec![1, 2, 3, 4]);
    assert_eq!(kinds(2), vec![1, 2, 4]);
    assert_eq!(kinds(3), vec![2, 4]);
    let labels = |l: usize| -> Vec<(u8, Vec<u8>)> {
        let mut v: Vec<_> = d.labels[l]
            .iter()
            .flatten()
            .map(|(k, _, _, t)| (*k, t.clone()))
            .collect();
        v.sort();
        v
    };
    assert_eq!(
        labels(0),
        vec![
            (2, b"Port Nowhere".to_vec()),
            (3, b"Driftwood".to_vec()),
            (4, b"Gull & Tern".to_vec()),
            (5, b"Isla Ficticia".to_vec())
        ]
    );
    assert_eq!(labels(1).len(), 3);
    assert_eq!(labels(3), vec![(2, b"Port Nowhere".to_vec())]);
}

#[test]
fn simplification_keeps_lines_within_tolerance() {
    // Every level-0 point of the winding primary road lies within the
    // level's tolerance (plus rounding) of its level-1 line.
    let f = tiled();
    let d = decode(&f);
    let m = map(&f);
    let tol_units = TileOptions::default().levels[1].tolerance_m
        / (f64::from(m.info.step_e6) * 0.111_195)
        + 1.0;
    let lines = |l: usize| -> Vec<Vec<(i64, i64)>> {
        d.lines[l]
            .iter()
            .flatten()
            .filter(|(k, _)| *k == 1)
            .map(|(_, p)| p.clone())
            .collect()
    };
    let coarse = lines(1);
    let dist = |p: (i64, i64), a: (i64, i64), b: (i64, i64)| -> f64 {
        let (px, py, ax, ay, bx, by) = (
            p.0 as f64, p.1 as f64, a.0 as f64, a.1 as f64, b.0 as f64, b.1 as f64,
        );
        let (dx, dy) = (bx - ax, by - ay);
        let l2 = dx * dx + dy * dy;
        let t = if l2 == 0.0 {
            0.0
        } else {
            (((px - ax) * dx + (py - ay) * dy) / l2).clamp(0.0, 1.0)
        };
        ((px - ax - t * dx).powi(2) + (py - ay - t * dy).powi(2)).sqrt()
    };
    let mut checked = 0;
    for fine in lines(0) {
        for p in fine {
            let best = coarse
                .iter()
                .flat_map(|c| c.windows(2))
                .map(|w| dist(p, w[0], w[1]))
                .fold(f64::MAX, f64::min);
            assert!(best <= tol_units, "{p:?} is {best} units off");
            checked += 1;
        }
    }
    assert!(checked > 300);
}

// ---- the reader against the projection ---------------------------------------

/// The fixture's ways of a kind, as lat/lon microdegree polylines.
fn source_lines(kind: &str) -> Vec<Vec<(i32, i32)>> {
    let mut nodes = std::collections::HashMap::new();
    for l in OCEAN.lines() {
        if let Some(r) = l.trim().strip_prefix("<node id=\"") {
            let id: u32 = r.split('"').next().unwrap().parse().unwrap();
            let get = |k: &str| -> f64 {
                l.split(&format!(" {k}=\""))
                    .nth(1)
                    .unwrap()
                    .split('"')
                    .next()
                    .unwrap()
                    .parse()
                    .unwrap()
            };
            nodes.insert(
                id,
                (
                    (get("lat") * 1e6).round() as i32,
                    (get("lon") * 1e6).round() as i32,
                ),
            );
        }
    }
    OCEAN
        .lines()
        .filter(|l| l.contains("<way ") && l.contains(kind))
        .map(|l| {
            l.split("<nd ref=\"")
                .skip(1)
                .map(|s| nodes[&s.split('"').next().unwrap().parse::<u32>().unwrap()])
                .collect()
        })
        .collect()
}

#[test]
fn drawn_segments_lie_on_the_projected_source_lines() {
    let f = tiled();
    // A street view (level 0, nothing simplified) and a wider one.
    for view in [
        View::new(30_020_000, -40_040_000, 2, 480, 272).unwrap(),
        View::new(30_030_000, -40_030_000, 14, 480, 272).unwrap(),
    ] {
        let got = draw(&f, &view);
        let src: Vec<Vec<(i64, i64)>> = source_lines("\"highway\"")
            .into_iter()
            .chain(source_lines("\"river\""))
            .chain(source_lines("coastline"))
            .map(|l| {
                l.into_iter()
                    .map(|(a, b)| view.to_screen_unclipped(a, b).unwrap())
                    .collect()
            })
            .collect();
        let near = |x: i16, y: i16| -> f64 {
            let (px, py) = (f64::from(x), f64::from(y));
            src.iter()
                .flat_map(|l| l.windows(2))
                .map(|w| {
                    let (ax, ay, bx, by) =
                        (w[0].0 as f64, w[0].1 as f64, w[1].0 as f64, w[1].1 as f64);
                    let (dx, dy) = (bx - ax, by - ay);
                    let l2 = dx * dx + dy * dy;
                    let t = if l2 == 0.0 {
                        0.0
                    } else {
                        (((px - ax) * dx + (py - ay) * dy) / l2).clamp(0.0, 1.0)
                    };
                    ((px - ax - t * dx).powi(2) + (py - ay - t * dy).powi(2)).sqrt()
                })
                .fold(f64::MAX, f64::min)
        };
        let segs: Vec<_> = got
            .iter()
            .filter_map(|g| {
                if let Got::Seg(_, a, b, c, d) = g {
                    Some((*a, *b, *c, *d))
                } else {
                    None
                }
            })
            .collect();
        assert!(segs.len() > 50);
        for (a, b, c, d) in segs {
            assert!(
                near(a, b) <= 1.5 && near(c, d) <= 1.5,
                "{a},{b} {c},{d} off the source at {} m/px",
                view.m_per_px
            );
            assert!(
                (0..480).contains(&a)
                    && (0..272).contains(&b)
                    && (0..480).contains(&c)
                    && (0..272).contains(&d)
            );
        }
    }
}

#[test]
fn level_zero_draws_like_a_version_1_file_of_the_same_extract() {
    // Same extract, same grid: the pixels the tiled file paints equal the
    // version 1 file's (coastline aside, which version 1 does not hold),
    // within a pixel where tile cuts round.
    let osm = ocean();
    let v1 = bake(&osm, area(), Some(10)).unwrap();
    let v2 = tiled();
    let view = View::new(30_025_000, -40_035_000, 3, 480, 272).unwrap();
    let raster = |items: &[Got]| -> std::collections::HashSet<(i32, i32)> {
        let mut s = std::collections::HashSet::new();
        for g in items {
            if let Got::Seg(k, x0, y0, x1, y1) = *g {
                if k == Kind::Coastline {
                    continue;
                }
                let n = (x1 - x0).abs().max((y1 - y0).abs()).max(1);
                for i in 0..=n {
                    s.insert((
                        i32::from(x0) + i32::from(x1 - x0) * i32::from(i) / i32::from(n),
                        i32::from(y0) + i32::from(y1 - y0) * i32::from(i) / i32::from(n),
                    ));
                }
            }
        }
        s
    };
    let a = raster(&draw(&v1, &view));
    let b = raster(&draw(&v2, &view));
    assert!(a.len() > 2000);
    let within = |p: &(i32, i32), s: &std::collections::HashSet<(i32, i32)>| {
        (-1..=1).any(|dx| (-1..=1).any(|dy| s.contains(&(p.0 + dx, p.1 + dy))))
    };
    assert!(a.iter().all(|p| within(p, &b)));
    assert!(b.iter().all(|p| within(p, &a)));
    // And the same labels.
    let labels = |v: Vec<Got>| -> Vec<Vec<u8>> {
        let mut l: Vec<_> = v
            .into_iter()
            .filter_map(|g| {
                if let Got::Label(_, _, _, t) = g {
                    Some(t)
                } else {
                    None
                }
            })
            .collect();
        l.sort();
        l
    };
    assert_eq!(labels(draw(&v1, &view)), labels(draw(&v2, &view)));
}

#[test]
fn the_level_follows_the_scale_and_only_the_window_s_tiles_are_read() {
    let f = tiled();
    let m = map(&f);
    let total: u32 = tile_sizes(&f).unwrap()[0]
        .iter()
        .filter(|&&b| b > 0)
        .count() as u32;
    assert!(total >= 6, "level 0 should have several tiles ({total})");
    for (mpp, level) in [
        (1, 0),
        (15, 0),
        (16, 1),
        (127, 1),
        (128, 2),
        (1024, 3),
        (100_000, 3),
    ] {
        assert_eq!(m.level_for(mpp), level);
        let (_, st) = draw_with(&f, &whole(mpp), 4096);
        assert_eq!(usize::from(st.level), level, "{mpp} m/px");
    }
    // A street view in one corner reads one or two tiles, not the level.
    let (_, st) = draw_with(
        &f,
        &View::new(30_002_000, -40_058_000, 1, 480, 272).unwrap(),
        4096,
    );
    assert!(st.tiles <= 2 && st.tiles < total, "{st:?}");
    // The whole area at street scale reads every tile with data.
    let (_, st) = draw_with(&f, &whole(12), 4096);
    assert_eq!(st.tiles, total);
}

#[test]
fn a_bigger_lent_buffer_draws_the_same_with_fewer_reads() {
    let f = tiled();
    let view = whole(12);
    let (a, sa) = draw_with(&f, &view, MIN_WORK);
    let (b, sb) = draw_with(&f, &view, 64 * 1024);
    assert_eq!(a, b);
    assert!(sb.reads < sa.reads, "{} vs {}", sb.reads, sa.reads);
    let mut small = vec![0u8; MIN_WORK - 1];
    assert!(TileReader::new(&mut small).is_none());
}

#[test]
fn credit_levels_and_header_come_back() {
    let f = tiled();
    let m = map(&f);
    assert_eq!(m.version, 2);
    assert_eq!(m.credit(), b"(c) OpenStreetMap contributors");
    assert_eq!(m.nlevels, 4);
    assert_eq!(m.levels[0].min_m_per_px, 0);
    assert!(m.levels.windows(2).all(|w| w[1].shift >= w[0].shift));
    assert_eq!(
        (m.info.min_lat_e6, m.info.max_lon_e6, m.info.step_e6),
        (30_000_000, -40_000_000, 10)
    );
    let opts = TileOptions {
        credit: "Map data (c) OpenStreetMap contributors, ODbL".into(),
        ..TileOptions::default()
    };
    let g = bake_tiled(&ocean(), area(), Some(10), &opts).unwrap();
    assert_eq!(map(&g).credit(), opts.credit.as_bytes());
}

#[test]
fn bad_options_are_refused() {
    let o = ocean();
    let mk = |f: &dyn Fn(&mut TileOptions)| {
        let mut t = TileOptions::default();
        f(&mut t);
        bake_tiled(&o, area(), Some(10), &t)
    };
    assert_eq!(mk(&|t| t.credit.clear()), Err(BakeError::BadOptions));
    assert_eq!(
        mk(&|t| t.credit = "x".repeat(65)),
        Err(BakeError::BadOptions)
    );
    assert_eq!(
        mk(&|t| t.credit = "caf\u{e9}".into()),
        Err(BakeError::BadOptions)
    );
    assert_eq!(mk(&|t| t.levels.clear()), Err(BakeError::BadOptions));
    assert_eq!(
        mk(&|t| t.levels.push(LevelSpec {
            min_m_per_px: 9000,
            ..t.levels[0].clone()
        })),
        Err(BakeError::BadOptions)
    );
    assert_eq!(
        mk(&|t| t.levels[0].min_m_per_px = 1),
        Err(BakeError::BadOptions)
    );
    assert_eq!(
        mk(&|t| t.levels[2].min_m_per_px = 16),
        Err(BakeError::BadOptions)
    );
    assert_eq!(
        mk(&|t| t.levels[1].kinds = 0x20),
        Err(BakeError::BadOptions)
    );
    assert_eq!(
        mk(&|t| t.levels[1].tolerance_m = f64::NAN),
        Err(BakeError::BadOptions)
    );
    // One level is fine.
    assert!(mk(&|t| t.levels.truncate(1)).is_ok());
    let empty = Area {
        min_lat_e6: 10_000_000,
        min_lon_e6: 10_000_000,
        max_lat_e6: 10_010_000,
        max_lon_e6: 10_010_000,
    };
    assert_eq!(
        bake_tiled(&o, empty, None, &TileOptions::default()),
        Err(BakeError::Empty)
    );
    let bad = Area {
        max_lat_e6: 29_000_000,
        ..area()
    };
    assert_eq!(
        bake_tiled(&o, bad, None, &TileOptions::default()),
        Err(BakeError::BadArea)
    );
}

// ---- damaged files -----------------------------------------------------------

fn check_all(f: &[u8]) -> Result<(), Error> {
    let m = open_map(&mut SliceSource(f))?;
    let mut buf = vec![0u8; MIN_WORK];
    let mut r = TileReader::new(&mut buf).unwrap();
    r.verify(&mut SliceSource(f), &m)?;
    Ok(())
}

#[test]
fn the_good_file_verifies() {
    let f = tiled();
    check_all(&f).unwrap();
    let m = map(&f);
    let mut buf = vec![0u8; MIN_WORK];
    let st = TileReader::new(&mut buf)
        .unwrap()
        .verify(&mut SliceSource(&f), &m)
        .unwrap();
    assert_eq!(st.bytes, m.data_len);
}

#[test]
fn every_flipped_byte_is_refused() {
    let f = tiled();
    for i in 0..f.len() {
        for bit in [0x01u8, 0x80] {
            let mut g = f.clone();
            g[i] ^= bit;
            assert!(check_all(&g).is_err(), "byte {i} ^ {bit:#x} accepted");
        }
    }
}

#[test]
fn damage_to_the_header_or_index_is_refused_by_open_alone() {
    // Opening reads only the header and index, and checks both.
    let f = tiled();
    let m = map(&f);
    let data_at = f.len() - m.data_len as usize;
    for i in 0..data_at {
        let mut g = f.clone();
        g[i] ^= 0x04;
        let e = open_map(&mut SliceSource(&g));
        assert!(
            matches!(
                e,
                Err(Error::Crc | Error::Header | Error::Version | Error::Magic | Error::Short)
            ),
            "byte {i}: {e:?}"
        );
    }
}

#[test]
fn every_flipped_byte_inside_a_tile_is_refused_when_drawn() {
    // Without the full verify: drawing the area at level 0 reads every
    // level-0 tile and must refuse each damaged one with a CRC error.
    let f = tiled();
    let m = map(&f);
    let data_at = f.len() - m.data_len as usize;
    let l0: u32 = tile_sizes(&f).unwrap()[0].iter().sum();
    let mut buf = vec![0u8; 4096];
    for i in data_at..data_at + l0 as usize {
        let mut g = f.clone();
        g[i] ^= 0x10;
        let mut r = TileReader::new(&mut buf).unwrap();
        assert_eq!(
            r.draw(&mut SliceSource(&g), &m, &whole(12), |_| {}),
            Err(Error::Crc),
            "byte {i}"
        );
    }
}

#[test]
fn every_truncation_and_an_extra_byte_are_refused() {
    let f = tiled();
    for n in 0..f.len() {
        assert!(open_map(&mut SliceSource(&f[..n])).is_err(), "cut at {n}");
    }
    let mut g = f.clone();
    g.push(0);
    assert_eq!(open_map(&mut SliceSource(&g)), Err(Error::Header));
}

/// Rewrite every CRC so a damaged file passes the checksums and reaches
/// the structure checks.
fn reseal(g: &mut [u8]) {
    let nlev = usize::from(g[5]);
    let step = i64::from(u32le(g, 24));
    let span = |lo: usize, hi: usize| {
        ((i64::from(u32le(g, hi) as i32) - i64::from(u32le(g, lo) as i32) + step.max(1) - 1)
            / step.max(1))
        .clamp(0, 65_535) as u32
    };
    let (ux, uy) = (span(12, 20), span(8, 16));
    let mut at = HEADER2_LEN;
    let mut ok = true;
    let mut entries = Vec::new();
    for l in 0..nlev.min(4) {
        let s = u32::from(g[32 + l * 8 + 4]).min(16);
        let n = (((ux >> s) + 1) * ((uy >> s) + 1)) as usize;
        for t in 0..n {
            entries.push(at + t * 8);
        }
        at += (n + 1) * 8;
    }
    if at > g.len() {
        ok = false;
    }
    if ok {
        let data_at = at;
        for &e in &entries {
            let (a, b) = (u32le(g, e) as usize, u32le(g, e + 8) as usize);
            if a <= b && data_at + b <= g.len() {
                let c = crc32(0, &g[data_at + a..data_at + b]);
                g[e + 4..e + 8].copy_from_slice(&c.to_le_bytes());
            }
        }
        let ic = crc32(0, &g[HEADER2_LEN..at]);
        g[128..132].copy_from_slice(&ic.to_le_bytes());
    }
    let hc = crc32(0, &g[..132]);
    g[132..136].copy_from_slice(&hc.to_le_bytes());
}

#[test]
fn random_damage_under_good_checksums_never_panics() {
    let f = tiled();
    let m = map(&f);
    let data_at = f.len() - m.data_len as usize;
    let mut seed = 0x2545_F491_4F6C_DD1Du64;
    let mut rnd = |n: usize| {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        (seed % n as u64) as usize
    };
    let views = [
        whole(1),
        whole(12),
        whole(16),
        whole(200),
        whole(5000),
        View::new(30_010_000, -40_050_000, 3, 480, 272).unwrap(),
    ];
    let (mut refused, mut accepted) = (0, 0);
    for round in 0..6000 {
        let mut g = f.clone();
        let k = 1 + rnd(4);
        for _ in 0..k {
            let i = match round % 3 {
                0 => rnd(HEADER2_LEN),
                1 => HEADER2_LEN + rnd(data_at - HEADER2_LEN),
                _ => data_at + rnd(f.len() - data_at),
            };
            g[i] = rnd(256) as u8;
        }
        reseal(&mut g);
        match open_map(&mut SliceSource(&g)) {
            Err(_) => refused += 1,
            Ok(mm) => {
                let mut buf = vec![0u8; MIN_WORK + rnd(3000)];
                let mut r = TileReader::new(&mut buf).unwrap();
                let v = r.verify(&mut SliceSource(&g), &mm);
                for view in &views {
                    let _ = r.draw(&mut SliceSource(&g), &mm, view, |_| {});
                }
                if v.is_ok() {
                    accepted += 1;
                } else {
                    refused += 1;
                }
            }
        }
    }
    assert!(
        refused > 1000 && accepted > 100,
        "refused {refused}, accepted {accepted}"
    );
}

#[test]
fn a_source_that_fails_part_way_is_an_error() {
    struct Flaky<'a>(&'a [u8], u32);
    impl Source for Flaky<'_> {
        fn len(&self) -> u32 {
            self.0.len() as u32
        }
        fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
            if self.1 == 0 {
                return 0;
            }
            self.1 -= 1;
            SliceSource(self.0).read(offset, buf)
        }
    }
    let f = tiled();
    let m = map(&f);
    for budget in 0..40 {
        let mut buf = vec![0u8; MIN_WORK];
        let mut r = TileReader::new(&mut buf).unwrap();
        let mut src = Flaky(&f, budget);
        if let Err(e) = r.draw(&mut src, &m, &whole(12), |_| {}) {
            assert_eq!(e, Error::Short);
        }
        let _ = open_map(&mut Flaky(&f, budget));
    }
}

// ---- version 1 files through the new reader ----------------------------------

#[test]
fn version_1_files_open_and_draw_as_before() {
    let osm = Osm::parse(FIXTURE);
    let a = Area {
        min_lat_e6: 41_999_000,
        min_lon_e6: -71_001_000,
        max_lat_e6: 42_011_000,
        max_lon_e6: -70_986_000,
    };
    let v1 = bake(&osm, a, Some(10)).unwrap();
    let m = map(&v1);
    assert_eq!(m.version, 1);
    assert_eq!(m.credit(), tiles::OSM_CREDIT);
    assert_eq!(m.info, open(&mut SliceSource(&v1)).unwrap());
    let view = View::new(42_005_000, -70_993_500, 3, 480, 272).unwrap();
    let mut old = Vec::new();
    Drawer::new()
        .draw(&mut SliceSource(&v1), &m.info, &view, |it| match it {
            Item::Segment {
                kind,
                x0,
                y0,
                x1,
                y1,
            } => old.push(Got::Seg(kind, x0, y0, x1, y1)),
            Item::Label { kind, x, y, text } => old.push(Got::Label(kind, x, y, text.to_vec())),
        })
        .unwrap();
    assert!(!old.is_empty());
    assert_eq!(draw(&v1, &view), old);
    check_all(&v1).unwrap();
    // A version 1 reader refuses a version 2 file plainly.
    assert_eq!(open(&mut SliceSource(&tiled())), Err(Error::Version));
    // And no version allows other numbers.
    let mut g = tiled();
    g[4] = 3;
    assert_eq!(open_map(&mut SliceSource(&g)), Err(Error::Version));
}

#[test]
fn a_version_1_file_may_not_hold_a_coastline() {
    // Kind 4 is version 2's; a version 1 file carrying it is refused.
    let osm = Osm::parse(FIXTURE);
    let a = Area {
        min_lat_e6: 41_999_000,
        min_lon_e6: -71_001_000,
        max_lat_e6: 42_011_000,
        max_lon_e6: -70_986_000,
    };
    let mut v1 = bake(&osm, a, Some(10)).unwrap();
    // The first record is a line; its kind byte follows type and length.
    assert_eq!(v1[36], 1);
    v1[39] = 4;
    let n = v1.len();
    let c = crc32(0, &v1[..n - 4]);
    v1[n - 4..].copy_from_slice(&c.to_le_bytes());
    let m = open_map(&mut SliceSource(&v1)).unwrap();
    let mut buf = vec![0u8; MIN_WORK];
    let mut r = TileReader::new(&mut buf).unwrap();
    assert_eq!(r.verify(&mut SliceSource(&v1), &m), Err(Error::Record));
    assert_eq!(
        Drawer::new().draw(
            &mut SliceSource(&v1),
            &m.info,
            &View::new(42_005_000, -70_993_500, 3, 480, 272).unwrap(),
            |_| {}
        ),
        Err(Error::Record)
    );
}

#[test]
fn the_version_1_baker_leaves_the_coast_out() {
    let v1 = bake(&ocean(), area(), Some(10)).unwrap();
    let got = draw(&v1, &whole(14));
    assert!(got
        .iter()
        .all(|g| !matches!(g, Got::Seg(Kind::Coastline, ..))));
    assert!(draw(&tiled(), &whole(14))
        .iter()
        .any(|g| matches!(g, Got::Seg(Kind::Coastline, ..))));
}

// ---- .osm.pbf input ----------------------------------------------------------

#[test]
fn pbf_extracts_bake_to_the_same_bytes_as_the_xml() {
    let fx = Area {
        min_lat_e6: 41_999_000,
        min_lon_e6: -71_001_000,
        max_lat_e6: 42_011_000,
        max_lon_e6: -70_986_000,
    };
    for (xml, pbfs, a) in [
        (
            OCEAN,
            [
                &include_bytes!("ocean.osm.pbf")[..],
                &include_bytes!("ocean-raw-plain.osm.pbf")[..],
            ],
            area(),
        ),
        (
            FIXTURE,
            [
                &include_bytes!("fixture.osm.pbf")[..],
                &include_bytes!("fixture-raw-plain.osm.pbf")[..],
            ],
            fx,
        ),
    ] {
        let from_xml = Osm::parse(xml);
        for p in pbfs {
            let from_pbf = Osm::from_pbf(p).unwrap();
            assert_eq!(
                bake(&from_pbf, a, None).unwrap(),
                bake(&from_xml, a, None).unwrap()
            );
            assert_eq!(
                bake_tiled(&from_pbf, a, None, &TileOptions::default()).unwrap(),
                bake_tiled(&from_xml, a, None, &TileOptions::default()).unwrap()
            );
        }
    }
}

#[test]
fn damaged_pbf_files_are_errors_not_panics() {
    let p = include_bytes!("ocean.osm.pbf");
    for n in 0..p.len() {
        // Cuts between blocks are shorter valid files; any other is an error.
        let _ = Osm::from_pbf(&p[..n]);
    }
    assert!(Osm::from_pbf(&p[..p.len() - 1]).is_err());
    assert!(Osm::from_pbf(&p[..10]).is_err());
    assert!(Osm::from_pbf(b"").is_err());
    let mut refused = 0;
    for i in 0..p.len() {
        let mut g = p.to_vec();
        g[i] ^= 0x41;
        if Osm::from_pbf(&g).is_err() {
            refused += 1;
        }
    }
    assert!(refused > p.len() / 2, "{refused} of {}", p.len());
    let raw = include_bytes!("ocean-raw-plain.osm.pbf");
    for i in (0..raw.len()).step_by(7) {
        let mut g = raw.to_vec();
        g[i] = g[i].wrapping_add(0x55);
        let _ = Osm::from_pbf(&g);
    }
}

/// Measurement, not a check: `SBX_MAP=file.o7m cargo test --release -p
/// mapbake --test tiled -- --ignored --nocapture measure`. Prints what
/// drawing a 480 x 272 window reads at several scales around the file's
/// centre (or `SBX_AT=lat_e6,lon_e6`), with the least and an 8 KB work area.
#[test]
#[ignore]
fn measure_reads_for_a_window() {
    let Ok(path) = std::env::var("SBX_MAP") else {
        return;
    };
    let f = std::fs::read(path).unwrap();
    let m = map(&f);
    let (lat, lon) = std::env::var("SBX_AT")
        .ok()
        .and_then(|s| {
            s.split_once(',')
                .map(|(a, b)| (a.parse().unwrap(), b.parse().unwrap()))
        })
        .unwrap_or((
            (m.info.min_lat_e6 + m.info.max_lat_e6) / 2,
            (m.info.min_lon_e6 + m.info.max_lon_e6) / 2,
        ));
    println!("file {} bytes, index {} bytes", f.len(), m.index_len);
    for mpp in [2, 4, 8, 15, 16, 60, 127, 128, 500, 2000] {
        let view = View::new(lat, lon, mpp, 480, 272).unwrap();
        for work in [MIN_WORK, 8 * 1024] {
            let (items, st) = draw_with(&f, &view, work);
            println!("{mpp:>5} m/px work {work:>5}: level {} tiles {:>3} bytes {:>6} reads {:>4} items {}", st.level, st.tiles, st.bytes, st.reads, items.len());
        }
    }
}

#[test]
fn lines_with_long_jumps_split_into_records_that_fit() {
    // 240 points zig-zagging across a 10-degree area of open ocean: more
    // bytes than one 1024-byte record holds.
    let mut xml = String::from("<osm>\n");
    for i in 0..240 {
        // Each step jumps about 9.4 degrees east-west and 0.95 north-south:
        // 3 + 2 bytes a point, about 1,200 bytes for the line.
        let (lat, lon) = (
            10.0 + 0.95 * f64::from(i % 2) + 0.0001 * f64::from(i),
            if i % 2 == 0 { -44.7 } else { -35.3 },
        );
        xml += &format!(
            " <node id=\"{}\" lat=\"{lat:.4}\" lon=\"{lon:.4}\"/>\n",
            i + 1
        );
    }
    xml += " <way id=\"1\">";
    for i in 0..240 {
        xml += &format!("<nd ref=\"{}\"/>", i + 1);
    }
    xml += "<tag k=\"highway\" v=\"motorway\"/></way>\n</osm>\n";
    let a = Area {
        min_lat_e6: 10_000_000,
        min_lon_e6: -45_000_000,
        max_lat_e6: 11_000_000,
        max_lon_e6: -35_000_000,
    };
    let one = TileOptions {
        levels: vec![LevelSpec {
            min_m_per_px: 0,
            tile_m: 1.0e9,
            kinds: 0x1F,
            labels: 0x3F,
            tolerance_m: 0.0,
        }],
        ..TileOptions::default()
    };
    let f = bake_tiled(&Osm::parse(&xml), a, None, &one).unwrap();
    check_all(&f).unwrap();
    let d = decode(&f);
    let lines = &d.lines[0][0];
    // Split by bytes (it fits 250 points), and only there: a run must not
    // break where two segments meet (it once did, by float rounding).
    assert!(
        (2..=3).contains(&lines.len()),
        "split into {} records",
        lines.len()
    );
    assert_eq!(lines.iter().map(|(_, p)| p.len() - 1).sum::<usize>(), 239);
    for w in lines.windows(2) {
        assert_eq!(
            w[0].1.last(),
            w[1].1.first(),
            "pieces share their end points"
        );
    }
}
