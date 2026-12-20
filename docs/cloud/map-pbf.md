# cloud/map-pbf: street maps from .osm.pbf in the browser

Cloud session, 2026-12-20. Branch `cloud/map-pbf` (not merged). For the
Ideas item "APRS offline street map behind the radar", part "Getting maps".

## Built

- `web/osmpbf.js`: a streaming .osm.pbf reader written from the OpenStreetMap
  wiki's "PBF Format" page (see docs/PROVENANCE.md). Our own protobuf decoder
  and our own zlib/deflate inflater (used when the browser has no
  `DecompressionStream`, and in tests). Reads one block at a time from a
  chunk stream (`File.stream()`, `fs.createReadStream`, or a Uint8Array);
  dense and plain nodes, ways, tags; relations and changesets skipped (as
  mapbake does). Refuses with an `Error("pbf: ...")`: cut files, blocks over
  the format's 32 MiB, headers over 64 KiB, lzma/bzip2/lz4/zstd blocks (says
  so), history files and unknown required features, bad varints, bad string
  indices, zlib data of the wrong size or Adler-32.
- `web/mapmake.js`: tools/mapbake's rules (roads in 3 classes, water, place
  names; clipping, grid, rounding, 250-point split) ported step for step, in
  three passes (ways -> needed node ids; nodes -> their positions and the
  place names; ways -> records). Area as a box or a point and radius; grid
  step as mapbake picks it or given. Several extracts merge into one file
  (a way or place in more than one extract is taken from the first). An
  optional credit label "(c) OpenStreetMap contributors" (a kind 0 label at
  the area's south-west corner, last record; the format has no attribution
  record, so docs/MAP_FORMAT.md now has a *proposal* for a kind 1, not
  adopted). `maxNodes` (default 20 million) refuses an extract whose kept
  roads need more node positions than a browser should hold.
