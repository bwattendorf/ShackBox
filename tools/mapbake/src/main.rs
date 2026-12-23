//! `mapbake [--tiles] in.osm|in.osm.pbf out.o7m LAT LON RADIUS_KM [STEP_E6]`
//! `mapbake [--tiles] in.osm|in.osm.pbf out.o7m --bbox MIN_LAT MIN_LON MAX_LAT MAX_LON [STEP_E6]`
//!
//! Bakes an OpenStreetMap extract (XML from the Overpass API or JOSM, or an
//! .osm.pbf from a regional extract service) into a map file for the radio's
//! SD card. `--tiles` makes a version 2 (tiled, four zoom levels, coastline)
//! file, the one for large areas; without it a version 1 file. The data is
//! (c) OpenStreetMap contributors, ODbL.

use mapbake::{bake, bake_tiled, Area, Osm, TileOptions};
use std::path::Path;
use std::time::Instant;

fn main() {
    let all: Vec<String> = std::env::args().collect();
    let tiles = all.iter().any(|s| s == "--tiles");
    let a: Vec<String> = all.into_iter().filter(|s| s != "--tiles").collect();
    let bbox = a.get(3).is_some_and(|s| s == "--bbox");
    if a.len() < if bbox { 8 } else { 6 } {
        eprintln!("usage: mapbake [--tiles] in.osm|in.osm.pbf out.o7m LAT LON RADIUS_KM [STEP_E6]");
        eprintln!("       mapbake [--tiles] in.osm|in.osm.pbf out.o7m --bbox MIN_LAT MIN_LON MAX_LAT MAX_LON [STEP_E6]");
        std::process::exit(2);
    }
    let num = |i: usize| -> f64 {
        a.get(i).and_then(|s| s.parse().ok()).unwrap_or_else(|| {
            eprintln!("not a number: {}", a.get(i).map_or("", |s| s.as_str()));
            std::process::exit(2)
        })
    };
    let t0 = Instant::now();
    let input = &a[1];
    let osm = if input.ends_with(".pbf") {
        Osm::from_pbf_file(Path::new(input)).unwrap_or_else(|e| {
            eprintln!("{input}: {e}");
            std::process::exit(1)
        })
    } else {
        let xml = std::fs::read_to_string(input).unwrap_or_else(|e| {
            eprintln!("{input}: {e}");
            std::process::exit(1)
        });
        Osm::parse(&xml)
    };
    let e6 = |d: f64| (d * 1e6).round() as i32;
    let (area, step_at) = if bbox {
        (
            Area {
                min_lat_e6: e6(num(4)),
                min_lon_e6: e6(num(5)),
                max_lat_e6: e6(num(6)),
                max_lon_e6: e6(num(7)),
            },
            8,
        )
    } else {
        (Area::around(num(3), num(4), num(5) * 1000.0), 6)
    };
    let step = a.get(step_at).and_then(|s| s.parse().ok());
    let made = if tiles {
        bake_tiled(&osm, area, step, &TileOptions::default())
    } else {
        bake(&osm, area, step)
    };
    match made {
        Ok(bytes) => {
            if let Err(e) = std::fs::write(&a[2], &bytes) {
                eprintln!("{}: {e}", a[2]);
                std::process::exit(1);
            }
            println!(
                "{}: {} bytes in {:.2} s. Show \"(c) OpenStreetMap contributors\" with this map.",
                a[2],
                bytes.len(),
                t0.elapsed().as_secs_f64()
            );
            if tiles {
                if let Ok(s) = mapbake::tiled::summary(&bytes) {
                    print!("{s}");
                }
            }
        }
        Err(e) => {
            eprintln!("nothing baked: {e:?}");
            std::process::exit(1);
        }
    }
}
