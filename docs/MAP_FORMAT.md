# Map file format (versions 1 and 2)

A baked street map of one area, made on a PC by `tools/mapbake` from
OpenStreetMap data and read by `crates/mapfile` on the radio (C interface
`shackbox_mapfile.h`). Several files can sit on the SD card; the smallest one
that covers the GPS position is used. Everything is little-endian.

Version 1 (below) is one run of records with one CRC: the reader checks the
whole file when it opens it and walks every record on every redraw, which
suits a few kilometres. Version 2 (further down, "Version 2: tiles") puts the
same records into tiles at up to four zoom levels, with a CRC per tile, so a
statewide file is opened by reading its header and index and drawn by reading
only the tiles in the window. `mapbake --tiles` makes version 2;
`sbx_mapfile_open2` / `sbx_mapfile_draw_in` read both.

The data is (c) OpenStreetMap contributors, ODbL. Any screen that shows it
must say "(c) OpenStreetMap contributors". The format and the tools are MIT.

## Layout

```
header   36 bytes
payload  payload_len bytes: records
trailer   4 bytes: CRC-32 of header + payload
```

The file size must be exactly 36 + payload_len + 4.

### Header

| offset | size | field |
|---|---|---|
| 0 | 4 | magic `O7MP` |
| 4 | 1 | version (1) |
| 5 | 3 | reserved, zero |
| 8 | 4 | min latitude, microdegrees, i32 |
| 12 | 4 | min longitude, i32 |
| 16 | 4 | max latitude, i32 |
| 20 | 4 | max longitude, i32 |
| 24 | 4 | step: microdegrees per grid unit, 1..=100000 |
| 28 | 4 | record count |
| 32 | 4 | payload length |

Latitudes are within +-90, longitudes within +-180, minima below maxima. An
area is not allowed to cross the date line (make two files).

### The grid

A point is a pair (x, y) of 0..=65535. Its position is
`lat = min_lat + y * step`, `lon = min_lon + x * step` (x east, y north). The
tool picks the step so the area fits: 10 microdegrees (about 1.1 m) for a
few kilometres, coarser for a larger area (`span / 65000`, at least 10).

### Records

Each record is `type u8`, `length u16`, then `length` bytes. A reader skips a
type it does not know. The length is at most 1024. The records must fill the
payload exactly and their number must equal the header's count.

**Line** (type 1): `kind u8`, `points u16` (2..=250), then the points as
variable-length numbers: the first point's x and y as they are, every later
point as the difference from the one before, zigzag coded (`(d << 1) ^ (d >> 63)`).
A variable-length number is 7 bits a byte, low bits first, the top bit set
on every byte but the last (at most 5 bytes). Nothing may follow the last
point. A way with more than 250 points is split into several records that
share an end point. Kinds: 0 minor road (residential, unclassified, living
street, service, track), 1 major road (primary, secondary, tertiary and
their links), 2 highway (motorway, trunk and links), 3 water (rivers,
canals, lake outlines). Footpaths, buildings and everything else are left out.

**Label** (type 2): `kind u8` (0 = a place: city, town, village, hamlet),
`x u16`, `y u16`, `length u8` (at most 32), then that many bytes of printable
ASCII (0x20..0x7E). Names with other characters lose them.

### Checks a reader must make

Refuse the file (an error, never a crash) for: a size under 40 bytes, a bad
magic, an unknown version, nonzero reserved bytes, bounds out of range or
inverted, a step of 0 or over 100000, a size that is not 36 + payload + 4, a
CRC that does not match, a record that runs past the payload or is longer than
1024 bytes, a line with a bad kind or fewer than 2 or more than 250 points, a
number that does not end in 5 bytes, a point outside 0..=65535, bytes left
over in a record, a label whose length disagrees with its record, or a record
count that does not match.

## Drawing

`sbx_mapfile_draw` projects each point with the same equirectangular window
as the station map (`sbx_map_set_view`, metres per pixel), clips each
segment to the window (Cohen-Sutherland) and hands it to the callback in
pixels. A file whose area does not touch the window is not read at all.

## Memory

The reader's whole working memory is one 256-byte read-ahead, one 1024-byte
record and a few counters: 1288 bytes of `.bss` on the ARM build (measured
with `nm`). It does not hold the map: lines are drawn as they are read, so the
file size is not limited by RAM. Time was not measured on the radio.

