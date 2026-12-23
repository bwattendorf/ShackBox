//! Files made by the browser map maker (web/mapmake.js, from a .osm.pbf
//! copy of fixture.osm; see web/test/mapmake.test.js, which keeps these
//! files current) read by the radio's reader, crates/mapfile, and equal to
//! what this tool bakes from the same data.
use aprs::map::View;
use mapbake::{bake, Area, Osm};
use mapfile::{open, Drawer, Item, SliceSource};

const PLAIN: &[u8] = include_bytes!("../../../web/test/golden/fixture.o7m");
const CREDIT: &[u8] = include_bytes!("../../../web/test/golden/fixture_credit.o7m");

/// A segment as (kind, x0, y0, x1, y1) in pixels.
type Seg = (u8, i16, i16, i16, i16);
/// A label as (kind, x, y, text).
type Label = (u8, i16, i16, Vec<u8>);

fn items(f: &[u8]) -> (Vec<Seg>, Vec<Label>) {
    let info = open(&mut SliceSource(f)).expect("the reader takes the file");
    let v = View::new(
        (info.min_lat_e6 + info.max_lat_e6) / 2,
        (info.min_lon_e6 + info.max_lon_e6) / 2,
        2,
        1000,
        1000,
    )
    .unwrap();
    let (mut segs, mut labels) = (Vec::new(), Vec::new());
    Drawer::new()
        .draw(&mut SliceSource(f), &info, &v, |it| match it {
            Item::Segment {
                kind,
                x0,
                y0,
                x1,
                y1,
            } => segs.push((kind.code(), x0, y0, x1, y1)),
            Item::Label { kind, x, y, text } => labels.push((kind, x, y, text.to_vec())),
        })
        .expect("every record reads");
    (segs, labels)
}

#[test]
fn the_page_makes_what_mapbake_makes() {
    let area = Area {
        min_lat_e6: 41_999_000,
        min_lon_e6: -71_001_000,
        max_lat_e6: 42_011_000,
        max_lon_e6: -70_986_000,
    };
    let baked = bake(&Osm::parse(include_str!("fixture.osm")), area, Some(10)).unwrap();
    assert_eq!(PLAIN, &baked[..]);
}

#[test]
fn the_credit_label_reads_and_adds_nothing_else() {
    let (s0, l0) = items(PLAIN);
    let (s1, l1) = items(CREDIT);
    assert!(!s0.is_empty());
    assert_eq!(s0, s1);
    assert_eq!(l1.len(), l0.len() + 1);
    assert_eq!(&l1[..l0.len()], &l0[..]);
    assert_eq!(
        l1.last().unwrap().3,
        b"(c) OpenStreetMap contributors".to_vec()
    );
    assert_eq!(
        open(&mut SliceSource(CREDIT)).unwrap().records,
        open(&mut SliceSource(PLAIN)).unwrap().records + 1
    );
}
