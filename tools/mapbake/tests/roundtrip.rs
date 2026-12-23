//! The baking tool and the reader against each other, plus a file written
//! by hand from the format description (so both are checked against the
//! document, not just against each other).
use aprs::map::View;
use mapbake::{bake, Area, BakeError, Osm};
use mapfile::{crc32, open, pick, Drawer, Error, Info, Item, Kind, SliceSource, Source};

const E6: f64 = 1e6;

/// A made-up map (not OpenStreetMap data): a primary road bending east then
/// north, a side street, a footpath that must be dropped, a river, a village
/// and a road that leaves the area.
const OSM: &str = include_str!("fixture.osm");

fn area() -> Area {
    // The box leaves out nodes 10 and 11 (east of -70.985).
    Area {
        min_lat_e6: 41_999_000,
        min_lon_e6: -71_001_000,
        max_lat_e6: 42_011_000,
        max_lon_e6: -70_986_000,
    }
}

fn map_file() -> Vec<u8> {
    bake(&Osm::parse(OSM), area(), Some(10)).unwrap()
}

fn info(f: &[u8]) -> Info {
    open(&mut SliceSource(f)).unwrap()
}

fn view_over(f: &Info, m_per_px: u32, w: u16, h: u16) -> View {
    View::new(
        (f.min_lat_e6 + f.max_lat_e6) / 2,
        (f.min_lon_e6 + f.max_lon_e6) / 2,
        m_per_px,
        w,
        h,
    )
    .unwrap()
}

#[derive(Debug, Clone, PartialEq)]
enum Got {
    Seg(Kind, i16, i16, i16, i16),
    Label(u8, i16, i16, Vec<u8>),
}

