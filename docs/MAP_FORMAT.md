# Map file format (version 1)

A baked street map of one area, made on a PC by `tools/mapbake` from
OpenStreetMap data and read by `crates/mapfile` on the radio (C interface
`shackbox_mapfile.h`). Several files can sit on the SD card; the smallest one
that covers the GPS position is used. Everything is little-endian.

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

## Making a file

1. Get an OpenStreetMap XML extract of the area (the Overpass API, JOSM, or a
   regional extract cut with a tool of your choice) and keep its licence.
2. `cargo run --release -p mapbake -- area.osm park.o7m LAT LON RADIUS_KM`
3. Copy `park.o7m` to the card.

The tool reads `<node>`, `<way>` and `<tag>` elements and ignores the rest.
It does not fetch anything and does not take relations (so large lakes made
of relations are missing; their outlines drawn as ways are there).

## Making a file in the browser

`web/mapmake.html` (with `web/osmpbf.js` and `web/mapmake.js`) does the same
from OpenStreetMap's .osm.pbf extracts (e.g. a US state from an extract
service), in the browser, nothing uploaded; several extracts can be merged
into one file. For the same data and area its bytes are mapbake's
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

Areas filled with colour, one-way or bridge marks, house numbers, road
names, elevation, anything over the date line. Map downloads over the air,
routing and satellite pictures are out of scope.
