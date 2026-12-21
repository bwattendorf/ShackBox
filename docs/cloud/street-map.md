# cloud/street-map: tiled offline street maps

Cloud session, 2026-12-21. Branch `cloud/street-map` (not merged). For the
Ideas item "APRS offline street map behind the radar" and Bruce's task of
2026-12-21: "a PC tool that turns OpenStreetMap extracts (ODbL; credit it)
into small tiles for the SD card (roads, towns, coastline), plus a library
tile reader with a fixed-size, caller-lent buffer". All test data is made up
(open water at 30 N 40 W and 20 N 50 W); no real position, address or OSM
data is in the repository. Nothing here ran on a radio.

## Design: version 2 of the existing format, not a new one

The map format (docs/MAP_FORMAT.md), the baker (tools/mapbake), the reader
(crates/mapfile) and the browser converter (web/mapmake.*) already existed.
What they could not do is a large area: a version 1 file has one CRC over
everything, so opening it reads the whole file, and every redraw walks every
record. On the made-up 1 x 1 degree test area (8,000 km of road) that is
969 KB read at open and 969 KB walked per redraw, at any zoom.

So "small tiles" was **not** already satisfied, and I added it to the same
format as **version 2** rather than starting a second format:

- Same 16-bit grid, same line and label records (the reader shares their
  code). New: a 136-byte header with its own CRC, up to four zoom levels, an
  index (offset + CRC-32 per tile), and the tiles.
- Opening reads only the header and index (each CRC-checked). Drawing picks
  the level for the window's metres per pixel and reads only the tiles the
  window touches; each tile's CRC is checked before any of it is drawn.
- Coarser levels drop kinds (minor roads from 16 m/px, then water, then
  major roads) and labels (hamlets, villages, towns) and simplify lines
  (Douglas-Peucker, 8 / 64 / 512 m). Lines are simplified first, then cut at
  tile edges with the same arithmetic from both sides, so tiles join exactly.
- New line kind 4, **coastline** (`natural=coastline`, direction kept: land
  on the left), version 2 only. Labels get ranks: 2 city, 3 town, 4 village,
  5 hamlet (0 stays "place" for version 1; 1 is left for the attribution
  proposal Bruce has not decided).
- The **credit** text ("(c) OpenStreetMap contributors") is stored in the
  header, is required by the reader, and is reported for version 1 files too.
- Version 1 files still open and draw through the new reader, byte-for-byte
  the same items as the old `Drawer`. The old version 1 reader refuses a
  version 2 file with `Version` (-3 in C). `mapbake` without `--tiles` still
  writes version 1, byte-identical to before (the browser page's golden tests
  depend on that).

### Tile size choice

Level 0 tiles aim at 2 km a side (rounded to a power of two in grid units:
2.3 km on the 10-microdegree grid, 1.8 km on the 16-microdegree grid of a
1-degree area). A 480 x 272 window at 4 m/px is 1.9 x 1.1 km, so it touches
1 to 4 tiles (6 when it straddles corners); the largest street-scale window
level 0 serves (15 m/px, 7.2 x 4.1 km) touches up to about 20. Smaller tiles
would mean more index entries and more reads per window; larger ones more
unused bytes read in dense towns (the densest made-up tile is already
6.8 KB). Level 1: 8 km, level 2: 64 km, level 3: the whole area.

## Built

- `crates/mapfile/src/tiles.rs`: `open_map` (either version), `Map` (bounds,
  levels, credit), `TileReader::new(&mut [u8])` (caller-lent work area, at
  least `MIN_WORK` = 1280 bytes: 1024 for a record, the rest read-ahead),
  `draw` (returns `Stats`: level, tiles, bytes, reads), `verify` (every tile).
  no_std, no allocation, no static memory, no panics.
- `crates/mapfile/src/lib.rs`: `Kind::Coastline`; the record code is shared
  (version 1 still refuses kind 4).