fn draw(f: &[u8], view: &View) -> Vec<Got> {
    let i = info(f);
    let mut got = Vec::new();
    Drawer::new()
        .draw(&mut SliceSource(f), &i, view, |it| match it {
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
    got
}

fn px(v: &View, lat: f64, lon: f64) -> (i16, i16) {
    v.to_screen_unclipped((lat * E6) as i32, (lon * E6) as i32)
        .map(|(x, y)| (x as i16, y as i16))
        .unwrap()
}

fn near(a: (i16, i16), b: (i16, i16)) -> bool {
    (a.0 - b.0).abs() <= 1 && (a.1 - b.1).abs() <= 1
}

#[test]
fn crc32_matches_the_standard_check_value() {
    assert_eq!(crc32(0, b"123456789"), 0xCBF4_3926);
    assert_eq!(
        crc32(crc32(0, b"1234"), b"56789"),
        0xCBF4_3926,
        "continues across chunks"
    );
}

#[test]
fn a_file_written_by_hand_from_the_format_reads_back() {
    // Made with an independent script from docs/MAP_FORMAT.md: one road
    // (3 points) and one label, step 10 microdegrees.
    let f: [u8; 66] = [
        0x4f, 0x37, 0x4d, 0x50, 0x01, 0x00, 0x00, 0x00, 0x80, 0xde, 0x80, 0x02, 0x40, 0xa0, 0xc4,
        0xfb, 0x20, 0x65, 0x82, 0x02, 0xe0, 0x26, 0xc6, 0xfb, 0x0a, 0x00, 0x00, 0x00, 0x02, 0x00,
        0x00, 0x00, 0x1a, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x00, 0x01, 0x03, 0x00, 0x64, 0xc8, 0x01,
        0x64, 0x00, 0x00, 0x78, 0x02, 0x0a, 0x00, 0x00, 0x2c, 0x01, 0x90, 0x01, 0x04, 0x50, 0x69,
        0x6e, 0x65, 0xf0, 0x6c, 0x91, 0x8d,
    ];
    let i = info(&f);
    assert_eq!(
        (
            i.min_lat_e6,
            i.min_lon_e6,
            i.max_lat_e6,
            i.max_lon_e6,
            i.step_e6,
            i.records
        ),
        (42_000_000, -71_000_000, 42_100_000, -70_900_000, 10, 2)
    );
    let v = View::new(42_001_000, -70_998_500, 2, 400, 400).unwrap();
    let got = draw(&f, &v);
    // Grid (100,200) -> (150,200) -> (150,260); a unit is 10 microdegrees.
    let p = |gx: f64, gy: f64| px(&v, 42.0 + gy * 1e-5, -71.0 + gx * 1e-5);
    let (a, b, c) = (p(100.0, 200.0), p(150.0, 200.0), p(150.0, 260.0));
    assert_eq!(got.len(), 3, "{got:?}");
    let Got::Seg(Kind::RoadMajor, x0, y0, x1, y1) = got[0] else {
        panic!("{got:?}")
    };
    assert!(
        near((x0, y0), a) && near((x1, y1), b),
        "{got:?} vs {a:?} {b:?}"
    );
    let Got::Seg(Kind::RoadMajor, x0, y0, x1, y1) = got[1] else {
        panic!("{got:?}")
    };
    assert!(near((x0, y0), b) && near((x1, y1), c));
    assert_eq!(
        got[2],
        Got::Label(0, p(300.0, 400.0).0, p(300.0, 400.0).1, b"Pine".to_vec())
    );
}

#[test]
fn what_the_tool_bakes_the_reader_draws_where_the_map_says() {
    let f = map_file();
    let i = info(&f);
    assert_eq!(i.step_e6, 10);
    let v = view_over(&i, 4, 400, 400);
    let got = draw(&f, &v);
    let segs: Vec<_> = got
        .iter()
        .filter_map(|g| {
            if let Got::Seg(k, a, b, c, d) = g {
                Some((*k, *a, *b, *c, *d))
            } else {
                None
            }
        })
        .collect();
    // The primary road 1-2-3: two segments of RoadMajor ending at the nodes.
    let (n1, n2, n3) = (
        px(&v, 42.0, -71.0),
        px(&v, 42.0, -70.99),
        px(&v, 42.01, -70.99),
    );
    let major: Vec<_> = segs.iter().filter(|s| s.0 == Kind::RoadMajor).collect();
    assert_eq!(major.len(), 2, "{segs:?}");
    assert!(
        near((major[0].1, major[0].2), n1) && near((major[0].3, major[0].4), n2),
        "{major:?} {n1:?} {n2:?}"
    );
    assert!(near((major[1].1, major[1].2), n2) && near((major[1].3, major[1].4), n3));
    // The side street 4-5, the river 9-7.
    let minor: Vec<_> = segs.iter().filter(|s| s.0 == Kind::RoadMinor).collect();
    assert_eq!(minor.len(), 1);
    assert!(
        near((minor[0].1, minor[0].2), px(&v, 42.005, -70.995))
            && near((minor[0].3, minor[0].4), px(&v, 42.005, -70.999))
    );
    assert_eq!(segs.iter().filter(|s| s.0 == Kind::Water).count(), 1);
    // The footpath and the building are not in the file.
    assert_eq!(
        segs.len(),
        2 + 1 + 1 + highway_count(&segs),
        "no footpath, no building: {segs:?}"
    );
    // One label: the village (the bakery is not a place), text cleaned.
    let labels: Vec<_> = got
        .iter()
        .filter_map(|g| {
            if let Got::Label(_, x, y, t) = g {
                Some((*x, *y, t.clone()))
            } else {
                None
            }
        })
        .collect();
    assert_eq!(labels.len(), 1);
    assert_eq!(labels[0].2, b"Pine & Fir");
    assert!(near((labels[0].0, labels[0].1), px(&v, 42.0025, -70.9975)));
}

fn highway_count(segs: &[(Kind, i16, i16, i16, i16)]) -> usize {
    segs.iter().filter(|s| s.0 == Kind::Highway).count()
}

#[test]
fn a_road_that_leaves_the_area_is_cut_at_the_edge() {
    let f = map_file();
    let i = info(&f);
    let v = view_over(&i, 4, 400, 400);
    let hw: Vec<_> = draw(&f, &v)
        .into_iter()
        .filter_map(|g| {
            if let Got::Seg(Kind::Highway, a, b, c, d) = g {
                Some((a, b, c, d))
            } else {
                None
            }
        })
        .collect();
    // Node 4 (inside) to node 11 (outside, past the east edge at -70.986):
    // the segment must end on that edge, not at the node.
    assert_eq!(hw.len(), 1, "{hw:?}");
    let edge = px(&v, 42.005, -70.986);
    let start = px(&v, 42.005, -70.995);
    assert!(near((hw[0].0, hw[0].1), start), "{hw:?}");
    assert!(
        (hw[0].2 - edge.0).abs() <= 2,
        "ends at the area's edge {edge:?}: {hw:?}"
    );
}

#[test]
fn segments_are_clipped_to_the_window() {
    let f = map_file();
    let i = info(&f);
    // A window much smaller than the map, off to one side.
    let v = View::new(42_005_000, -70_995_000, 4, 120, 90).unwrap();
    let got = draw(&f, &v);
    assert!(!got.is_empty());
    for g in &got {
        match g {
            Got::Seg(_, a, b, c, d) => {
                for (x, lim) in [(a, 119), (c, 119), (b, 89), (d, 89)] {
                    assert!((0..=lim).contains(x), "{g:?} outside the window");
                }
            }
            Got::Label(_, x, y, _) => assert!((0..120).contains(x) && (0..90).contains(y)),
        }
    }
    // Fewer pieces than the whole map shows.
    let all = draw(&f, &view_over(&i, 4, 400, 400));
    assert!(got.len() < all.len());
}

#[test]
fn a_long_way_is_split_and_still_joins_up() {
    // 600 nodes in a wavy line.
    let mut xml = String::from("<osm>");
    for k in 0..600 {
        xml += &format!(
            "<node id=\"{}\" lat=\"{:.6}\" lon=\"{:.6}\"/>",
            k + 1,
            42.0 + 0.0005 * (k % 7) as f64,
            -71.0 + 0.00002 * k as f64
        );
    }
    xml += "<way id=\"1\">";
    for k in 0..600 {
        xml += &format!("<nd ref=\"{}\"/>", k + 1);
    }
    xml += "<tag k=\"highway\" v=\"secondary\"/></way></osm>";
    let area = Area {
        min_lat_e6: 41_999_000,
        min_lon_e6: -71_001_000,
        max_lat_e6: 42_005_000,
        max_lon_e6: -70_987_000,
    };
    let f = bake(&Osm::parse(&xml), area, Some(5)).unwrap();
    let i = info(&f);
    assert!(i.records >= 3, "{} records", i.records);
    let v = view_over(&i, 1, 1000, 600);
    let segs = draw(&f, &v);
    assert_eq!(segs.len(), 599, "every segment of the way, once");
    for w in segs.windows(2) {
        let (Got::Seg(_, _, _, x1, y1), Got::Seg(_, x2, y2, _, _)) = (&w[0], &w[1]) else {
            panic!()
        };
        assert!(near((*x1, *y1), (*x2, *y2)), "pieces join: {w:?}");
    }
}

#[test]
fn empty_and_bad_areas_are_refused_by_the_tool() {
    let osm = Osm::parse(OSM);
    assert_eq!(
        bake(
            &osm,
            Area {
                min_lat_e6: 10_000_000,
                min_lon_e6: 10_000_000,
                max_lat_e6: 10_100_000,
                max_lon_e6: 10_100_000
            },
            None
        ),
        Err(BakeError::Empty)
    );
    assert_eq!(
        bake(
            &osm,
            Area {
                min_lat_e6: 5,
                min_lon_e6: 0,
                max_lat_e6: 5,
                max_lon_e6: 9
            },
            None
        ),
        Err(BakeError::BadArea)
    );
    assert_eq!(
        bake(
            &osm,
            Area {
                min_lat_e6: 0,
                min_lon_e6: 0,
                max_lat_e6: 91_000_000,
                max_lon_e6: 9
            },
            None
        ),
        Err(BakeError::BadArea)
    );
    // A large area gets a coarser grid so that it still fits in 16 bits.
    let big = Area::around(42.0, -71.0, 60_000.0);
    let f = bake(&Osm::parse(OSM), big, None).unwrap();
    let i = info(&f);
    assert!(
        u64::from(i.step_e6) * 65_535 >= (i.max_lat_e6 - i.min_lat_e6) as u64 && i.step_e6 >= 10
    );
}

#[test]
fn a_bad_file_is_refused_cleanly_wherever_it_is_damaged() {
    let f = map_file();
    // Every single flipped byte: the header checks or the checksum notice.
    for at in 0..f.len() {
        let mut g = f.clone();
        g[at] ^= 0x55;
        assert!(
            open(&mut SliceSource(&g)).is_err(),
            "byte {at} flipped and accepted"
        );
    }
    // Every truncation, and one byte too many.
    for n in 0..f.len() {
        assert!(open(&mut SliceSource(&f[..n])).is_err(), "cut at {n}");
    }
    let mut g = f.clone();
    g.push(0);
    assert!(open(&mut SliceSource(&g)).is_err());
    // Named errors.
    let mut g = f.clone();
    g[0] = b'X';
    assert_eq!(open(&mut SliceSource(&g)), Err(Error::Magic));
    let mut g = f.clone();
    g[4] = 2;
    assert_eq!(open(&mut SliceSource(&g)), Err(Error::Version));
    let mut g = f.clone();
    let n = g.len();
    g[n - 1] ^= 1;
    assert_eq!(open(&mut SliceSource(&g)), Err(Error::Crc));
    assert_eq!(open(&mut SliceSource(&f[..10])), Err(Error::Short));
}

/// Put a fresh checksum on a (damaged) file so only the records are wrong.
fn reseal(mut f: Vec<u8>) -> Vec<u8> {
    let n = f.len() - 4;
    let c = crc32(0, &f[..n]);
    f[n..].copy_from_slice(&c.to_le_bytes());
    f
}

#[test]
fn damaged_records_under_a_good_checksum_are_errors_not_panics() {
    let f = map_file();
    let v = view_over(&info(&f), 4, 400, 400);
    let mut state = 0x1234_5678_9abc_def0u64;
    let mut rnd = move || {
        state = state
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (state >> 33) as usize
    };
    let (mut errors, mut oks) = (0, 0);
    for _ in 0..4000 {
        let mut g = f.clone();
        for _ in 0..1 + rnd() % 3 {
            let at = 36 + rnd() % (g.len() - 40);
            g[at] = rnd() as u8;
        }
        let g = reseal(g);
        // The header may still be fine; the records are what is damaged.
        let Ok(i) = open(&mut SliceSource(&g)) else {
            continue;
        };
        match Drawer::new().draw(&mut SliceSource(&g), &i, &v, |_| {}) {
            Ok(()) => oks += 1,
            Err(_) => errors += 1,
        }
    }
    assert!(errors > 100 && oks > 0, "{errors} errors, {oks} accepted");
}

#[test]
fn specific_record_faults_are_named() {
    let f = map_file();
    let i = info(&f);
    let v = view_over(&i, 4, 400, 400);
    let try_draw = |g: Vec<u8>| {
        let g = reseal(g);
        let i = open(&mut SliceSource(&g)).unwrap();
        Drawer::new().draw(&mut SliceSource(&g), &i, &v, |_| {})
    };
    // First record's length beyond the payload.
    let mut g = f.clone();
    g[36 + 1] = 0xFF;
    g[36 + 2] = 0xFF;
    assert_eq!(
        try_draw(g),
        Err(Error::Record),
        "longer than the reader accepts"
    );
    // Within the reader's limit but past the end of the payload: the last
    // (label) record claims more bytes than are left.
    let mut g = f.clone();
    let last = last_record_at(&g);
    g[last + 1] = 0x00;
    g[last + 2] = 0x03;
    assert_eq!(try_draw(g), Err(Error::Record));
    // A line record with a byte left over after its points.
    let mut g = f.clone();
    let mut h = g[..36 + 3 + usize::from(g[37])].to_vec();
    h[37] += 1;
    h.push(0);
    h.extend_from_slice(&g[36 + 3 + usize::from(g[37])..]);
    let pl = u32::from_le_bytes(h[32..36].try_into().unwrap()) + 1;
    h[32..36].copy_from_slice(&pl.to_le_bytes());
    assert_eq!(try_draw(h), Err(Error::Record));
    g.clear();
    // A label whose text length byte disagrees with its record.
    let mut g = f.clone();
    let last = last_record_at(&g);
    g[last + 3 + 5] -= 1;
    assert_eq!(try_draw(g), Err(Error::Record));
    // First record: line with an unknown kind.
    let mut g = f.clone();
    g[36 + 3] = 9;
    assert_eq!(try_draw(g), Err(Error::Record));
    // Record count in the header that the payload does not have.
    let mut g = f.clone();
    g[28] = g[28].wrapping_add(1);
    assert_eq!(try_draw(g), Err(Error::Record));
}

/// Offset of the last record's frame in a file made by `map_file`.
fn last_record_at(f: &[u8]) -> usize {
    let end = 36 + u32::from_le_bytes(f[32..36].try_into().unwrap()) as usize;
    let mut at = 36;
    loop {
        let next = at + 3 + usize::from(u16::from_le_bytes([f[at + 1], f[at + 2]]));
        if next >= end {
            return at;
        }
        at = next;
    }
}

struct Counting<'a> {
    data: &'a [u8],
    reads: usize,
}
impl Source for Counting<'_> {
    fn len(&self) -> u32 {
        self.data.len() as u32
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
        self.reads += 1;
        SliceSource(self.data).read(offset, buf)
    }
}