## Version 2: tiles

Made by `mapbake --tiles` (`tools/mapbake/src/tiled.rs`), read by
`crates/mapfile/src/tiles.rs`. The grid (16-bit x and y, `step`
microdegrees a unit) and the records (line type 1, label type 2, same
layout) are version 1's. What changes: the records are grouped into square
tiles, at up to four zoom levels, and every part has its own CRC-32.

```
header  136 bytes (its own CRC)
index   for each level: (tiles + 1) entries of 8 bytes (CRC over all of it)
data    the tiles, level by level, row by row (south to north), west to east
```

The file size must be exactly 136 + index length + data length. There is
no trailer.

### Header

| offset | size | field |
|---|---|---|
| 0 | 4 | magic `O7MP` |
| 4 | 1 | version (2) |
| 5 | 1 | levels in use, 1..=4 |
| 6 | 1 | credit length, 1..=64 |
| 7 | 1 | reserved, zero |
| 8 | 16 | min lat, min lon, max lat, max lon (i32 microdegrees, as version 1) |
| 24 | 4 | step, 1..=100000 |
| 28 | 4 | data length in bytes |
| 32 | 32 | four level entries of 8 bytes (below); unused entries all zero |
| 64 | 64 | credit text, printable ASCII, then zeros |
| 128 | 4 | CRC-32 of the whole index |
| 132 | 4 | CRC-32 of bytes 0..132 |

A **level entry**: `min_m_per_px u32` (the level is used for windows of at
least this many metres per pixel; level 0 must say 0, later levels strictly
more), `shift u8` (a tile is `1 << shift` grid units on a side, 8..=16, never
smaller than the level before), `kinds u8` (bit n set: line kind n may appear;
bits 5..7 zero), `labels u8` (bit n set: label kind n may appear; bits 6..7
zero), a zero byte. The two masks tell the caller what the level holds (for
example that minor roads are not drawn from 16 m/px); the reader does not
enforce them.

The **credit** is the text the screen must show with the map. `mapbake`
writes "(c) OpenStreetMap contributors" (ODbL); the reader refuses a file
without one. Version 1 files carry none; the reader reports that same text
for them.

### Tiles and the index

For a level with `shift` s, the area is `ux = min(65535, ceil((max_lon -
min_lon) / step))` units across and `uy` (same for latitude) up; it has
`nx = (ux >> s) + 1` by `ny = (uy >> s) + 1` tiles. Tile (tx, ty) covers grid
x from `tx << s` to `(tx + 1) << s` and y likewise, edges included; its index
is `ty * nx + tx` (row 0 is the south edge).

An index entry is `offset u32` (from the start of the data) and `crc u32`
(CRC-32 of the tile's bytes). Each level has one entry per tile and then one
more (the sentinel, CRC 0) whose offset ends the last tile: tile i is
`offset[i] .. offset[i+1]`. Levels follow each other in the index and in the
data: the first entry is 0, each level's first entry equals the sentinel of
the level before, offsets never go back, and the last sentinel is the data
length. An empty tile has equal offsets and CRC 0.

A tile holds whole records (no count; they fill the tile exactly). Every
point of a line lies inside its tile (edges included): a line that crosses
an edge is cut there, and both pieces carry the same, rounded cut point, so
neighbouring tiles join without a gap. A label sits in the tile that holds
its point.

**Line kinds** are version 1's plus **4, coastline** (OpenStreetMap
`natural=coastline`, land on the left of the line's direction, as drawn
by OpenStreetMap; joined coasts and filled land are not made). A version 1
file holding kind 4 is refused.

**Label kinds**: 0 a place of no stated size (version 1's meaning), 1
reserved (the attribution proposal below), 2 city, 3 town, 4 village, 5
hamlet. Use them to choose which names to show when they crowd.

### What the reader checks

At open: size at least 136, magic, version, header CRC, levels 1..=4,
credit length 1..=64 and printable with zero padding, reserved bytes zero,
bounds and step as version 1, each level entry as above and unused ones zero,
the exact file size, the index CRC, offsets in order and inside the data,
empty tiles and sentinels with CRC 0, each level starting where the one
before ended. When it reads a tile: offsets inside the data, the tile's CRC
**before any of it is drawn**, and every record as version 1 does. A full
check (`verify`, `sbx_mapfile_verify_in`) reads every tile once.

### Drawing

The reader picks the level for the window's metres per pixel (the last
whose `min_m_per_px` it reaches), turns the window into grid units (one unit
wider each side), and reads the tiles in that range, west to east, south to
north; each tile is checked, then drawn as in version 1 (projected and
clipped to the window). A window across the date line reads every tile of the
level.