- `tools/mapbake/src/tiled.rs`: `bake_tiled(osm, area, step, &TileOptions)`
  (levels, tolerances, kinds, labels, credit all settable; defaults as in
  MAP_FORMAT.md), records split by points and by bytes (see "Noticed"), and
  `summary` / `tile_sizes` for the measurements.
- `tools/mapbake/src/pbf.rs`: .osm.pbf input for the PC tool, ported from
  our own web/osmpbf.js (MIT); zlib via `miniz_oxide` (MIT/Zlib/Apache-2.0,
  already in the workspace for xara-arq). Read twice, block by block: first
  the kept ways (and the node ids they need), then only those nodes and the
  place names, so a state needs memory for its roads, not its buildings.
- `mapbake --tiles` (CLI): XML or .pbf by file name; prints each level's
  tile count and sizes and the bake time.
- C interface (`shackbox_mapfile.h`): `sbx_mapfile_work_min`,
  `sbx_mapfile_open2`, `sbx_mapfile_pick2`, `sbx_mapfile_level`,
  `sbx_mapfile_draw_in`, `sbx_mapfile_verify_in`, `struct sbx_mapinfo2`
  (132 bytes, integers only), `struct sbx_mapstats`, `SBX_MAP_COAST`,
  `SBX_MAP_LABEL_*`. The three version 1 calls are unchanged.

## Measured (all ran on 2026-12-21, on this container's PC, x86-64)

Made-up test area (tests/ocean.osm, 6.6 x 6.7 km, 10-microdegree grid):
5,978 bytes as version 2 (index 128 B; level 0: 3 x 3 tiles, median 449 B,
max 1,068 B), 4,189 bytes as version 1.

Made-up "state" (1 x 1 degree at 20 N 50 W, generated in the scratchpad,
not committed: 25 towns with street grids, a rural road mesh, two highways,
four rivers, a coast; 493,000 nodes, about 8,000 km of road; 36 MB of XML,
545 KB as .pbf):

| | version 1 | version 2 |
|---|---|---|
| file | 969,130 B | 1,110,440 B (index 32,872 B) |
| level 0 (1.8 km tiles, 62 x 62) | | 2,688 tiles with data, median 214 B, max 6,801 B, 1,043,573 B |
| level 1 (7.3 km, 16 x 16) | | 225 tiles, median 83 B, max 396 B, 26,802 B |
| level 2 (58 km, 2 x 2) | | 4 tiles, median 1,854 B, max 1,877 B |
| level 3 (whole area) | | 1 tile, 335 B |
| bake from XML | 0.29 s (pbf) | 1.15 s, 87 MB peak memory |
| bake from .pbf | | 0.29 s, 68 MB peak memory (same bytes as from XML) |

What one 480 x 272 redraw over a made-up town reads (ignored test
`measure_reads_for_a_window`, `SBX_MAP=... SBX_AT=...`):

| scale | level | tiles | tile bytes | reads, 1,280 B work | reads, 8 KB work |
|---|---|---|---|---|---|
| 2 m/px | 0 | 2 | 10,933 | 90 | 4 |
| 4 m/px | 0 | 6 | 19,524 | 164 | 12 |
| 15 m/px | 0 | 15 | 21,338 | 185 | 30 |
| 16 m/px | 1 | 1 | 275 | 5 | 2 |
| 127 m/px | 1 | 32 | 4,218 | 79 | 64 |
| 500 m/px | 2 | 4 | 6,722 | 62 | 8 |
| 2000 m/px | 3 | 1 | 335 | 5 | 2 |

Version 1 of the same area walks 969 KB on every redraw.

**Reader memory on the ARM build** (armv7a-none-eabihf, `llvm-nm`): the new
calls use **no static memory**; the work area is whatever the caller lends
(1,280 bytes minimum; 4 to 8 KB recommended so a typical tile is read
once). The old version 1 `D` buffer (1,288 B .bss) is still there for the old
calls. **Stack** (frame sizes read from the ARM disassembly, not measured
running): `sbx_mapfile_draw_in` and everything below it about 0.9 KB plus the
firmware's callbacks; `sbx_mapfile_open2` about 1.2 KB (1.6 KB for a version 1
file, which goes through the old open).