#[test]
fn a_map_for_somewhere_else_is_not_read_and_the_right_one_is_picked() {
    let f = map_file();
    let i = info(&f);
    let far = View::new(10_000_000, 10_000_000, 4, 400, 400).unwrap();
    let mut src = Counting { data: &f, reads: 0 };
    let mut n = 0;
    Drawer::new().draw(&mut src, &i, &far, |_| n += 1).unwrap();
    assert_eq!((n, src.reads), (0, 0), "nothing drawn, nothing read");
    // The right file at a position, among several.
    let local = i;
    let wide = Info {
        min_lat_e6: 40_000_000,
        min_lon_e6: -75_000_000,
        max_lat_e6: 44_000_000,
        max_lon_e6: -68_000_000,
        ..i
    };
    let elsewhere = Info {
        min_lat_e6: 10_000_000,
        min_lon_e6: 10_000_000,
        max_lat_e6: 11_000_000,
        max_lon_e6: 11_000_000,
        ..i
    };
    let files = [Some(wide), None, Some(elsewhere), Some(local)];
    assert_eq!(
        pick(&files, 42_005_000, -70_995_000),
        Some(3),
        "the smaller map that covers the position"
    );
    assert_eq!(
        pick(&files, 41_000_000, -72_000_000),
        Some(0),
        "only the wide one covers it"
    );
    assert_eq!(pick(&files, -30_000_000, 100_000_000), None);
    assert_eq!(pick(&[], 0, 0), None);
}

#[test]
fn the_drawer_stays_inside_its_memory_budget() {
    // The whole working memory of the reader: a 256-byte read-ahead, one
    // 1024-byte record and a few counters. Written down in docs/MAP_FORMAT.md.
    let size = std::mem::size_of::<Drawer>();
    assert!((1280..=1360).contains(&size), "Drawer is {size} bytes");
}
