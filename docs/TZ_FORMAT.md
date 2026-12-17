# TZ.BIN: ShackBox's time-zone table

Status: made 2026-12-17 by a cloud session; PC-tested only.

`TZ.BIN` answers "what is the standard UTC offset here, and does this
place change its clocks, by which rule?" from a GPS position, for the
automatic UTC offset. It goes on the SD card (with the other data packs);
`crates/tz` reads it through read callbacks, a few hundred bytes a lookup.

## Layout (little-endian)

| Bytes | What |
|---|---|
| 6 | `SBXTZ1` |
| 2 | rows (1800) |
| 2 | columns (7200) |
| 2 | row height, 1/100 degree (10) |
| 2 | column width, 1/100 degree (5) |
| 1 | entries, n (at most 255) |
| 3 n | entries: standard offset (i16, minutes east of UTC), rule (u8) |
| 4 (rows + 1) | row offsets (u32), from the start of the runs; the last is the runs' length |
| ... | runs: each row, from 90 N southwards, is a list of (end column u16, exclusive; entry u8), from 180 W eastwards, the last ending at the column count |
| 4 | CRC-32 (IEEE, as zlib) of everything before it |

Row r covers latitudes 90 - 0.1 (r + 1) .. 90 - 0.1 r degrees; column c
covers longitudes -180 + 0.05 c .. -180 + 0.05 (c + 1).

Rules: 0 none, 1 US/Canada, 2 EU, 3 south-east Australia, 4 New
Zealand, 255 "changes its clocks by a rule not built in". The rules
themselves are in `crates/tz/src/rules.rs`.

## How it is made

`python3 -I tools/tzbake/tzbake.py ne_10m_time_zones.geojson
ne_50m_admin_0_countries.geojson ne_50m_admin_1_states_provinces.geojson
TZ.BIN` (standard library only, about 5 s). Inputs: Natural Earth
(public domain), GeoJSON from github.com/nvkelso/natural-earth-vector,
fetched 2026-12-17:

| File | SHA-256 |
|---|---|
| ne_10m_time_zones.geojson | aa52ab97e5f906693f31fe2e625c9d6be78a4e74fcd4142a7261235b355cacfe |
| ne_50m_admin_0_countries.geojson | 3e458fc036ad0a66411f2c1e6cac49c5d7bfb81cb1123bc513b22511a2b7fdeb |
| ne_50m_admin_1_states_provinces.geojson | 69a0e06e640b2d505858ae1cb63034e4677f3000b35a98e16312932b98c426b9 |

Output `crates/tz/data/TZ.BIN`: 188306 bytes, 75 entries, 60286 runs,
SHA-256 a572549ea643d10bcc8f5bbf4311daeeb8a4c9fad9b3d6326d5b2df57fefac2c;
baking twice gives the same bytes.

1. Each row's centre latitude is crossed with every polygon edge
   (even-odd fill) to paint, per column: the time-zone polygons' `zone`
   (standard offset; where no polygon is, the nautical zone of the
   longitude), the country (ISO 3166-1 alpha-2) and, for the United
   States, Canada, Australia and Russia, the state or region.
2. Water cells up to 0.5 degree (10 columns) from land along the row take
   the nearest land's country and state, so harbour cities that the
   1:50m coastline leaves just offshore get their country's rule.
3. The rule comes from the country (and state) by the lists in the tool
   (facts as of 2026, from general knowledge, not from Natural Earth):
   EU rule for the EU, the UK, Ireland, Norway, Switzerland, the Balkans,
   Ukraine and others listed; US rule for the US and Canada (not Arizona,
   Hawaii, Saskatchewan, Yukon), the Bahamas, Bermuda, St Pierre; AU
   rule for New South Wales, Victoria, Tasmania, the ACT, South Australia
   and Norfolk Island (not Queensland, the Northern Territory, Western
   Australia); NZ for New Zealand; "unknown" for Chile, Paraguay, Cuba,
   Haiti, Turks and Caicos, Israel, Palestine, Lebanon, Egypt, Morocco,
   Western Sahara, Moldova, Greenland; none elsewhere.
4. Standard offsets newer than the polygons (which date from about
   2011-2014) are set by the tool: Turkey +3, Venezuela -4, Kazakhstan +5,
   North Korea +9, Sudan and South Sudan +2, Morocco +1, Yukon -7, and
   Russia region by region as since its 2014, 2016 and 2020 changes
   (Sakha, which spans three zones, one hour back from the polygons).

## Known limits

- About 10 km cells: near a zone line or a border the answer can be the
  neighbour's (the manual offset must stay available).
- Natural Earth's polygons are older than some changes not fixed above
  (for example Mexico's 2022 border-city rules and Chihuahua, Greenland's
  2023 change); the US/Canada/Australia/Russia splits inside states (for
  example Arizona's Navajo Nation, Lloydminster, Broken Hill) are not
  modelled.
- Daylight-saving rules change by law; the tool's lists and
  `rules.rs` must be kept up to date (re-bake and ship a new TZ.BIN).