**Card space for a real US state: an estimate, not measured.** The made-up
area costs about 130 bytes per km of road at level 0 with nodes every 15-20 m,
plus about 5 % for the other levels and the index. OpenStreetMap holds more
than the public road network (service roads, tracks), so take the road length
as 1.5-2 times the public figure. Rhode Island (about 10,000 km of public
road): roughly 2-4 MB. A large state (several hundred thousand km): tens of
MB to over 100 MB. Real node spacing, names and shapes will move this either
way; nobody has baked a real extract yet.

**Precision across a large state.** The grid is 16 bits across the file's
longer side, so a 10-degree state gets a step of about 154 microdegrees
(17 m): visibly coarse at street scale. Make several files (e.g. per region
or county group, 1-2 degrees each, 2-3 m steps); the radio already picks the
smallest file that covers the position.

## Tested (all ran on 2026-12-21)

`tools/mapbake/tests/tiled.rs` (23 tests, plus 1 ignored measurement):

- An independent decoder written from the format description reads the
  golden file: header and index CRCs, every tile's CRC, every record.
- Every point lies inside its tile; every cut end on a tile edge has a
  partner piece in another tile (more than 10 cuts in the fixture).
- Coarser levels hold fewer points (the primary road alone at least halves
  from level 0 to 1), the expected kinds and the expected label ranks.
- Simplification: every level-0 point of the winding road is within the
  tolerance (+1 unit) of the level-1 line.
- Projection: every drawn segment end lies within 1.5 px of the source
  polylines projected straight from the XML's lat/lon (two scales); all
  segments inside the window.
- Level 0 paints the same pixels (within 1 px) and the same labels as the
  version 1 file of the same extract.
- Levels follow the scale at every threshold (15/16, 127/128, 1024 m/px);
  a corner street view reads at most 2 tiles; the whole area at 12 m/px
  reads exactly the tiles with data.
- A minimum work area and a 64 KB one draw the same items; the bigger one
  with fewer reads; 1,279 bytes is refused.
- Every byte flipped (two bits each) is refused by open + verify; every
  header and index byte flipped is refused by open alone; every flipped
  byte in a level-0 tile is a CRC error when drawn; every truncation and an
  extra byte are refused.
- 6,000 random damages with all CRCs rewritten (so the structure checks are
  reached), drawn at six scales and verified with random work sizes: never a
  panic (more than 1,000 refused and more than 100 accepted, as asserted).
- A source that stops reading part way: `Short`, never a panic.
- Version 1: opens, draws exactly as the old `Drawer`, verifies; version 3
  is refused; a version 1 file with kind 4 is refused; the version 1 baker
  leaves the coast out, the version 2 one draws it.
- .osm.pbf: the made-up area and the old fixture, each as zlib/dense and
  raw/plain .pbf, bake byte-identical version 1 and version 2 files to their
  XML. Every truncation and every flipped byte of a .pbf: an error or a
  sound result, never a panic (more than half refused).
- Bad options (empty, long or non-ASCII credit, 0 or 5 levels, level 0 not
  at 0 m/px, thresholds not rising, unknown kind bits, NaN tolerance), an
  empty area and an inverted one are refused.
- A 240-point line with 10-degree jumps is split into records that fit,
  sharing end points.
- Mutants killed: no index CRC check (the open-alone test), no tile CRC
  check (two tests), reading all tiles (the window test), no
  simplification (the levels test).

Also: `crates/shackbox-ffi` unit test through the C callbacks (both
versions, pick, levels, lent memory too small or missing, damaged tile);
`crates/shackbox-ffi/c/test_mapfile.c` (`make test_mapfile`: struct size
132, open, verify, draw at two scales, fewer reads with more work, damaged
tile refused only when its level is drawn, damaged index refused at open).

