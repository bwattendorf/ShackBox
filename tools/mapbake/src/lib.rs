//! Makes a map file (docs/MAP_FORMAT.md) from an OpenStreetMap XML extract.
//!
//! The data is OpenStreetMap's (ODbL: the screen must show "(c) OpenStreetMap
//! contributors"); this program is MIT. Roads in three classes, water lines
//! and a few place names are kept; footpaths, buildings and everything else
//! are dropped. Lines are clipped to the area, quantised to the file's grid
//! and stored as small deltas.

use mapfile::{
    crc32, tiles, Kind, HEADER_LEN, MAGIC, MAX_LABEL, MAX_POINTS, MAX_RECORD, REC_LABEL, REC_LINE,
    VERSION,
};
use std::collections::HashMap;

pub mod pbf;
pub mod tiled;
pub use tiled::{bake_tiled, LevelSpec, TileOptions};

/// The area to bake, microdegrees.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Area {
    pub min_lat_e6: i32,
    pub min_lon_e6: i32,
    pub max_lat_e6: i32,
    pub max_lon_e6: i32,
}

impl Area {
    /// A box `radius_m` around a centre.
    pub fn around(lat_deg: f64, lon_deg: f64, radius_m: f64) -> Area {
        let dlat = radius_m / 111_195.0;
        let dlon = dlat / lat_deg.to_radians().cos().max(0.01);
        let e6 = |d: f64| (d * 1e6).round() as i32;
        Area {
            min_lat_e6: e6((lat_deg - dlat).max(-90.0)),
            max_lat_e6: e6((lat_deg + dlat).min(90.0)),
            min_lon_e6: e6((lon_deg - dlon).max(-180.0)),
            max_lon_e6: e6((lon_deg + dlon).min(180.0)),
        }
    }
}

#[derive(Debug, PartialEq)]
pub enum BakeError {
    /// Nothing from the extract falls inside the area.
    Empty,
    /// The area is empty or not on the globe.
    BadArea,
    /// Tiled files: bad level settings or credit text.
    BadOptions,
    /// Tiled files: more than 4 GB of data.
    TooBig,
}

/// A way read from the extract.
pub(crate) struct Way {
    pub(crate) nodes: Vec<i64>,
    pub(crate) tags: Vec<(String, String)>,
}

pub(crate) struct Place {
    pub(crate) lat: f64,
    pub(crate) lon: f64,
    pub(crate) name: String,
    /// Label kind for version 2 files (mapfile::tiles::LABEL_CITY ..).
    pub(crate) class: u8,
}

#[derive(Default)]
pub struct Osm {
    pub(crate) nodes: HashMap<i64, (f64, f64)>,
    pub(crate) ways: Vec<Way>,
    pub(crate) places: Vec<Place>,
}

fn attr(tag: &str, name: &str) -> Option<String> {
    let key = format!(" {name}=");
    let i = tag.find(&key)? + key.len();
    let q = tag[i..].chars().next()?;
    if q != '"' && q != '\'' {
        return None;
    }
    let rest = &tag[i + 1..];
    let end = rest.find(q)?;
    Some(unescape(&rest[..end]))
}

fn unescape(s: &str) -> String {
    s.replace("&quot;", "\"")
        .replace("&apos;", "'")
        .replace("&lt;", "<")
        .replace("&gt;", ">")
        .replace("&amp;", "&")
}

impl Osm {
    /// Read OSM XML (what the Overpass API, JOSM or osmium write). Unknown
    /// elements are ignored; a broken tag is skipped.
    pub fn parse(xml: &str) -> Osm {
        let mut osm = Osm::default();
        enum In {
            None,
            Node(f64, f64, Vec<(String, String)>),
            Way(Way),
        }
        let mut cur = In::None;
        let mut rest = xml;
        while let Some(i) = rest.find('<') {
            let Some(j) = rest[i..].find('>') else { break };
            let tag = &rest[i + 1..i + j];
            rest = &rest[i + j + 1..];
            let selfclose = tag.ends_with('/');
            let tag = format!(" {}", tag.trim_end_matches('/'));
            let name = tag.split_whitespace().next().unwrap_or("");
            match name {
                "node" => {
                    let (id, lat, lon) = (attr(&tag, "id"), attr(&tag, "lat"), attr(&tag, "lon"));
                    if let (Some(id), Some(lat), Some(lon)) = (
                        id.and_then(|v| v.parse().ok()),
                        lat.and_then(|v| v.parse().ok()),
                        lon.and_then(|v| v.parse().ok()),
                    ) {
                        osm.nodes.insert(id, (lat, lon));
                        cur = if selfclose {
                            In::None
                        } else {
                            In::Node(lat, lon, Vec::new())
                        };
                    }
                }
                "/node" => {
                    if let In::Node(lat, lon, tags) = std::mem::replace(&mut cur, In::None) {
                        osm.finish_node(lat, lon, &tags);
                    }
                }
                "way" => {
                    cur = if selfclose {
                        In::None
                    } else {
                        In::Way(Way {
                            nodes: Vec::new(),
                            tags: Vec::new(),
                        })
                    };
                }
                "nd" => {
                    if let (In::Way(w), Some(r)) =
                        (&mut cur, attr(&tag, "ref").and_then(|v| v.parse().ok()))
                    {
                        w.nodes.push(r);
                    }
                }
                "tag" => {
                    if let (Some(k), Some(v)) = (attr(&tag, "k"), attr(&tag, "v")) {
                        match &mut cur {
                            In::Way(w) => w.tags.push((k, v)),
                            In::Node(_, _, t) => t.push((k, v)),
                            In::None => {}
                        }
                    }
                }
                "/way" => {
                    if let In::Way(w) = std::mem::replace(&mut cur, In::None) {
                        osm.ways.push(w);
                    }
                }
                _ => {}
            }
        }
        osm
    }