- `web/mapmake.html`: the three-step page (1 download your state's extract,
  link to Geofabrik only; 2 drop it, pick the area, the box filled from the
  extract's own header; 3 save the file, copy to `\SHACKBOX\MAPS`), progress,
  output size, area covered in km, grid step in metres, a preview drawn with
  web/o7map.js, the ODbL credit and licence note on the page. No outside
  scripts or fonts; light and dark.

## Tested (all ran on 2026-12-20)

- `node --expose-gc web/test/mapmake.test.js`: 12 tests, all pass.
  - Byte-identical to `mapbake --bbox` (built by the test with cargo) for
    tools/mapbake/tests/fixture.osm in six areas (incl. mapbake's own step, a
    box cutting every road, a box with nothing in it: both refuse), each in
    five encodings (zlib or raw blocks, dense or plain nodes, 2-3 entities a
    block, 1- and 7-byte chunks, browser and own inflater), plus a lat_offset
    file; and for six random made-up extracts (300 ways, some 700 points
    long, repeated nodes, missing nodes, kept and dropped tags, place names
    with non-ASCII, quotes, `&`, `<` and over 32 characters) in four areas
    each. The .osm.pbf files are written by our own test encoder
    (web/test/pbfwrite.js, field numbers typed from the wiki independently
    of the reader).
  - Clipping: a road crossing the area with no node inside gives exactly
    the cut segment; every point of every file is on the 16-bit grid.
  - Merge: two overlapping extracts (shared ways and places) give the same
    lines and labels as the whole; an extract merged with itself gives
    mapbake's bytes.
  - Every truncation of a zlib and a raw file is an error (cuts between
    blocks, which are valid shorter files, excepted); every flipped byte
    ends in a "pbf:"/"map maker:" error or a sound map file, never another
    exception or a hang; in zlib data nearly every flip is refused.
  - Specific bad files: header lengths 0 and huge, a 40 MiB block, lzma,
    HistoricalInformation, an unknown required feature, an 11-byte varint, a
    string index past the table, zlib bigger and smaller than stated (both
    inflaters), inverted and off-globe areas.
  - Own inflater against node's zlib: 60 random buffers up to 200 kB at
    levels 0, 1, 6, 9 and fixed-Huffman strategy.
  - Memory: a generated 32.8 MB-a-pass stream (5.1 million building nodes
    and 640 thousand building ways plus one road, produced block by block so
    the test never holds it) read three times: memory kept after each block
    (after a forced GC) did not grow (0.0 MB). This does not count the
    working memory of the block being read (at most one 32 MiB block plus its
    decoded arrays).
  - web/o7map.js reads every file made in the tests.
- `cargo test -p mapbake` incl. `tools/mapbake/tests/mapmake_golden.rs`: the
  page's files for the fixture (`web/test/golden/*.o7m`) read and drawn by
  crates/mapfile; the plain one equals `bake()` byte for byte, the credit one
  has the same segments plus the credit label.
- `node web/test/o7map.test.js web/test/golden/fixture.o7m`: passes.
- The page in headless Chromium (`node web/test/mapmake_browser.js [dir]`,
  needs Playwright): a made-up 4.6 MB .osm.pbf (1.3 million nodes, 400
  thousand ways, mostly buildings) dropped on the page; the box filled from
  its header; baked in **1.3 s** (click to result, including the preview)
  with the JS heap at **30 MB** peak (3.9 MB before); the bytes equal
  mapmake.js in node; no page errors; screenshots at 1000 px and 390 px
  wide read and look right. Node timing for a 4.8 MB random extract: 0.66 s
  with DecompressionStream, 1.2 s with our own inflater.
- Workspace: see the end of this file.

## Not tested

- A real Geofabrik extract or any real OpenStreetMap .pbf (none in this
  container; network to download one not used). Real files use features the
  synthetic ones may not (e.g. `Sort.Type_then_ID` as an *optional* feature,
  which is accepted; `LocationsOnWays` positions are ignored, refs are used).
  First thing for the laptop: drop a small state (Rhode Island) and compare
  with mapbake on an XML export of the same area if one is at hand.
- Time and memory for a whole state. Estimate (not measured): about 24 bytes
  for each node of a kept road or water way (ids and positions as
  Float64Array), up to about twice that while sorting, plus a JS Map for way
  ids when merging. For a state with ~10 million road nodes that is roughly
  250-500 MB: a desktop browser should manage, a phone may not; `maxNodes`
  refuses past 20 million with a message instead of crashing the tab.
- Safari/Firefox (only Chromium ran). Safari's `File.stream()` is not
  async-iterable; osmpbf.js uses `getReader()` for that case, untested there.
- A radius area may differ from mapbake's by a microdegree on some
  platforms (`Math.cos` vs Rust's cos); a box cannot. Not seen in tests.
- The map on a radio (there is no map screen in the firmware yet).

## For the laptop session (I did not touch site/, firmware/ or CLAUDE.md)

1. Copy `web/mapmake.html`, `web/mapmake.js`, `web/osmpbf.js` and
   `web/o7map.js` into site/ (e.g. `site/maps/`), link it from the home page
   and the workbench item, and match the site's header/theme if wanted (the
   page has its own light/dark tokens and no outside files).
2. `firmware/tools/ic705_update.py` does not take `SHACKBOX/MAPS/NAME.O7M`
   yet; the page shows that command marked "not yet". Add it next to
   `SHACKBOX/MORSE/*.TXT` (8.3 names, size checked), or change the page's
   step 3 text.
3. CI: run `node --expose-gc web/test/mapmake.test.js` (it builds mapbake
   with cargo); it takes about 25 s.

## Left

- The radio's map screen (LVGL drawing of crates/mapfile's segments and
  labels behind the radar, pan/zoom, the credit in a corner, files from
  `\SHACKBOX\MAPS`): firmware work, not started here.
- Relations (big lakes as multipolygons): mapbake does not take them either.
- Ready-made maps per state on the site (ODbL credit and offer of the data).
- The attribution label kind (proposal in docs/MAP_FORMAT.md): Bruce decides.

## Workspace checks (2026-12-20, this branch)

- `cargo test --workspace --release`: 1117 passed, 0 failed, 25 ignored.
- `cargo clippy --workspace --all-targets --release -- -D warnings`: clean
  (after naming two tuple types in mapmake_golden.rs).
- All node tests in web/test (hamclock, mapmake, o7map, webptt): pass.
- Not run: `cargo fmt --check` (mapbake's existing files are not in
  default rustfmt style; not changed here), the ARM build (nothing in
  crates/ changed).