Workspace checks: see the end of this file.

## Not done / for the laptop session

1. **The firmware map screen** (firmware/, not touched here): list
   `\SHACKBOX\MAPS\*.O7M`, `sbx_mapfile_open2` each at start (header and
   index only: cheap), run `sbx_mapfile_verify_in` once in the background for
   a file not seen before (it reads the whole file), `sbx_mapfile_pick2` by
   GPS position, then on every redraw `sbx_map_set_view` and
   `sbx_mapfile_draw_in` with a work area lent from the heap while the APRS
   page is open (4-8 KB suggested). Draw kinds with different widths and
   colours (coast and water blue), labels by rank when they crowd, the
   stations on top, and **always the credit text from `info.credit`** in a
   corner. On -5 (a damaged tile) keep what was drawn, show "map damaged",
   and do not loop on it. Pan by touch, zoom by the MAIN dial, recentre.
   Check time per redraw on the Cortex-A9 and the SD card (not measured).
2. **The browser page** (web/mapmake.*) still makes version 1 only. Either
   port `bake_tiled` to it (and extend web/o7map.js to read version 2), or
   point users with big areas to `mapbake --tiles`. Not done here; its
   golden tests still pass unchanged because mapbake's version 1 output did
   not change.
3. `ic705_update.py` does not take `SHACKBOX/MAPS/NAME.O7M` yet (as
   cloud/map-pbf noted).
4. A real extract: bake a small state from a real .osm.pbf on the laptop
   and compare sizes with the estimate above; check the 16-bit grid
   precision there.
5. Not built: filled land and water (joined coastlines and multipolygon
   relations), road names, the attribution label kind (Bruce decides).
6. Real OSM `natural=coastline` ways are cut at the area edge like any line;
   that is all a line map needs. Joining them into land polygons would need
   the whole coast and is left out.

## Fixed on the way

- The tiled baker broke a line into a new run wherever float rounding made
  a segment's computed end (`a + (b - a) * 1.0`) differ from the next
  segment's start: right pictures, but many more records. Found by
  `lines_with_long_jumps_split_into_records_that_fit` (120 records instead of
  2); ends are now taken exactly. The made-up files above came out the same
  bytes before and after (the rounding is rare), so the measurements stand.

## Noticed, not fixed

- Version 1's `put_line` (tools/mapbake/src/lib.rs) splits lines only by
  point count and has just a `debug_assert` for the 1024-byte record limit:
  a line of up to 250 points with many jumps of 8,192+ grid units would write
  a record the reader refuses (the whole file then fails). Unlikely with real
  roads; the version 2 writer splits by bytes too (tested). Changing version 1
  would change mapbake's version 1 bytes, which the browser page must match,
  so it is left for a separate change.
- `mapbake`'s main.rs indexes its argument list after checking its length
  (unchanged behaviour).

## Workspace checks (2026-12-21, this branch, commit c8ec04d0)

- `cargo test --workspace --release --no-fail-fast`: 2035 passed, 0 failed,
  32 ignored.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build --release --target armv7a-none-eabihf -p shackbox-ffi`:
  builds; the new calls add no static memory (`llvm-nm`), the old version 1
  buffer is 1,288 B.
- C tests (`crates/shackbox-ffi/c`): 53 programs pass, including the new
  `test_mapfile`, and `test_tx_only_size` passes. **Not run:** `test_host`,
  `test_wspr`, `test_ft8`, `test_rtty`, `test_hell`, `test_fmhell`,
  `test_ardop`, `test_ft4tx`: they need Open705's `modes.h` (a clone of
  va3bpf/Open705 next to the repo), which this session did not have; none of
  them touch the map code.
- Node tests in web/test (fieldday, hamclock, mapmake, o7map, webmic,
  webptt): all pass; mapmake still matches mapbake's version 1 bytes.
- Not run: `cargo fmt --check` (mapbake's older files are not in default
  rustfmt style), anything on a radio.