    pub(crate) fn finish_node(&mut self, lat: f64, lon: f64, tags: &[(String, String)]) {
        let get = |k: &str| tags.iter().find(|(a, _)| a == k).map(|(_, v)| v.as_str());
        if let (Some(p), Some(n)) = (get("place"), get("name")) {
            let class = match p {
                "city" => tiles::LABEL_CITY,
                "town" => tiles::LABEL_TOWN,
                "village" => tiles::LABEL_VILLAGE,
                "hamlet" => tiles::LABEL_HAMLET,
                _ => return,
            };
            self.places.push(Place {
                lat,
                lon,
                name: n.to_string(),
                class,
            });
        }
    }
}

/// Which kind of line a way is, if it is kept.
pub(crate) fn classify(tags: &[(String, String)]) -> Option<Kind> {
    let get = |k: &str| tags.iter().find(|(a, _)| a == k).map(|(_, v)| v.as_str());
    if let Some(h) = get("highway") {
        return match h {
            "motorway" | "motorway_link" | "trunk" | "trunk_link" => Some(Kind::Highway),
            "primary" | "primary_link" | "secondary" | "secondary_link" | "tertiary"
            | "tertiary_link" => Some(Kind::RoadMajor),
            "residential" | "unclassified" | "living_street" | "service" | "track" => {
                Some(Kind::RoadMinor)
            }
            _ => None,
        };
    }
    if matches!(get("waterway"), Some("river" | "canal")) || get("natural") == Some("water") {
        return Some(Kind::Water);
    }
    None
}

/// Part of a segment inside a box, as parameters 0..=1 along it.
pub(crate) fn clip_param(
    p0: (f64, f64),
    p1: (f64, f64),
    lo: (f64, f64),
    hi: (f64, f64),
) -> Option<(f64, f64)> {
    let (mut t0, mut t1) = (0.0f64, 1.0f64);
    for (d, a, l, h) in [
        (p1.0 - p0.0, p0.0, lo.0, hi.0),
        (p1.1 - p0.1, p0.1, lo.1, hi.1),
    ] {
        if d == 0.0 {
            if a < l || a > h {
                return None;
            }
        } else {
            let (mut ta, mut tb) = ((l - a) / d, (h - a) / d);
            if ta > tb {
                std::mem::swap(&mut ta, &mut tb);
            }
            t0 = t0.max(ta);
            t1 = t1.min(tb);
            if t0 > t1 {
                return None;
            }
        }
    }
    Some((t0, t1))
}

pub(crate) fn put_varint(out: &mut Vec<u8>, mut v: u32) {
    while v >= 0x80 {
        out.push((v & 0x7F) as u8 | 0x80);
        v >>= 7;
    }
    out.push(v as u8);
}

pub(crate) fn zigzag(v: i64) -> u32 {
    ((v << 1) ^ (v >> 63)) as u32
}

pub(crate) fn put_record(payload: &mut Vec<u8>, kind: u8, body: &[u8]) {
    payload.push(kind);
    payload.extend_from_slice(&(body.len() as u16).to_le_bytes());
    payload.extend_from_slice(body);
}

/// A line of at least two grid points, as records of at most `MAX_POINTS`.
fn put_line(payload: &mut Vec<u8>, records: &mut u32, kind: Kind, pts: &[(i64, i64)]) {
    let mut start = 0;
    while start + 1 < pts.len() {
        let end = (start + MAX_POINTS).min(pts.len());
        let part = &pts[start..end];
        let mut body = vec![kind.code()];
        body.extend_from_slice(&(part.len() as u16).to_le_bytes());
        put_varint(&mut body, part[0].0 as u32);
        put_varint(&mut body, part[0].1 as u32);
        for w in part.windows(2) {
            put_varint(&mut body, zigzag(w[1].0 - w[0].0));
            put_varint(&mut body, zigzag(w[1].1 - w[0].1));
        }
        debug_assert!(body.len() <= MAX_RECORD);
        put_record(payload, REC_LINE, &body);
        *records += 1;
        // The next piece starts where this one ended.
        start = end - 1;
    }
}