### Levels `mapbake --tiles` makes

The screen is 480 x 272. Tile sides are chosen in metres and rounded to a
power of two in grid units.

| level | from | tile | lines | labels | simplified to |
|---|---|---|---|---|---|
| 0 | 0 m/px | about 2 km | all kinds | city, town, village, hamlet | not simplified |
| 1 | 16 m/px | about 8 km | major roads, highways, water, coast | city, town, village | 8 m (half a pixel) |
| 2 | 128 m/px | about 64 km | major roads, highways, coast | city, town | 64 m |
| 3 | 1024 m/px | the whole area (65536 units) | highways, coast | city | 512 m |

Simplification is Douglas-Peucker on each line (in grid units), done before
the lines are cut at tile edges, so the coarse levels stay seamless.

### Memory

The reader holds nothing between calls; the caller lends the working memory
for each draw: at least 1280 bytes (one 1024-byte record and a 256-byte
read-ahead); more makes the read-ahead bigger, and a tile that fits is read
from the card once instead of twice (once for the CRC, once to draw).
Measured on a made-up file (docs/cloud/street-map.md): a street-scale window
read 2 to 15 tiles and at most 21.3 KB, in 164 reads with 1280 bytes of work and
12 with 8 KB. The ARM stack below `sbx_mapfile_draw_in` is about 0.9 KB plus
the caller's callbacks, `sbx_mapfile_open2` about 1.2 KB (1.6 KB for a
version 1 file) (frame sizes read
from the ARM disassembly, not measured running). The old version 1 calls
keep their 1288 bytes of static memory.

## Making a file

1. Get an OpenStreetMap extract of the area and keep its licence: an
   .osm.pbf from a regional extract service, or XML (the Overpass API, JOSM).
2. `cargo run --release -p mapbake -- --tiles area.osm.pbf area.o7m --bbox MIN_LAT MIN_LON MAX_LAT MAX_LON`
   (or `LAT LON RADIUS_KM` instead of `--bbox ...`; without `--tiles`, a
   version 1 file). The tool prints each level's tile count and sizes.
3. Copy the file to the card (`\SHACKBOX\MAPS`).

The tool reads `<node>`, `<way>` and `<tag>` elements of XML, and the nodes
and ways of .osm.pbf (zlib or uncompressed blocks; read twice, block by block,
keeping only the kept ways' nodes). It does not fetch anything and does not
take relations (so large lakes made of relations are missing; their outlines
drawn as ways are there). Both inputs bake the same bytes.

## Making a file in the browser (version 1 only)

`web/mapmake.html` (with `web/osmpbf.js` and `web/mapmake.js`) does the same
from OpenStreetMap's .osm.pbf extracts (e.g. a US state from an extract
service), in the browser, nothing uploaded; several extracts can be merged
into one file. It makes version 1 files only (not tiled, no coastline);
for a large area use `mapbake --tiles`. For the same data and area its bytes
are mapbake's version 1
(`web/test/mapmake.test.js`). It can add the credit "(c) OpenStreetMap
contributors" as one more place label (kind 0) at grid (0, 0), the area's
south-west corner, as the last record; mapbake does not.

## Proposal (not part of version 1): an attribution label

A label kind 1 for the data's credit: the same layout as a place label, but
a reader shows its text in a corner of the screen instead of at (x, y), and
never hides it behind crowded stations. Version 1 readers (crates/mapfile,
web/o7map.js) already accept any label kind and pass it on, so files with it
would still open; until the radio's map screen draws kind 1 that way, the
map maker keeps writing the credit as a kind 0 label. Not adopted: Bruce
decides.

## What is not covered

Areas filled with colour (coastlines are lines; land and sea are not filled), one-way or bridge marks, house numbers, road
names, elevation, anything over the date line. Map downloads over the air,
routing and satellite pictures are out of scope.