pub(crate) fn ascii_label(s: &str) -> Vec<u8> {
    let mut v: Vec<u8> = s.bytes().filter(|b| (0x20..0x7F).contains(b)).collect();
    v.truncate(MAX_LABEL);
    v
}

/// Make the file. `step_e6` is the grid in microdegrees; `None` picks the
/// smallest that fits the area in 16 bits (at least 10).
pub fn bake(osm: &Osm, area: Area, step_e6: Option<u32>) -> Result<Vec<u8>, BakeError> {
    if area.min_lat_e6 >= area.max_lat_e6
        || area.min_lon_e6 >= area.max_lon_e6
        || area.min_lat_e6 < -90_000_000
        || area.max_lat_e6 > 90_000_000
        || area.min_lon_e6 < -180_000_000
        || area.max_lon_e6 > 180_000_000
    {
        return Err(BakeError::BadArea);
    }
    let span = (area.max_lat_e6 - area.min_lat_e6).max(area.max_lon_e6 - area.min_lon_e6) as u32;
    let step = step_e6
        .unwrap_or_else(|| span.div_ceil(65_000).max(10))
        .max(span.div_ceil(65_535))
        .max(1);
    let grid = |lat: f64, lon: f64| -> (i64, i64) {
        let y = ((lat * 1e6 - f64::from(area.min_lat_e6)) / f64::from(step)).round() as i64;
        let x = ((lon * 1e6 - f64::from(area.min_lon_e6)) / f64::from(step)).round() as i64;
        (x.clamp(0, 65_535), y.clamp(0, 65_535))
    };
    let lo = (
        f64::from(area.min_lat_e6) / 1e6,
        f64::from(area.min_lon_e6) / 1e6,
    );
    let hi = (
        f64::from(area.max_lat_e6) / 1e6,
        f64::from(area.max_lon_e6) / 1e6,
    );
    let mut payload = Vec::new();
    let mut records = 0u32;
    for way in &osm.ways {
        let Some(kind) = classify(&way.tags) else {
            continue;
        };
        let pts: Vec<(f64, f64)> = way
            .nodes
            .iter()
            .filter_map(|n| osm.nodes.get(n).copied())
            .collect();
        // Runs of the way inside the area, cut where it crosses the edge.
        let mut run: Vec<(i64, i64)> = Vec::new();
        let flush = |run: &mut Vec<(i64, i64)>, payload: &mut Vec<u8>, records: &mut u32| {
            run.dedup();
            if run.len() >= 2 {
                put_line(payload, records, kind, run);
            }
            run.clear();
        };
        for w in pts.windows(2) {
            match clip_param(w[0], w[1], lo, hi) {
                Some((t0, t1)) => {
                    let at = |t: f64| {
                        (
                            w[0].0 + (w[1].0 - w[0].0) * t,
                            w[0].1 + (w[1].1 - w[0].1) * t,
                        )
                    };
                    let (a, b) = (at(t0), at(t1));
                    run.push(grid(a.0, a.1));
                    run.push(grid(b.0, b.1));
                    if t1 < 1.0 {
                        flush(&mut run, &mut payload, &mut records);
                    }
                }
                None => flush(&mut run, &mut payload, &mut records),
            }
        }
        flush(&mut run, &mut payload, &mut records);
    }
    for pl in &osm.places {
        if pl.lat < lo.0 || pl.lat > hi.0 || pl.lon < lo.1 || pl.lon > hi.1 {
            continue;
        }
        let text = ascii_label(&pl.name);
        if text.is_empty() {
            continue;
        }
        let (x, y) = grid(pl.lat, pl.lon);
        let mut body = vec![0u8];
        body.extend_from_slice(&(x as u16).to_le_bytes());
        body.extend_from_slice(&(y as u16).to_le_bytes());
        body.push(text.len() as u8);
        body.extend_from_slice(&text);
        put_record(&mut payload, REC_LABEL, &body);
        records += 1;
    }
    if records == 0 {
        return Err(BakeError::Empty);
    }
    let mut f = Vec::with_capacity(HEADER_LEN + payload.len() + 4);
    f.extend_from_slice(&MAGIC);
    f.push(VERSION);
    f.extend_from_slice(&[0, 0, 0]);
    for v in [
        area.min_lat_e6,
        area.min_lon_e6,
        area.max_lat_e6,
        area.max_lon_e6,
    ] {
        f.extend_from_slice(&v.to_le_bytes());
    }
    f.extend_from_slice(&step.to_le_bytes());
    f.extend_from_slice(&records.to_le_bytes());
    f.extend_from_slice(&(payload.len() as u32).to_le_bytes());
    f.extend_from_slice(&payload);
    let crc = crc32(0, &f);
    f.extend_from_slice(&crc.to_le_bytes());
    Ok(f)
}
